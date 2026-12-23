#include "game.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <mutex>

#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>

#include "xt/core/log.h"
#include "xt/core/paths.h"

namespace sandbox::game
{
    namespace
    {
        using GetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
        using FakeSetFn = void (*)(const XINPUT_GAMEPAD*);

        Options options;
        HWND window = nullptr;

        std::mutex lock;
        Seen seen;
        std::array<bool, 256> held{};
        std::array<bool, 6> buttons{};
        BYTE lastButtons[8]{};
        WORD padHeld = 0;
        float yaw = 0;
        float pitch = 0;
        POINT lastMouse{};
        bool haveLastMouse = false;

        IDirectInput8W* direct = nullptr;
        IDirectInputDevice8W* keyboard = nullptr;
        IDirectInputDevice8W* mouse = nullptr;
        std::array<BYTE, 256> lastKeys{};

        GetStateFn getState = nullptr;
        FakeSetFn fakeSet = nullptr;

        void Key(UINT key, bool down)
        {
            if (key >= 256)
                return;
            std::scoped_lock guard(lock);
            seen.events.push_back({Event::Kind::Key, key, down});
            if (down && !held[key])
                seen.key[key] = true;
            held[key] = down;
        }

        void Moved(long dx, long dy)
        {
            if (!dx && !dy)
                return;
            std::scoped_lock guard(lock);
            seen.events.push_back({Event::Kind::Move});
            seen.mouseTravel += std::labs(dx) + std::labs(dy);
            yaw += static_cast<float>(dx) * 0.1f;
            pitch = std::clamp(pitch - static_cast<float>(dy) * 0.1f, -80.0f, 80.0f);
        }

        // From 1 to 5. The rest of what a mouse can have isn't kept.
        void Button(UINT button, bool down)
        {
            if (button < 1 || button >= buttons.size())
                return;
            std::scoped_lock guard(lock);
            seen.events.push_back({Event::Kind::Button, button, down});
            buttons[button] = down;
            if (down)
                ++seen.clicks;
        }

        void Wheel()
        {
            std::scoped_lock guard(lock);
            seen.events.push_back({Event::Kind::Wheel});
        }

        UINT FromScan(DWORD code)
        {
            return MapVirtualKeyW((code & 0x7F) | ((code & 0x80) ? 0xE000 : 0), MAPVK_VSC_TO_VK_EX);
        }

        // The left and right forms, so a held Shift shows the same whichever way the game read it.
        UINT Plain(UINT key)
        {
            switch (key)
            {
            case VK_LSHIFT:
            case VK_RSHIFT:
                return VK_SHIFT;
            case VK_LCONTROL:
            case VK_RCONTROL:
                return VK_CONTROL;
            case VK_LMENU:
            case VK_RMENU:
                return VK_MENU;
            default:
                return key;
            }
        }

        IDirectInputDevice8W* Device(const GUID& guid, const DIDATAFORMAT& format, DWORD level)
        {
            IDirectInputDevice8W* device = nullptr;
            if (FAILED(direct->CreateDevice(guid, &device, nullptr)))
                return nullptr;
            DIPROPDWORD size{};
            size.diph.dwSize = sizeof(size);
            size.diph.dwHeaderSize = sizeof(size.diph);
            size.diph.dwHow = DIPH_DEVICE;
            size.dwData = 128;
            if (FAILED(device->SetDataFormat(&format)) || FAILED(device->SetCooperativeLevel(window, level)) ||
                FAILED(device->SetProperty(DIPROP_BUFFERSIZE, &size.diph)))
            {
                device->Release();
                return nullptr;
            }
            return device;
        }

