#include "xt/render/host.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cfloat>
#include <mutex>

#include <imgui.h>
#include <imgui_impl_win32.h>

#include "xt/core/log.h"
#include "xt/features/catalog.h"
#include "xt/input/actions.h"
#include "xt/input/oscursor.h"
#include "xt/input/dinput.h"
#include "xt/input/keyboard.h"
#include "xt/input/wndproc.h"
#include "xt/novus/support.h"
#include "xt/render/render.h"
#include "xt/ui/icons.h"
#include "xt/ui/markers.h"
#include "xt/ui/thumbs.h"
#include "xt/novus/menu.h"

// The mod's vcpkg baseline picks the imgui the kit builds against. An older one fails with a pile of unrelated errors.
static_assert(IMGUI_VERSION_NUM >= 19310, "xtkit needs imgui 1.93.1 or newer. Set builtin-baseline in the mod's vcpkg.json to the one in xtkit's vcpkg.json.");

namespace xt::render
{
    namespace
    {
        // A backend that won't start or keeps losing its device is tried again after a wait, and given up on after this
        // many tries with no good stretch between them.
        constexpr int MaxFailures = 5;
        constexpr ULONGLONG RetryMs = 1000;
        constexpr ULONGLONG GoodRunMs = 10000;

        std::mutex lock;
        std::unique_ptr<Backend> backend;
        void* current = nullptr;
        std::atomic<HWND> window = nullptr;
        std::atomic<bool> drawing = false;
        std::atomic<uint64_t> frames = 0;
        bool dead = false;
        bool platform = false;
        std::recursive_mutex inputLock;
        Overlay overlay = nullptr;
        int failures = 0;
        ULONGLONG retryAt = 0;
        ULONGLONG startedAt = 0;

        LARGE_INTEGER lastFrame{};

        // A game that reads the mouse through raw input can leave the window with no button messages at all, so the
        // buttons' own state is read as well. ImGui drops an event that matches the state it already has, so the two
        // never count twice.
        // A cursor key that's a mouse button is read from its state too, for the same reason. A key that's a key comes
        // through the window or DirectInput.
        void PollCursorKey()
        {
            static bool down = false;
            const UINT key = input::CursorKey();
            if (key != VK_MBUTTON && key != VK_XBUTTON1 && key != VK_XBUTTON2)
                return;
            const bool now = (GetAsyncKeyState(static_cast<int>(key)) & 0x8000) != 0;
            // A prompt that waits for a key gets this one too.
            if (now && !down && input::MenuOpen() && input::Focused() && !input::keyboard::Capturing())
                input::RequestCursorToggle();
            down = now;
        }

        void PollButtons(ImGuiIO& io)
        {
            static std::array<bool, 3> down{};
            // GetAsyncKeyState reads the physical buttons, so swapped buttons have to be swapped back.
            const bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
            const int keys[] = {swapped ? VK_RBUTTON : VK_LBUTTON, swapped ? VK_LBUTTON : VK_RBUTTON, VK_MBUTTON};
            for (int i = 0; i < 3; ++i)
            {
                const bool now = (GetAsyncKeyState(keys[i]) & 0x8000) != 0;
                if (now != down[static_cast<size_t>(i)])
                {
                    down[static_cast<size_t>(i)] = now;
                    io.AddMouseButtonEvent(i, now);
                }
            }
        }

        // Windows can stop drawing the cursor under the menu, when the game hides it again or holds the mouse for
        // itself. The game thread is asked to show it, and if it stays hidden the menu draws its own.
        bool DrawOwnPointer()
        {
            static ULONGLONG hiddenSince = 0;
            static ULONGLONG askedAt = 0;
            static bool logged = false;
            if (input::oscursor::Showing())
            {
                hiddenSince = 0;
                return false;
            }
            const ULONGLONG now = GetTickCount64();
            if (!hiddenSince)
                hiddenSince = now;
            if (now - askedAt >= 250)
            {
                askedAt = now;
                input::RequestPointer();
            }
            if (now - hiddenSince < 300)
                return false;
            if (!logged)
                log::Info("input pointer drawn by the menu, Windows isn't showing the cursor");
            logged = true;
            return true;
        }

