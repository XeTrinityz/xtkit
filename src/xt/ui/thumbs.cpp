#include "xt/ui/thumbs.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <imgui_internal.h>

#include "xt/core/log.h"
#include "xt/features/browser.h"
#include "xt/ui/icons.h"

namespace xt::ui::thumbs
{
    namespace
    {
        // A slot is the art and a clear border, so filtering never reaches a neighbour.
        constexpr int SlotSize = 128;
        constexpr int Pad = 2;
        constexpr int ArtSize = SlotSize - Pad * 2;
        constexpr int PageSize = 2048;
        constexpr int PerRow = PageSize / SlotSize;
        constexpr int RowsPerPage = PageSize / SlotSize;
        constexpr int MaxPages = 2;
        constexpr int MaxRows = RowsPerPage * MaxPages;
        constexpr int MaxSlots = MaxRows * PerRow;
        constexpr int CopiesPerFrame = 8;
        // Finished art the render thread hasn't taken yet. The worker waits past this.
        constexpr size_t MaxDone = 16;
        // Asks past this drop the oldest, which is art that scrolled away long ago.
        constexpr size_t MaxWanted = 64;

        using Reader = std::function<bool(uint64_t key, icons::Image& image)>;

        // Keys belong to a browser, so two browsers can use the same numbers.
        struct Id
        {
            const Browser* owner = nullptr;
            uint64_t key = 0;

            bool operator==(const Id&) const = default;
        };

        struct IdHash
        {
            size_t operator()(const Id& id) const
            {
                return std::hash<uint64_t>{}(id.key) ^ (std::hash<const void*>{}(id.owner) << 1);
            }
        };

        struct Request
        {
            Id id;
            Reader art;
        };

        // A whole slot of RGBA pixels, or none when the entry has no art.
        struct Done
        {
            Id id;
            std::vector<unsigned char> pixels;
            int left = 0;
            int top = 0;
            int width = 0;
            int height = 0;
        };

        // Shared with the worker. Made once and never freed, so nothing joins the worker while the module unloads.
        struct Shared
        {
            std::mutex lock;
            std::condition_variable_any wake;
            std::deque<Request> wanted;
            std::deque<Done> done;
            std::jthread worker;
            bool stopped = false;
        };

        Shared& Queue()
        {
            static Shared* shared = new Shared;
            return *shared;
        }

        struct Cell
        {
            Id id;
            bool taken = false;
            int left = 0;
            int top = 0;
            int width = 0;
            int height = 0;
        };

        // Render thread only from here.
        std::vector<std::unique_ptr<ImTextureData>> pages;
        std::array<Cell, MaxSlots> cells{};
        // The last frame anything in each row of slots was drawn. Whole rows are reused, so each frame's copies land
        // close together and the DX12 backend, which uploads one box around them all, sends little.
        std::array<int, MaxRows> rowUsed{};
        int rowsOpened = 0;
        int cursorRow = -1;
        int cursorColumn = PerRow;
        std::unordered_map<Id, int, IdHash> resident;
        std::unordered_set<Id, IdHash> none;
        std::unordered_set<Id, IdHash> asked;
        std::atomic<int> loaded = 0;

        // Worker. The art centred in a slot, with the edge colours run out into the border at no alpha so filtering
        // doesn't darken the edge.
        bool Fill(const icons::Image& source, Done& done)
        {
            const size_t area = static_cast<size_t>(std::max(source.width, 0)) * static_cast<size_t>(std::max(source.height, 0));
            if (!area || source.alpha.size() != area || (!source.colour.empty() && source.colour.size() != area * 3))
                return false;
            icons::Image shrunk;
            const icons::Image* art = &source;
            if (source.width > ArtSize || source.height > ArtSize)
            {
                const int to = std::max(1, source.height * ArtSize / std::max(source.width, source.height));
                shrunk = icons::Shrink(source, 0, 0, source.width, source.height, to);
                art = &shrunk;
            }
            const bool hasColour = art->colour.size() == art->alpha.size() * 3;
            done.width = std::min(art->width, ArtSize);
            done.height = std::min(art->height, ArtSize);
            done.left = Pad + (ArtSize - done.width) / 2;
            done.top = Pad + (ArtSize - done.height) / 2;
            done.pixels.resize(static_cast<size_t>(SlotSize) * SlotSize * 4);
            for (int y = 0; y < SlotSize; ++y)
                for (int x = 0; x < SlotSize; ++x)
                {
                    const int sx = std::clamp(x - done.left, 0, done.width - 1);
                    const int sy = std::clamp(y - done.top, 0, done.height - 1);
                    const bool inside = x - done.left == sx && y - done.top == sy;
                    const size_t from = static_cast<size_t>(sy) * art->width + sx;
                    unsigned char* to = &done.pixels[(static_cast<size_t>(y) * SlotSize + x) * 4];
                    if (hasColour)
                        std::memcpy(to, &art->colour[from * 3], 3);
                    else
                        std::memset(to, 255, 3);
                    to[3] = inside ? art->alpha[from] : 0;
                }
            return true;
        }

