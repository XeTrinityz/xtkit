#include "xt/input/rawinput.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <intrin.h>
#include <cstdlib>
#include <mutex>
#include <windows.h>

#include <imgui.h>

#include "xt/core/hooks.h"
#include "xt/core/log.h"
#include "xt/input/actions.h"
#include "xt/input/buttons.h"
#include "xt/input/camera.h"
#include "xt/input/keyboard.h"
#include "xt/input/wndproc.h"
#include "xt/render/render.h"

namespace xt::input::rawinput
{
    namespace
    {
        using GetDataFn = UINT(WINAPI*)(HRAWINPUT input, UINT command, LPVOID data, PUINT size, UINT headerSize);
        using GetBufferFn = UINT(WINAPI*)(PRAWINPUT data, PUINT size, UINT headerSize);

        GetDataFn originalData = nullptr;
        GetBufferFn originalBuffer = nullptr;

        constexpr USHORT Releases = RI_MOUSE_BUTTON_1_UP | RI_MOUSE_BUTTON_2_UP | RI_MOUSE_BUTTON_3_UP |
                                    RI_MOUSE_BUTTON_4_UP | RI_MOUSE_BUTTON_5_UP;

        constexpr USHORT Presses = RI_MOUSE_BUTTON_1_DOWN | RI_MOUSE_BUTTON_2_DOWN | RI_MOUSE_BUTTON_3_DOWN |
                                   RI_MOUSE_BUTTON_4_DOWN | RI_MOUSE_BUTTON_5_DOWN;

        // DirectInput reads raw input itself, and the DirectInput hooks take care of what it hands the game. Changing it
        // here as well would starve those of the mouse and the keys.
        bool FromDirectInput(void* caller)
        {
            HMODULE module = nullptr;
            const HMODULE directInput = GetModuleHandleW(L"dinput8.dll");
            return directInput &&
                   GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       static_cast<LPCWSTR>(caller), &module) &&
                   module == directInput;
        }

        void Log(const char* how)
        {
            static std::atomic<bool> logged = false;
            if (!logged.exchange(true))
                log::Info("input mouse read from raw input {}", how);
        }