        float Seconds()
        {
            LARGE_INTEGER frequency, now;
            QueryPerformanceFrequency(&frequency);
            QueryPerformanceCounter(&now);
            const float seconds = lastFrame.QuadPart ? static_cast<float>(now.QuadPart - lastFrame.QuadPart) / static_cast<float>(frequency.QuadPart)
                                                     : 1.0f / 60.0f;
            lastFrame = now;
            // ImGui needs time to pass, and a hitch shouldn't jump the animations.
            return std::clamp(seconds, 0.0001f, 0.1f);
        }

        // Nothing on screen and nothing for the backend to upload, which is most frames, so the backend is left alone.
        bool Idle(const ImDrawData* draw)
        {
            if (!draw || draw->TotalVtxCount > 0)
                return false;
            if (draw->Textures)
                for (const ImTextureData* texture : *draw->Textures)
                    if (texture->Status != ImTextureStatus_OK)
                        return false;
            return true;
        }

        // The backend alone. ImGui and its fonts stay for the next one.
        void Drop()
        {
            if (backend)
            {
                backend->Shutdown();
                backend.reset();
            }
            current = nullptr;
            drawing = false;
        }

        void Teardown()
        {
            Drop();
            if (platform)
            {
                std::scoped_lock held(inputLock);
                ImGui_ImplWin32_Shutdown();
                platform = false;
            }
            if (ImGui::GetCurrentContext())
                ImGui::DestroyContext();
        }

        // After a backend didn't start or lost its device. The next try waits, so a game that's still putting its
        // device back isn't asked every frame.
        void Failed()
        {
            const ULONGLONG now = GetTickCount64();
            if (startedAt && now - startedAt > GoodRunMs)
                failures = 0;
            startedAt = 0;
            if (++failures < MaxFailures)
            {
                retryAt = now + RetryMs;
                return;
            }
            log::Error("render gave up after {} tries, the menu is off", failures);
            Teardown();
            dead = true;
        }

        bool Start(void* surface, HWND target, host::Maker make)
        {
            if (GetTickCount64() < retryAt)
                return false;

            if (!ImGui::GetCurrentContext())
            {
                ImGui::CreateContext();
                auto& io = ImGui::GetIO();
                io.IniFilename = nullptr;
                io.LogFilename = nullptr;
                // The cursor is ours to manage, not ImGui's.
                io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
                novus::render::Fonts::Load();
                // The keyboard and mouse menu reads ImGui's own mouse and keys, which this backend feeds.
                platform = ImGui_ImplWin32_Init(target);
            }

            backend = make(surface);
            if (!backend)
            {
                log::Warn("render backend didn't start");
                Failed();
                return false;
            }

            window = target;
            current = surface;
            startedAt = GetTickCount64();
            log::Info("render {} on window {}", backend->Name(), static_cast<void*>(target));
            return true;
        }
    }

    namespace
    {
        // The Opacity setting, on everything the menu and its toasts drew. The mod's overlay, on the background list,
        // keeps its own.
        void Fade(ImDrawData* data)
        {
            static const auto opacity = dynamic_cast<const Slider*>(catalog::Find("settings.menu.opacity"));
            const float share = opacity ? opacity->Value() / 100.0f : 1.0f;
            if (!data || share >= 0.999f)
                return;
            // Worked out once for each alpha there is, which is far fewer than the vertices.
            ImU32 faded[256];
            for (ImU32 alpha = 0; alpha < 256; ++alpha)
                faded[alpha] = static_cast<ImU32>(static_cast<float>(alpha) * share + 0.5f) << IM_COL32_A_SHIFT;
            const ImDrawList* background = ImGui::GetBackgroundDrawList();
            for (ImDrawList* list : data->CmdLists)
            {
                if (list == background)
                    continue;
                for (ImDrawVert& vertex : list->VtxBuffer)
                    vertex.col = (vertex.col & ~IM_COL32_A_MASK) | faded[(vertex.col >> IM_COL32_A_SHIFT) & 0xFF];
            }
        }
    }