        void Work(std::stop_token stop)
        {
            Shared& shared = Queue();
            std::unique_lock held(shared.lock);
            while (shared.wake.wait(held, stop, [&] { return !shared.wanted.empty() && shared.done.size() < MaxDone; }))
            {
                Request request = std::move(shared.wanted.back());
                shared.wanted.pop_back();
                held.unlock();

                Done result{request.id};
                icons::Image image;
                bool has = false;
                // A throw from the mod's reader must not end the game, so it counts as no art.
                try
                {
                    has = request.art(request.id.key, image);
                }
                catch (...)
                {
                    has = false;
                }
                if (has && !Fill(image, result))
                    log::Warn("thumbs: art for key {} has the wrong size of pixels, skipped", request.id.key);

                held.lock();
                shared.done.push_back(std::move(result));
            }
        }

        void Ask(const Id& id, const Reader& art)
        {
            Shared& shared = Queue();
            std::scoped_lock held(shared.lock);
            if (shared.stopped)
                return;
            if (!shared.worker.joinable())
                shared.worker = std::jthread(Work);
            shared.wanted.push_back({id, art});
            if (shared.wanted.size() > MaxWanted)
            {
                asked.erase(shared.wanted.front().id);
                shared.wanted.pop_front();
            }
            shared.wake.notify_one();
        }

        void AddPage()
        {
            auto page = std::make_unique<ImTextureData>();
            page->Create(ImTextureFormat_RGBA32, PageSize, PageSize);
            ImGui::RegisterUserTexture(page.get());
            pages.push_back(std::move(page));
        }

        // A row no one drew last frame, never used ones first, then a new page, then the least recently drawn.
        int FreeRow()
        {
            if (rowsOpened < static_cast<int>(pages.size()) * RowsPerPage)
                return rowsOpened++;
            if (static_cast<int>(pages.size()) < MaxPages)
            {
                AddPage();
                return rowsOpened++;
            }
            const int frame = ImGui::GetFrameCount();
            int oldest = -1;
            for (int row = 0; row < MaxRows; ++row)
                if (rowUsed[static_cast<size_t>(row)] < frame &&
                    (oldest < 0 || rowUsed[static_cast<size_t>(row)] < rowUsed[static_cast<size_t>(oldest)]))
                    oldest = row;
            if (oldest < 0)
                return -1;
            for (int column = 0; column < PerRow; ++column)
            {
                Cell& cell = cells[static_cast<size_t>(oldest * PerRow + column)];
                if (cell.taken)
                    resident.erase(cell.id);
                cell = {};
            }
            return oldest;
        }

        // A slot for new art. A new row only when the caller allows it, so one frame never writes to two rows.
        int TakeSlot(bool newRow)
        {
            if (cursorColumn >= PerRow)
            {
                if (!newRow)
                    return -1;
                cursorRow = FreeRow();
                if (cursorRow < 0)
                    return -1;
                cursorColumn = 0;
            }
            return cursorRow * PerRow + cursorColumn++;
        }

