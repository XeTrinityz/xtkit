#include "game.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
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
            if (down && !held[key])
                seen.key[key] = true;
            held[key] = down;
        }

        void Moved(long dx, long dy)
        {
            if (!dx && !dy)
                return;
            std::scoped_lock guard(lock);
            seen.mouseTravel += std::labs(dx) + std::labs(dy);
            yaw += static_cast<float>(dx) * 0.1f;
            pitch = std::clamp(pitch - static_cast<float>(dy) * 0.1f, -80.0f, 80.0f);
        }

        void Clicked()
        {
            std::scoped_lock guard(lock);
            ++seen.clicks;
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
                else if (events[i].dwOfs >= DIMOFS_BUTTON0 && events[i].dwOfs <= DIMOFS_BUTTON7 && (value & 0x80))
                    Clicked();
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
            if (wParam >= 0x20 && wParam != 0x7F)
            {
                std::scoped_lock guard(lock);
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
            {
                if (raw.header.dwType == RIM_TYPEKEYBOARD && options.keys == "raw")
                    Key(Plain(raw.data.keyboard.VKey), !(raw.data.keyboard.Flags & RI_KEY_BREAK));
                else if (raw.header.dwType == RIM_TYPEMOUSE && options.mouse.starts_with("raw"))
                {
                    if (!(raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
                        Moved(raw.data.mouse.lLastX, raw.data.mouse.lLastY);
                    if (raw.data.mouse.usButtonFlags &
                        (RI_MOUSE_BUTTON_1_DOWN | RI_MOUSE_BUTTON_2_DOWN | RI_MOUSE_BUTTON_3_DOWN))
                        Clicked();
                }
            }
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
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
            if (options.mouse == "messages")
                Clicked();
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
        if (padHeld)
        {
            char buttons[16];
            std::snprintf(buttons, sizeof(buttons), "pad 0x%04X", padHeld);
            text += text.empty() ? "" : " ";
            text += buttons;
        }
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
