// Times the menu's frames, for work on what a frame costs. xtoffline --bench runs every case and prints a line for each.
// The time is the processor's alone, from the textures going up to ImGui::Render. Nothing is drawn to a picture.
#include "scene.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <functional>
#include <new>
#include <set>
#include <string>
#include <vector>

#include "stage.h"
#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/features/ticker.h"
#include "xt/input/actions.h"
#include "xt/novus/pad.h"
#include "xt/novus/shell.h"
#include "xt/novus/widgets/widgets.h"
#include "xt/toast.h"
#include "xt/ui/markers.h"

namespace
{
    // The frame's own thread only, so the art loader's don't count.
    thread_local long long allocations = 0;
}

void* operator new(std::size_t size)
{
    ++allocations;
    if (void* memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept
{
    std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept
{
    std::free(memory);
}

namespace offline
{
    using namespace stage;
    using namespace xt;
    using input::Action;

    namespace
    {
        double Now()
        {
            LARGE_INTEGER frequency, now;
            QueryPerformanceFrequency(&frequency);
            QueryPerformanceCounter(&now);
            return static_cast<double>(now.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart);
        }

        std::set<int> textures;

        // Runs frames and prints what they cost. `before` sets up each one, like where the pointer is.
        void Run(const std::string& name, int frames, const std::function<void(int)>& before = {})
        {
            std::vector<double> times;
            std::vector<long long> allocated;
            int vertices = 0, indices = 0, commands = 0, uploads = 0;
            long long pixels = 0;
            for (int i = 0; i < frames; ++i)
            {
                if (before)
                    before(i);
                const long long had = allocations;
                const double began = Now();
                Steps(1);
                times.push_back(Now() - began);
                allocated.push_back(allocations - had);
                const ImDrawData* data = ImGui::GetDrawData();
                int drawn = 0;
                for (const ImDrawList* list : data->CmdLists)
                    drawn += list->CmdBuffer.Size;
                vertices = std::max(vertices, data->TotalVtxCount);
                indices = std::max(indices, data->TotalIdxCount);
                commands = std::max(commands, drawn);
                for (const ImTextureData* texture : ImGui::GetPlatformIO().Textures)
                {
                    const bool made = textures.insert(texture->UniqueID).second;
                    if (!made && texture->UpdateRect.w == 0)
                        continue;
                    ++uploads;
                    pixels += made ? texture->Width * texture->Height : texture->UpdateRect.w * texture->UpdateRect.h;
                }
            }
            std::ranges::sort(times);
            std::ranges::sort(allocated);
            const size_t count = times.size();
            std::printf("%-34s %7.3f %7.3f %7.3f %7d %7d %5d %6lld %6lld %4d %8lld\n", name.c_str(), times[count / 2],
                times[count * 99 / 100], times.back(), vertices, indices, commands, allocated[count / 2], allocated.back(), uploads,
                pixels);
            std::fflush(stdout);
        }

        // How far the markers have moved across the screen, as a camera turning would move them.
        float drift = 0;

        std::vector<markers::Marker> Pins(int count)
        {
            constexpr const char* glyphs[] = {"skull", "package", "flask", "user", "hive", ""};
            constexpr const char* names[] = {"Drone", "Mixed Supplies", "Sample", "Colonist", "Egg", "Warrior"};
            std::vector<markers::Marker> pins;
            for (int i = 0; i < count; ++i)
            {
                markers::Marker pin;
                pin.position[0] = 0.04f + 0.92f * static_cast<float>(i % 12) / 11.0f;
                pin.position[1] = 0.08f + 0.84f * static_cast<float>(i / 12) / static_cast<float>(std::max(1, (count - 1) / 12));
                pin.colour = IM_COL32(244, 114 + i % 100, 134, 255);
                pin.glyph = glyphs[i % 6];
                pin.label = names[i % 6];
                pin.distance = 8.0f + static_cast<float>(i * 7 % 90);
                if (i % 4 == 0)
                    pin.bar = 0.6f;
                pins.push_back(std::move(pin));
            }
            return pins;
        }

        // The game thread's share. The ticker does a round every 50 ms and nothing in between. With no window the menu
        // counts as closed, so the rows that are only read while it's open aren't in it.
        void Ticks(const char* name)
        {
            std::vector<double> times;
            std::vector<long long> allocated;
            for (int i = 0; i < 60; ++i)
            {
                Sleep(55);
                const long long had = allocations;
                const double began = Now();
                ticker::Tick();
                times.push_back(Now() - began);
                allocated.push_back(allocations - had);
            }
            std::ranges::sort(times);
            std::ranges::sort(allocated);
            std::printf("%-34s %7.3f %7.3f %7.3f %7d %7d %5d %6lld %6lld %4d %8d\n", name, times[30], times[59], times.back(), 0, 0, 0,
                allocated[30], allocated.back(), 0, 0);
            std::fflush(stdout);
        }

        // Everything one layout does, in the order a player would.
        void Layout(bool layout)
        {
            const std::string prefix = layout ? "desk " : "pad ";
            const auto& pages = catalog::Pages();
            const ImVec2 size = ImGui::GetIO().DisplaySize;
            const ImVec2 middle(size.x * 0.5f, size.y * 0.5f);
            mouse = Nowhere;
            desk = layout;
            open = true;
            Run(prefix + "first open", 60);

            int spawnPage = 0, spawnTab = 0;
            for (size_t p = 0; p < pages.size(); ++p)
                for (size_t t = 0; t < pages[p].tabs.size(); ++t)
                {
                    Menu(layout, true, static_cast<int>(p), static_cast<int>(t));
                    Browser* browser = pages[p].tabs[t].browser;
                    if (!browser)
                    {
                        Run(prefix + "idle " + pages[p].name + "/" + pages[p].tabs[t].name, 300);
                        continue;
                    }
                    spawnPage = static_cast<int>(p);
                    spawnTab = static_cast<int>(t);
                    for (const int view : {0, 1})
                    {
                        browser->view->Pick(view);
                        browser->Select(browser->Shown()[2]);
                        Steps(30);
                        WaitForArt();
                        Run(prefix + "idle browser " + (view ? "list" : "grid"), 300);
                    }
                }

            // A new tab every 20 frames, so each tab's first frames are all in it.
            int at = 0;
            Run(prefix + "tab changes", 600, [&](int frame) {
                if (frame % 20 != 0)
                    return;
                const int page = at % static_cast<int>(pages.size());
                const int tab = at / static_cast<int>(pages.size()) % static_cast<int>(pages[static_cast<size_t>(page)].tabs.size());
                layout ? novus::Show(page, tab) : novus::pad::Show(page, tab);
                ++at;
            });
            Run(prefix + "open and close", 600, [&](int frame) {
                if (frame % 30 == 0)
                    open = !open;
            });
            open = true;

            Browser* browser = pages[static_cast<size_t>(spawnPage)].tabs[static_cast<size_t>(spawnTab)].browser;
            for (const int view : {0, 1})
            {
                const std::string kind = view ? "list" : "grid";
                browser->view->Pick(view);
                Menu(layout, true, spawnPage, spawnTab);
                if (layout)
                {
                    mouse = middle;
                    Steps(5);
                    Run(prefix + "browser " + kind + " scroll", 600, [&](int frame) {
                        ImGui::GetIO().AddMouseWheelEvent(0.0f, frame % 200 < 100 ? -1.0f : 1.0f);
                    });
                    Run(prefix + "browser " + kind + " hover", 600, [&](int frame) {
                        const float turn = static_cast<float>(frame) * 0.021f;
                        mouse = ImVec2(middle.x + std::cos(turn) * 380.0f, middle.y + std::sin(turn * 1.7f) * 240.0f);
                    });
                    mouse = Nowhere;
                }
                else
                    Run(prefix + "browser " + kind + " moves", 600, [&](int frame) {
                        if (frame % 6 == 0)
                            input::Push(frame % 240 < 120 ? Action::Down : Action::Up, false, true);
                    });
            }
            if (layout)
            {
                // The search field, from the page's corner on a 1080p screen.
                ClickAt(ImVec2(394.0f + novus::NavRailWidth() + 882.0f, 288.0f + 17.0f));
                constexpr const char* typed = "rusty wrench";
                Run(prefix + "browser search typing", 240, [&](int frame) {
                    ImGuiIO& io = ImGui::GetIO();
                    const int key = frame / 10;
                    if (frame % 10 != 0)
                        return;
                    if (key < 12)
                        io.AddInputCharacter(static_cast<unsigned int>(typed[key]));
                    else
                    {
                        io.AddKeyEvent(ImGuiKey_Backspace, true);
                        io.AddKeyEvent(ImGuiKey_Backspace, false);
                    }
                });
                ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
                Steps(2);
                ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
                browser->ClearFilters();
                mouse = Nowhere;
                Steps(10);
            }

            Menu(layout, true, 0, 0);
            if (layout)
                Run(prefix + "rows hover", 600, [&](int frame) {
                    const float turn = static_cast<float>(frame) * 0.021f;
                    mouse = ImVec2(middle.x + std::cos(turn) * 380.0f, middle.y + std::sin(turn * 1.7f) * 240.0f);
                });
            else
                Run(prefix + "rows moves", 600, [&](int frame) {
                    if (frame % 6 == 0)
                        input::Push(frame % 120 < 60 ? Action::Down : Action::Up, false, true);
                });
            mouse = Nowhere;

            Run(prefix + "toasts over the menu", 300, [](int frame) {
                if (frame % 40 == 0)
                    toast::Success(std::format("Refill {}", frame / 40 % 3), "Topped up 12.");
            });
            Steps(600);
        }
    }

    void Bench()
    {
        ImGui::SetAllocatorFunctions(
            [](size_t size, void*) -> void* {
                ++allocations;
                return std::malloc(size);
            },
            [](void* memory, void*) { std::free(memory); });
        std::printf("%-34s %7s %7s %7s %7s %7s %5s %6s %6s %4s %8s\n", "case", "median", "p99", "worst", "vtx", "idx", "cmds",
            "allocs", "most", "tex", "pixels");
        open = false;
        Run("closed", 600);
        markers::SetProjector([](const float* position, float& x, float& y) {
            x = position[0] + drift;
            y = position[1] + drift * 0.5f;
            return true;
        });
        markers::Set("bench", Pins(36));
        Run("closed, 36 markers", 600);
        Run("closed, 36 markers moving", 600, [](int frame) { drift = static_cast<float>(frame % 120) * 0.0004f; });
        drift = 0;
        markers::Clear();
        Run("closed, toasts", 300, [](int frame) {
            if (frame % 40 == 0)
                toast::Success(std::format("Refill {}", frame / 40 % 3), "Topped up 12.");
        });
        Steps(600);
        Layout(true);
        Layout(false);
        markers::Set("bench", Pins(36));
        Menu(true, true, 0, 0);
        Run("desk idle Player, 36 markers", 300);
        markers::Clear();
        Ticks("game thread round");
    }
}