    void host::Present(void* surface, HWND target, Maker make)
    {
        std::scoped_lock guard(lock);
        if (dead)
        {
            drawing = false;
            return;
        }

        // Other overlays present their own swap chains. Only the one on the game window counts.
        if (!target || (window && target != window))
            return;
        frames.fetch_add(1, std::memory_order_relaxed);

        // The game made a new swap chain for the same window, like on some fullscreen switches.
        if (current && surface != current)
        {
            log::Info("render surface changed");
            Drop();
        }

        if (!current && !Start(surface, target, make))
            return;

        if (!backend->NewFrame())
        {
            drawing = false;
            return;
        }
        drawing = true;
        ui::icons::Upload();
        ui::thumbs::Upload();
        auto& io = ImGui::GetIO();
        {
            std::scoped_lock held(inputLock);
            // The controller menu takes its input through its own queue, so ImGui only needs the size and the
            // time. The keyboard and mouse one reads ImGui's mouse.
            const bool desk = platform && input::KeyboardLayout();
            bool ownPointer = false;
            if (desk)
            {
                PollCursorKey();
                if (!input::CursorMode() || !input::Focused())
                    // Looking around, or another window is in front: nothing in the menu is under the mouse.
                    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
                else if (input::dinput::DrivesPointer())
                    // The backend would put the pointer back on the Windows cursor, which isn't moving.
                    ownPointer = true;
                else
                {
                    {
                        input::oscursor::Ours ours;
                        ImGui_ImplWin32_NewFrame();
                    }
                    // The backend only reads the cursor when its own window is the one in front. A game with more
                    // than one window still has the pointer.
                    POINT at{};
                    if (input::oscursor::Position(at) && ScreenToClient(window, &at))
                        io.AddMousePosEvent(static_cast<float>(at.x), static_cast<float>(at.y));
                    PollButtons(io);
                    ownPointer = DrawOwnPointer();
                }
            }
            io.MouseDrawCursor = ownPointer;
            RECT client{};
            GetClientRect(window, &client);
            io.DisplaySize = ImVec2(static_cast<float>(client.right - client.left), static_cast<float>(client.bottom - client.top));
            io.DeltaTime = Seconds();
            ImGui::NewFrame();
            const bool typing = desk && input::CursorMode();
            input::keyboard::SetWantsText(typing && io.WantTextInput);
        }
        // Without its hooks the cursor guard can't stop the game locking the cursor, so free it every frame.
        if (input::CursorMode() && input::Focused())
            input::oscursor::Free();
        input::Tick();
        novus::menu::Frame(input::MenuOpen());
        markers::Draw(ImGui::GetBackgroundDrawList(), ImGui::GetIO().DisplaySize);
        if (overlay)
            overlay(ImGui::GetBackgroundDrawList(), ImGui::GetIO().DisplaySize);
        ImGui::Render();
        Fade(ImGui::GetDrawData());
        if (!Idle(ImGui::GetDrawData()) && !backend->Render())
        {
            log::Warn("render {} lost its device, starting over", backend->Name());
            Drop();
            Failed();
        }
    }

    void host::Lost(void* surface)
    {
        std::scoped_lock guard(lock);
        if (!backend || surface != current)
            return;
        log::Warn("render {} device is gone, starting over", backend->Name());
        Drop();
        Failed();
    }

    void host::BeforeResize(void* surface)
    {
        std::scoped_lock guard(lock);
        if (backend && surface == current)
            backend->BeforeResize();
    }

    bool Init()
    {
        return dxgi::Install();
    }

    void Shutdown()
    {
        // Done here under the lock rather than on the next Present, so it works while the game isn't
        // presenting. The render thread waits at the lock meanwhile.
        // The art loader stops first, so nothing hands art to a texture that's going away.
        ui::thumbs::Shutdown();
        std::scoped_lock guard(lock);
        Teardown();
        dxgi::Shutdown();
        dead = true;
        log::Info("render shut down");
    }

    void Stop()
    {
        std::scoped_lock guard(lock);
        dead = true;
        drawing = false;
    }

    HWND Window()
    {
        return window;
    }

    bool Drawing()
    {
        return drawing;
    }

    uint64_t Frames()
    {
        return frames.load(std::memory_order_relaxed);
    }

    std::recursive_mutex& InputLock()
    {
        return inputLock;
    }

    void SetOverlay(Overlay frame)
    {
        overlay = frame;
    }
}