        // The menu's scroll, which raw input carries only inside the game's own reads. Each event is fed once, by
        // its handle, in case more than one reader asks for the same one.
        void Wheel(const RAWINPUT& input, HRAWINPUT handle)
        {
            static std::atomic<HRAWINPUT> last = nullptr;
            const RAWMOUSE& mouse = input.data.mouse;
            if (!(mouse.usButtonFlags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)) || !KeyboardLayout())
                return;
            if (handle && last.exchange(handle) == handle)
                return;
            const float notches = static_cast<float>(static_cast<SHORT>(mouse.usButtonData)) / WHEEL_DELTA;
            std::scoped_lock held(render::InputLock());
            if (!ImGui::GetCurrentContext())
                return;
            if (mouse.usButtonFlags & RI_MOUSE_WHEEL)
                ImGui::GetIO().AddMouseWheelEvent(0, notches);
            else
                ImGui::GetIO().AddMouseWheelEvent(-notches, 0);
        }

        // The mouse while it's the game's, so the menu knows the mouse is what's in use.
        void Used(const RAWINPUT& input)
        {
            const RAWMOUSE& mouse = input.data.mouse;
            if (mouse.usButtonFlags & ~Releases)
                MouseUsed(1000);
            else if (!(mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
                MouseUsed(std::abs(mouse.lLastX) + std::abs(mouse.lLastY));
        }

        std::mutex keyLock;
        std::array<bool, 256> keyHeld{};
        // The last event read by its handle, so reading it again, by the game after the window, answers the same.
        HRAWINPUT lastKey = nullptr;
        bool lastHidden = false;

        void Keyboard(RAWINPUT& input, HRAWINPUT handle)
        {
            static std::atomic<bool> logged = false;
            if (!logged.exchange(true))
                log::Info("input keyboard read from raw input");
            RAWKEYBOARD& key = input.data.keyboard;
            std::scoped_lock guard(keyLock);
            bool hidden = false;
            if (handle && handle == lastKey)
                hidden = lastHidden;
            // 0xFF is no key, like the fake Shift Windows sends with some keys.
            else if (key.VKey > 0 && key.VKey < 0xFF)
            {
                const bool down = !(key.Flags & RI_KEY_BREAK);
                // Raw input repeats a held key as more presses, with nothing to tell them apart.
                const bool repeat = down && keyHeld[key.VKey];
                keyHeld[key.VKey] = down;
                hidden = keyboard::OnKey(keyboard::Source::RawInput, key.VKey, down, repeat) || (down && camera::Takes(key.VKey));
                lastKey = handle;
                lastHidden = hidden;
            }
            if (hidden)
            {
                key.VKey = 0xFF;
                key.MakeCode = KEYBOARD_OVERRUN_MAKE_CODE;
            }
        }

        std::mutex buttonLock;
        Buttons buttons;
        // The last mouse event read by its handle, for the same reason as the last key.
        HRAWINPUT lastMouse = nullptr;
        USHORT lastFlags = 0;
        USHORT lastKept = 0;

        // The button flags the game may see. Flags come in pairs, a press and then its release one bit up.
        USHORT GameButtons(const RAWMOUSE& mouse, HRAWINPUT handle, bool menus)
        {
            std::scoped_lock guard(buttonLock);
            const USHORT flags = mouse.usButtonFlags;
            if (handle && handle == lastMouse && flags == lastFlags)
                return lastKept;
            USHORT kept = flags & ~(Presses | Releases);
            for (USHORT press = RI_MOUSE_BUTTON_1_DOWN; press <= RI_MOUSE_BUTTON_5_DOWN; press <<= 2)
                for (const bool down : {true, false})
                    if (const USHORT flag = down ? press : static_cast<USHORT>(press << 1);
                        (flags & flag) && buttons.Pass(press, down, menus))
                        kept |= flag;
            lastMouse = handle;
            lastFlags = flags;
            lastKept = kept;
            return kept;
        }

        // Leaves the game its own part of a mouse event.
        void Mouse(RAWINPUT& input, HRAWINPUT handle)
        {
            RAWMOUSE& mouse = input.data.mouse;
            const bool menus = CursorMode();
            const USHORT kept = GameButtons(mouse, handle, menus);
            if (!menus)
            {
                Used(input);
                mouse.usButtonFlags = kept;
                return;
            }
            Wheel(input, handle);
            mouse.lLastX = 0;
            mouse.lLastY = 0;
            mouse.usButtonFlags = kept & Releases;
            mouse.usButtonData = 0;
        }

        UINT WINAPI DataDetour(HRAWINPUT input, UINT command, LPVOID data, PUINT size, UINT headerSize)
        {
            hooks::Guard guard;
            const UINT result = originalData(input, command, data, size, headerSize);
            if (command != RID_INPUT || !data || result == static_cast<UINT>(-1) || result < sizeof(RAWINPUTHEADER) ||
                FromDirectInput(_ReturnAddress()))
                return result;
            auto* raw = static_cast<RAWINPUT*>(data);
            if (raw->header.dwType == RIM_TYPEKEYBOARD)
                Keyboard(*raw, input);
            else if (raw->header.dwType == RIM_TYPEMOUSE)
            {
                Log("messages");
                Mouse(*raw, input);
            }
            return result;
        }

        UINT WINAPI BufferDetour(PRAWINPUT data, PUINT size, UINT headerSize)
        {
            hooks::Guard guard;
            const UINT count = originalBuffer(data, size, headerSize);
            if (!data || count == static_cast<UINT>(-1) || FromDirectInput(_ReturnAddress()))
                return count;
            RAWINPUT* raw = data;
            for (UINT i = 0; i < count; ++i)
            {
                if (raw->header.dwType == RIM_TYPEKEYBOARD)
                    Keyboard(*raw, nullptr);
                else if (raw->header.dwType == RIM_TYPEMOUSE)
                {
                    Log("buffers");
                    Mouse(*raw, nullptr);
                }
                // NEXTRAWINPUTBLOCK, spelled out: its QWORD isn't declared with WIN32_LEAN_AND_MEAN.
                raw = reinterpret_cast<RAWINPUT*>((reinterpret_cast<uintptr_t>(raw) + raw->header.dwSize + 7) & ~uintptr_t{7});
            }
            return count;
        }
    }

    bool Init()
    {
        const HMODULE user32 = GetModuleHandleW(L"user32.dll");
        void* data = user32 ? reinterpret_cast<void*>(GetProcAddress(user32, "GetRawInputData")) : nullptr;
        void* buffer = user32 ? reinterpret_cast<void*>(GetProcAddress(user32, "GetRawInputBuffer")) : nullptr;
        const bool ok = data && buffer && hooks::Create("GetRawInputData", data, &DataDetour, &originalData) &&
                        hooks::Create("GetRawInputBuffer", buffer, &BufferDetour, &originalBuffer);
        if (!ok)
        {
            log::Warn("input raw mouse reads couldn't be hooked, the game may see the mouse in the menu");
            return false;
        }
        hooks::EnableAll();
        return true;
    }

    bool Read(LPARAM handle)
    {
        if (!originalData)
            return false;
        RAWINPUT raw{};
        UINT size = sizeof(raw);
        const auto input = reinterpret_cast<HRAWINPUT>(handle);
        if (originalData(input, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1))
            return false;
        if (raw.header.dwType == RIM_TYPEMOUSE)
            return (GameButtons(raw.data.mouse, input, CursorMode()) & Releases) != 0;
        if (raw.header.dwType != RIM_TYPEKEYBOARD)
            return false;
        Keyboard(raw, input);
        return true;
    }
}