        bool StartDirectInput()
        {
            const bool keys = options.keys == "dinput" || options.keys == "dinput-exclusive";
            const bool mice = options.mouse == "dinput";
            if (!keys && !mice)
                return true;
            if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W,
                    reinterpret_cast<void**>(&direct), nullptr)))
                return false;
            if (keys)
                keyboard = Device(GUID_SysKeyboard, c_dfDIKeyboard,
                    DISCL_FOREGROUND | (options.keys == "dinput-exclusive" ? DISCL_EXCLUSIVE : DISCL_NONEXCLUSIVE));
            if (mice)
                mouse = Device(GUID_SysMouse, c_dfDIMouse2, DISCL_FOREGROUND | DISCL_EXCLUSIVE);
            return (!keys || keyboard) && (!mice || mouse);
        }

        bool StartRawInput()
        {
            RAWINPUTDEVICE devices[2]{};
            UINT count = 0;
            if (options.keys == "raw")
                devices[count++] = {0x01, 0x06, RIDEV_NOLEGACY, window};
            if (options.mouse == "raw" || options.mouse == "raw-nolegacy")
                devices[count++] = {0x01, 0x02, options.mouse == "raw-nolegacy" ? RIDEV_NOLEGACY : 0u, window};
            return !count || RegisterRawInputDevices(devices, count, sizeof(RAWINPUTDEVICE));
        }

        bool StartPad()
        {
            if (options.pad == "none")
                return true;
            const auto fakes = xt::paths::ExeDir() / "fake";
            HMODULE module = nullptr;
            if (options.pad == "fake")
                module = LoadLibraryW((fakes / "xinput1_3.dll").c_str());
            else if (options.pad == "fake-nested")
                module = LoadLibraryW((fakes / "xinput9_1_0.dll").c_str());
            else
                module = LoadLibraryW((std::filesystem::path(options.pad) += ".dll").c_str());
            if (!module)
                return false;
            getState = reinterpret_cast<GetStateFn>(GetProcAddress(module, "XInputGetState"));
            return getState != nullptr;
        }

        void ReadKeyboard()
        {
            if (!keyboard)
                return;
            if (options.keySnapshots)
            {
                std::array<BYTE, 256> keys{};
                if (FAILED(keyboard->GetDeviceState(sizeof(keys), keys.data())))
                {
                    keyboard->Acquire();
                    return;
                }
                for (DWORD code = 0; code < 256; ++code)
                    if ((keys[code] & 0x80) != (lastKeys[code] & 0x80))
                        Key(Plain(FromScan(code)), (keys[code] & 0x80) != 0);
                lastKeys = keys;
                return;
            }
            DIDEVICEOBJECTDATA events[64];
            DWORD count = 64;
            const HRESULT result = keyboard->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), events, &count, 0);
            if (FAILED(result))
            {
                keyboard->Acquire();
                return;
            }
            for (DWORD i = 0; i < count; ++i)
                Key(Plain(FromScan(events[i].dwOfs)), (events[i].dwData & 0x80) != 0);
        }

        void ReadMouse()
        {
            if (!mouse)
                return;
            if (options.mouseSnapshots)
            {
                DIMOUSESTATE2 state{};
                if (FAILED(mouse->GetDeviceState(sizeof(state), &state)))
                {
                    mouse->Acquire();
                    return;
                }
                Moved(state.lX, state.lY);
                if (state.lZ)
                    Wheel();
                for (UINT i = 0; i < 8; ++i)
                    if ((state.rgbButtons[i] ^ lastButtons[i]) & 0x80)
                        Button(i + 1, (state.rgbButtons[i] & 0x80) != 0);
                std::copy(std::begin(state.rgbButtons), std::end(state.rgbButtons), lastButtons);
                return;
            }
            DIDEVICEOBJECTDATA events[64];
            DWORD count = 64;
            if (FAILED(mouse->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), events, &count, 0)))
            {
                mouse->Acquire();
                return;
            }
            for (DWORD i = 0; i < count; ++i)
            {
                const auto value = static_cast<LONG>(events[i].dwData);
                if (events[i].dwOfs == DIMOFS_X)
                    Moved(value, 0);
                else if (events[i].dwOfs == DIMOFS_Y)
                    Moved(0, value);
                else if (events[i].dwOfs == DIMOFS_Z)
                    Wheel();
                else if (events[i].dwOfs >= DIMOFS_BUTTON0 && events[i].dwOfs <= DIMOFS_BUTTON7)
                    Button(events[i].dwOfs - DIMOFS_BUTTON0 + 1, (value & 0x80) != 0);
            }
        }

        void ReadPad()
        {
            if (!getState)
                return;
            XINPUT_STATE state{};
            const WORD now = getState(0, &state) == ERROR_SUCCESS ? state.Gamepad.wButtons : WORD{0};
            std::scoped_lock guard(lock);
            seen.padPressed |= now & ~padHeld;
            padHeld = now;
            const float x = state.Gamepad.sThumbRX / 32767.0f;
            const float y = state.Gamepad.sThumbRY / 32767.0f;
            if (std::abs(x) > 0.25f)
                yaw += x * 2.0f;
            if (std::abs(y) > 0.25f)
                pitch = std::clamp(pitch + y * 2.0f, -80.0f, 80.0f);
        }

        // The middle of the window on the screen.
        bool Middle(POINT& point)
        {
            RECT client{};
            if (!GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0)
                return false;
            point = {client.right / 2, client.bottom / 2};
            return ClientToScreen(window, &point);
        }

        void Recenter()
        {
            if (!options.recenter || GetForegroundWindow() != window || IsIconic(window))
                return;
            POINT middle{};
            if (!Middle(middle))
                return;
            RECT client{};
            GetClientRect(window, &client);
            MapWindowPoints(window, nullptr, reinterpret_cast<POINT*>(&client), 2);
            ClipCursor(&client);
            SetCursorPos(middle.x, middle.y);
        }
    }

    bool Start(HWND target, const Options& chosen)
    {
        options = chosen;
        window = target;
        bool ok = true;
        if (!StartRawInput())
        {
            xt::log::Error("sandbox: raw input registration failed, error {}", GetLastError());
            ok = false;
        }
        if (!StartDirectInput())
        {
            xt::log::Error("sandbox: DirectInput didn't start");
            ok = false;
        }
        if (!StartPad())
        {
            xt::log::Error("sandbox: pad library {} didn't load", options.pad);
            ok = false;
        }
        return ok;
    }

    void Stop()
    {
        for (IDirectInputDevice8W** device : {&keyboard, &mouse})
            if (*device)
            {
                (*device)->Unacquire();
                (*device)->Release();
                *device = nullptr;
            }
        if (direct)
            direct->Release();
        direct = nullptr;
        ClipCursor(nullptr);
        lastKeys = {};
        std::ranges::fill(lastButtons, BYTE{0});
        std::scoped_lock guard(lock);
        held = {};
        buttons = {};
    }

    void Frame()
    {
        ReadKeyboard();
        ReadMouse();
        ReadPad();
        Recenter();
    }

    bool OnMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result)
    {
        const bool windowKeys = options.keys == "messages";
        switch (message)
        {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (windowKeys)
                Key(Plain(static_cast<UINT>(wParam)), message == WM_KEYDOWN || message == WM_SYSKEYDOWN);
            return false;
        case WM_CHAR:
        {
            std::scoped_lock guard(lock);
            seen.events.push_back({Event::Kind::Character, static_cast<UINT>(wParam), true});
            if (wParam >= 0x20 && wParam != 0x7F)
                seen.typed.push_back(static_cast<wchar_t>(wParam));
        }
            result = 0;
            return true;
        case WM_INPUT:
        {
            RAWINPUT raw{};
            UINT size = sizeof(raw);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) !=
                static_cast<UINT>(-1))
                OnRaw(raw);
            result = DefWindowProcW(hwnd, message, wParam, lParam);
            return true;
        }
        case WM_MOUSEMOVE:
            if (options.mouse == "messages")
            {
                POINT at{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
                POINT middle{};
                if (options.recenter && Middle(middle))
                {
                    ScreenToClient(window, &middle);
                    Moved(at.x - middle.x, at.y - middle.y);
                }
                else if (haveLastMouse)
                    Moved(at.x - lastMouse.x, at.y - lastMouse.y);
                lastMouse = at;
                haveLastMouse = true;
            }
            return false;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
            if (options.mouse == "messages")
            {
                const bool down = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN ||
                                  message == WM_XBUTTONDOWN;
                const UINT button = message == WM_LBUTTONDOWN || message == WM_LBUTTONUP   ? 1u
                                    : message == WM_RBUTTONDOWN || message == WM_RBUTTONUP ? 2u
                                    : message == WM_MBUTTONDOWN || message == WM_MBUTTONUP ? 3u
                                    : GET_XBUTTON_WPARAM(wParam) == XBUTTON1               ? 4u
                                                                                           : 5u;
                Button(button, down);
            }
            return false;
        case WM_MOUSEWHEEL:
            if (options.mouse == "messages")
                Wheel();
            return false;
        case WM_SETCURSOR:
            // A game with mouse look shows no cursor of its own.
            if (options.recenter && LOWORD(lParam) == HTCLIENT)
            {
                SetCursor(nullptr);
                result = TRUE;
                return true;
            }
            return false;
        default:
            return false;
        }
    }

    void OnRaw(const RAWINPUT& raw)
    {
        if (raw.header.dwType == RIM_TYPEKEYBOARD && options.keys == "raw")
        {
            // 0xFF is no key.
            if (raw.data.keyboard.VKey < 0xFF)
                Key(Plain(raw.data.keyboard.VKey), !(raw.data.keyboard.Flags & RI_KEY_BREAK));
        }
        else if (raw.header.dwType == RIM_TYPEMOUSE && options.mouse.starts_with("raw"))
        {
            const RAWMOUSE& read = raw.data.mouse;
            if (!(read.usFlags & MOUSE_MOVE_ABSOLUTE))
                Moved(read.lLastX, read.lLastY);
            if (read.usButtonFlags & RI_MOUSE_WHEEL)
                Wheel();
            for (UINT button = 1; button <= 5; ++button)
            {
                const auto press = static_cast<USHORT>(RI_MOUSE_BUTTON_1_DOWN << ((button - 1) * 2));
                if (read.usButtonFlags & press)
                    Button(button, true);
                if (read.usButtonFlags & (press << 1))
                    Button(button, false);
            }
        }
    }

    std::string Describe(const std::vector<Event>& events)
    {
        std::string text;
        for (const Event& event : events)
        {
            text += text.empty() ? "" : ", ";
            switch (event.kind)
            {
            case Event::Kind::Key:
                text += std::format("key {:#04x} {}", event.code, event.down ? "down" : "up");
                break;
            case Event::Kind::Button:
                text += std::format("button {} {}", event.code, event.down ? "down" : "up");
                break;
            case Event::Kind::Wheel:
                text += "wheel";
                break;
            case Event::Kind::Move:
                text += "move";
                break;
            case Event::Kind::Character:
                text += std::format("character {:#04x}", event.code);
                break;
            }
        }
        return text.empty() ? "nothing" : text;
    }

    bool Holds(Event::Kind kind, UINT code)
    {
        std::scoped_lock guard(lock);
        return kind == Event::Kind::Button ? code < buttons.size() && buttons[code] : code < held.size() && held[code];
    }

    bool HoldsAnything()
    {
        std::scoped_lock guard(lock);
        return std::ranges::count(held, true) || std::ranges::count(buttons, true);
    }

    Seen Read()
    {
        std::scoped_lock guard(lock);
        return seen;
    }

    void Forget()
    {
        std::scoped_lock guard(lock);
        seen = {};
    }

    float Yaw()
    {
        std::scoped_lock guard(lock);
        return yaw;
    }

    float Pitch()
    {
        std::scoped_lock guard(lock);
        return pitch;
    }

    std::string Held()
    {
        std::scoped_lock guard(lock);
        std::string text;
        for (UINT key = 1; key < 256; ++key)
        {
            if (!held[key])
                continue;
            wchar_t name[32]{};
            const UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
            const LONG param = static_cast<LONG>(((scan & 0xFF) << 16) | ((scan & 0xFF00) ? (1 << 24) : 0));
            char narrow[64]{};
            if (GetKeyNameTextW(param, name, 32) > 0)
                WideCharToMultiByte(CP_UTF8, 0, name, -1, narrow, sizeof(narrow), nullptr, nullptr);
            else
                std::snprintf(narrow, sizeof(narrow), "0x%02X", key);
            text += text.empty() ? "" : " ";
            text += narrow;
        }
        for (size_t button = 1; button < buttons.size(); ++button)
            if (buttons[button])
                text += std::format("{}Mouse{}", text.empty() ? "" : " ", button);
        if (padHeld)
            text += std::format("{}pad {:#06X}", text.empty() ? "" : " ", padHeld);
        return text.empty() ? "nothing" : text;
    }

    bool SetFakePad(const XINPUT_GAMEPAD& pad)
    {
        // The nested library only loads the inner one on its first read.
        if (!fakeSet && options.pad.starts_with("fake"))
            if (const HMODULE inner = GetModuleHandleW(L"xinput1_3.dll"))
                fakeSet = reinterpret_cast<FakeSetFn>(GetProcAddress(inner, "FakePadSet"));
        if (!fakeSet)
            return false;
        fakeSet(&pad);
        return true;
    }
}