        void Place(Done& done, int slot)
        {
            ImTextureData& page = *pages[static_cast<size_t>(slot / (PerRow * RowsPerPage))];
            const int within = slot % (PerRow * RowsPerPage);
            const int x = within % PerRow * SlotSize;
            const int y = within / PerRow * SlotSize;
            for (int row = 0; row < SlotSize; ++row)
                std::memcpy(page.GetPixelsAt(x, y + row), &done.pixels[static_cast<size_t>(row) * SlotSize * 4],
                    static_cast<size_t>(SlotSize) * 4);
            // The backend has what was queued before. ImGui only forgets that at its next frame, which comes after
            // this, so left alone every new picture would be copied again with all the ones before it.
            if (page.Status == ImTextureStatus_OK)
            {
                page.Updates.resize(0);
                page.UpdateRect = {0xFFFF, 0xFFFF, 0, 0};
            }
            // A page the backend hasn't made yet, or lost, takes all its pixels when it's made.
            if (page.Status == ImTextureStatus_OK || page.Status == ImTextureStatus_WantUpdates)
                ImTextureDataQueueUpload(&page, x, y, SlotSize, SlotSize);
            cells[static_cast<size_t>(slot)] = {done.id, true, done.left, done.top, done.width, done.height};
            rowUsed[static_cast<size_t>(slot / PerRow)] = ImGui::GetFrameCount();
            resident[done.id] = slot;
        }
    }

    bool Draw(Browser& browser, uint64_t key, ImVec2 min, ImVec2 max, ImU32 tint, ImDrawList* list)
    {
        if (!browser.art || max.x <= min.x || max.y <= min.y)
            return false;
        const Id id{&browser, key};
        if (const auto found = resident.find(id); found != resident.end())
        {
            const int slot = found->second;
            const Cell& cell = cells[static_cast<size_t>(slot)];
            rowUsed[static_cast<size_t>(slot / PerRow)] = ImGui::GetFrameCount();
            ImTextureData& page = *pages[static_cast<size_t>(slot / (PerRow * RowsPerPage))];
            const int within = slot % (PerRow * RowsPerPage);
            const float x = static_cast<float>(within % PerRow * SlotSize + cell.left);
            const float y = static_cast<float>(within / PerRow * SlotSize + cell.top);
            const float scale = std::min((max.x - min.x) / static_cast<float>(cell.width),
                (max.y - min.y) / static_cast<float>(cell.height));
            const ImVec2 size(static_cast<float>(cell.width) * scale, static_cast<float>(cell.height) * scale);
            const ImVec2 at((min.x + max.x - size.x) * 0.5f, (min.y + max.y - size.y) * 0.5f);
            constexpr float Page = static_cast<float>(PageSize);
            (list ? list : ImGui::GetWindowDrawList())
                ->AddImage(page.GetTexRef(), at, ImVec2(at.x + size.x, at.y + size.y), ImVec2(x / Page, y / Page),
                    ImVec2((x + static_cast<float>(cell.width)) / Page, (y + static_cast<float>(cell.height)) / Page),
                    tint);
            return true;
        }
        if (none.contains(id))
            return false;
        if (asked.insert(id).second)
            Ask(id, browser.art);
        return false;
    }

    bool Loading(Browser& browser, uint64_t key)
    {
        const Id id{&browser, key};
        return browser.art && asked.contains(id) && !none.contains(id) && !resident.contains(id);
    }

    void Upload()
    {
        Shared& shared = Queue();
        {
            std::scoped_lock held(shared.lock);
            int copied = 0;
            while (!shared.done.empty())
            {
                Done& done = shared.done.front();
                if (done.pixels.empty())
                {
                    none.insert(done.id);
                    asked.erase(done.id);
                    shared.done.pop_front();
                    continue;
                }
                if (copied == CopiesPerFrame)
                    break;
                const int slot = TakeSlot(copied == 0);
                if (slot < 0)
                {
                    // Every row was drawn last frame. Asked again once some scroll away.
                    if (copied == 0)
                    {
                        asked.erase(done.id);
                        shared.done.pop_front();
                    }
                    break;
                }
                Place(done, slot);
                asked.erase(done.id);
                shared.done.pop_front();
                ++copied;
            }
        }
        shared.wake.notify_one();
        loaded.store(static_cast<int>(resident.size()), std::memory_order_relaxed);
    }

    int Loaded()
    {
        return loaded.load(std::memory_order_relaxed);
    }

    void Shutdown()
    {
        Shared& shared = Queue();
        std::jthread worker;
        {
            std::scoped_lock held(shared.lock);
            shared.stopped = true;
            worker = std::move(shared.worker);
        }
        // Its destructor asks it to stop and waits for the read it's in to finish.
    }
}
