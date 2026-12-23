#include "scene.h"

#include <windows.h>

#include <cstdlib>
#include <deque>
#include <format>
#include <string>
#include <utility>
#include <vector>

#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>

#include "game.h"
#include "stage.h"
#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/input/actions.h"
#include "xt/input/keyboard.h"
#include "xt/input/wndproc.h"
#include "xt/render/render.h"

// What the game gets while the menu is open, by the real window procedure and the real raw input and DirectInput hooks.
// The game is the sandbox's, on a window that's never shown. Windows itself is made up under the kit's hooks: this file
// says which window is in front and what the mouse and keyboard did, and keeps anything from moving the real cursor.
namespace offline
{
    using stage::Check;

    namespace
    {
        namespace game = sandbox::game;
        using Kind = sandbox::Event::Kind;

        HWND window = nullptr;
        ULONGLONG clock = 1000000;
        RAWINPUT raw{};
        DIMOUSESTATE2 mouseState{};
        BYTE keyState[256]{};
        std::deque<DIDEVICEOBJECTDATA> mouseEvents;
        std::deque<DIDEVICEOBJECTDATA> keyEvents;

        HWND WINAPI Front()
        {
            return window;
        }

        BOOL WINAPI KeepCursor(int, int)
        {
            return TRUE;
        }

        BOOL WINAPI KeepClip(const RECT*)
        {
            return TRUE;
        }

        ULONGLONG WINAPI Clock()
        {
            return clock;
        }

        bool Draws()
        {
            return true;
        }

        UINT WINAPI RawData(HRAWINPUT, UINT, LPVOID data, PUINT size, UINT)
        {
            if (!data)
            {
                *size = sizeof(raw);
                return 0;
            }
            *static_cast<RAWINPUT*>(data) = raw;
            return sizeof(raw);
        }

        UINT WINAPI RawBuffer(PRAWINPUT data, PUINT size, UINT)
        {
            if (!data)
            {
                *size = sizeof(raw);
                return 0;
            }
            *data = raw;
            return 1;
        }

        HRESULT STDMETHODCALLTYPE DeviceState(void*, DWORD size, void* data)
        {
            if (size == sizeof(keyState))
                std::memcpy(data, keyState, size);
            else
                std::memcpy(data, &mouseState, size);
            return DI_OK;
        }

        HRESULT STDMETHODCALLTYPE DeviceData(IDirectInputDevice8W* self, DWORD size, DIDEVICEOBJECTDATA* data, DWORD* count, DWORD)
        {
            DIDEVCAPS caps{};
            caps.dwSize = sizeof(caps);
            self->GetCapabilities(&caps);
            auto& from = GET_DIDEVICE_TYPE(caps.dwDevType) == DI8DEVTYPE_MOUSE ? mouseEvents : keyEvents;
            DWORD taken = 0;
            for (; taken < *count && !from.empty(); ++taken)
            {
                std::memcpy(reinterpret_cast<BYTE*>(data) + static_cast<size_t>(taken) * size, &from.front(), size);
                from.pop_front();
            }
            *count = taken;
            return DI_OK;
        }

        // Puts a jump at the start of a function, in this process only. The kit's own hooks go on top of it.
        template <class Fn>
        void Answer(void* function, Fn with)
        {
            BYTE jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};
            const auto to = reinterpret_cast<uintptr_t>(with);
            std::memcpy(jump + 2, &to, sizeof(to));
            DWORD was = 0;
            if (!function || !VirtualProtect(function, sizeof(jump), PAGE_EXECUTE_READWRITE, &was))
            {
                Check(false, "a stand-in for Windows didn't go in");
                std::exit(1);
            }
            std::memcpy(function, jump, sizeof(jump));
            VirtualProtect(function, sizeof(jump), was, &was);
            FlushInstructionCache(GetCurrentProcess(), function, sizeof(jump));
        }

        void* Exported(const wchar_t* module, const char* name)
        {
            return reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(module), name));
        }

        void AnswerDevices()
        {
            for (const GUID& kind : {GUID_SysMouse, GUID_SysKeyboard})
                for (const bool wide : {true, false})
                {
                    void* direct = nullptr;
                    IDirectInputDevice8W* device = nullptr;
                    if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION,
                            wide ? IID_IDirectInput8W : IID_IDirectInput8A, &direct, nullptr)) ||
                        FAILED(static_cast<IDirectInput8W*>(direct)->CreateDevice(kind, &device, nullptr)))
                    {
                        Check(false, "DirectInput made no device");
                        std::exit(1);
                    }
                    void** table = *reinterpret_cast<void***>(device);
                    Answer(table[9], &DeviceState);
                    Answer(table[10], &DeviceData);
                    device->Release();
                    static_cast<IDirectInput8W*>(direct)->Release();
                }
        }

        void Pump()
        {
            for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);)
                DispatchMessageW(&message);
            // Past the gap that makes two presses of the open key one, and past one key seen by two sources.
            clock += 200;
        }

        void Open(bool wanted)
        {
            Pump();
            if (xt::input::MenuOpen() != wanted)
                xt::input::RequestToggle();
            Pump();
            if (xt::input::MenuOpen() != wanted)
                Check(false, wanted ? "the menu didn't open" : "the menu didn't close");
        }

        void SendRaw(DWORD type)
        {
            static uintptr_t handle = 0x1000;
            raw.header.dwType = type;
            raw.header.dwSize = sizeof(raw);
            SendMessageW(window, WM_INPUT, RIM_INPUT, static_cast<LPARAM>(++handle));
        }

        void ReadRawBuffer(DWORD type)
        {
            raw.header.dwType = type;
            raw.header.dwSize = sizeof(raw);
            RAWINPUT read{};
            UINT size = sizeof(read);
            if (GetRawInputBuffer(&read, &size, sizeof(RAWINPUTHEADER)) == 1)
                game::OnRaw(read);
        }

        DIDEVICEOBJECTDATA Buffered(DWORD offset, DWORD value)
        {
            DIDEVICEOBJECTDATA event{};
            event.dwOfs = offset;
            event.dwData = value;
            return event;
        }

        LPARAM KeyParam(UINT key, bool down, bool repeat = false)
        {
            const UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC);
            const bool extended = key == VK_UP;
            return static_cast<LPARAM>(1u | (scan << 16) | (extended ? 1u << 24 : 0) | (repeat || !down ? 1u << 30 : 0) |
                                       (down ? 0 : 1u << 31));
        }

        DWORD DeviceKey(UINT key)
        {
            return MapVirtualKeyW(key, MAPVK_VK_TO_VSC) | (key == VK_UP ? 0x80 : 0);
        }

        // One way a game can read its mouse, and how a hand on the mouse looks from there.
        struct Mouse
        {
            const char* name;
            const char* reads;
            bool snapshots;
            void (*button)(UINT button, bool down);
            void (*move)();
            void (*wheel)();
        };

        void RawButton(UINT button, bool down)
        {
            raw.data.mouse = {};
            raw.data.mouse.usButtonFlags = static_cast<USHORT>((down ? RI_MOUSE_BUTTON_1_DOWN : RI_MOUSE_BUTTON_1_UP) << ((button - 1) * 2));
        }

        void RawMove()
        {
            raw.data.mouse = {};
            raw.data.mouse.lLastX = 5;
        }

        void RawWheel()
        {
            raw.data.mouse = {};
            raw.data.mouse.usButtonFlags = RI_MOUSE_WHEEL;
            raw.data.mouse.usButtonData = WHEEL_DELTA;
        }

        const Mouse mice[] = {
            {"window messages", "messages", false,
                [](UINT button, bool down) {
                    constexpr UINT messages[] = {WM_LBUTTONDOWN, WM_RBUTTONDOWN, WM_MBUTTONDOWN, WM_XBUTTONDOWN, WM_XBUTTONDOWN};
                    const WPARAM extra = button == 4 ? XBUTTON1 : button == 5 ? XBUTTON2 : 0;
                    SendMessageW(window, messages[button - 1] + (down ? 0 : 1), extra << 16, MAKELPARAM(100, 100));
                },
                [] {
                    static short at = 200;
                    SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(at += 10, 100));
                },
                [] { SendMessageW(window, WM_MOUSEWHEEL, static_cast<WPARAM>(WHEEL_DELTA) << 16, 0); }},
            {"raw input messages", "raw", false,
                [](UINT button, bool down) {
                    RawButton(button, down);
                    SendRaw(RIM_TYPEMOUSE);
                },
                [] {
                    RawMove();
                    SendRaw(RIM_TYPEMOUSE);
                },
                [] {
                    RawWheel();
                    SendRaw(RIM_TYPEMOUSE);
                }},
            {"raw input buffers", "raw", false,
                [](UINT button, bool down) {
                    RawButton(button, down);
                    ReadRawBuffer(RIM_TYPEMOUSE);
                },
                [] {
                    RawMove();
                    ReadRawBuffer(RIM_TYPEMOUSE);
                },
                [] {
                    RawWheel();
                    ReadRawBuffer(RIM_TYPEMOUSE);
                }},
            {"DirectInput events", "dinput", false,
                [](UINT button, bool down) {
                    mouseEvents.push_back(Buffered(DIMOFS_BUTTON0 + button - 1, down ? 0x80 : 0));
                    game::Frame();
                },
                [] {
                    mouseEvents.push_back(Buffered(DIMOFS_X, 5));
                    game::Frame();
                },
                [] {
                    mouseEvents.push_back(Buffered(DIMOFS_Z, WHEEL_DELTA));
                    game::Frame();
                }},
            {"DirectInput snapshots", "dinput", true,
                [](UINT button, bool down) {
                    mouseState.rgbButtons[button - 1] = down ? 0x80 : 0;
                    game::Frame();
                },
                [] {
                    mouseState.lX = 5;
                    game::Frame();
                    mouseState.lX = 0;
                },
                [] {
                    mouseState.lZ = WHEEL_DELTA;
                    game::Frame();
                    mouseState.lZ = 0;
                }},
        };

        // One way a game can read its keys.
        struct Keys
        {
            const char* name;
            const char* reads;
            bool snapshots;
            void (*key)(UINT key, bool down);
        };

        // Windows makes a character out of a key message, and only out of one.
        void WindowKey(UINT key, bool down, bool repeat = false)
        {
            SendMessageW(window, down ? WM_KEYDOWN : WM_KEYUP, key, KeyParam(key, down, repeat));
            if (const UINT character = key == VK_RETURN ? '\r' : key == 'G' ? 'g' : 0; down && character)
                SendMessageW(window, WM_CHAR, character, KeyParam(key, down, repeat));
        }

        const Keys keyboards[] = {
            {"window messages", "messages", false, [](UINT key, bool down) { WindowKey(key, down); }},
            {"raw input", "raw", false,
                [](UINT key, bool down) {
                    raw.data.keyboard = {};
                    raw.data.keyboard.VKey = static_cast<USHORT>(key);
                    raw.data.keyboard.MakeCode = static_cast<USHORT>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC));
                    raw.data.keyboard.Flags = down ? RI_KEY_MAKE : RI_KEY_BREAK;
                    SendRaw(RIM_TYPEKEYBOARD);
                }},
            {"DirectInput events", "dinput", false,
                [](UINT key, bool down) {
                    keyEvents.push_back(Buffered(DeviceKey(key), down ? 0x80 : 0));
                    game::Frame();
                }},
            {"DirectInput snapshots", "dinput", true,
                [](UINT key, bool down) {
                    keyState[DeviceKey(key)] = down ? 0x80 : 0;
                    game::Frame();
                }},
        };

        void Got(const std::string& what, const std::string& wanted)
        {
            const std::string got = game::Describe(game::Read().events);
            Check(got == wanted, got == wanted ? what : std::format("{}: the game got {}, not {}", what, got, wanted));
            game::Forget();
        }

        void Free(const std::string& what)
        {
            Check(!game::HoldsAnything(), what + (game::HoldsAnything() ? ": it holds " + game::Held() : ""));
        }

        void TryMouse(const Mouse& mouse, const std::string& layout)
        {
            sandbox::Options options;
            options.keys = "none";
            options.mouse = mouse.reads;
            options.mouseSnapshots = mouse.snapshots;
            options.recenter = false;
            options.pad = "none";
            Check(game::Start(window, options), std::string("the game reads its mouse from ") + mouse.name);
            const std::string by = std::format("{}, {}: ", mouse.name, layout);

            game::Forget();
            mouse.button(1, true);
            mouse.button(1, false);
            mouse.wheel();
            Got(by + "with the menu closed the game gets a click and the wheel", "button 1 down, button 1 up, wheel");

            Open(true);
            game::Forget();
            for (UINT button = 1; button <= 5; ++button)
            {
                mouse.button(button, true);
                mouse.button(button, false);
            }
            mouse.wheel();
            mouse.move();
            Got(by + "in the menu it gets no button, wheel or move", "nothing");

            mouse.button(1, true);
            mouse.button(2, true);
            Open(false);
            mouse.move();
            game::Forget();
            // A snapshot shows what is still held, so one is taken before the buttons come up.
            if (mouse.snapshots)
                game::Frame();
            mouse.button(1, false);
            mouse.button(2, false);
            Got(by + "a click that ends after the menu closed stays the menu's", "nothing");
            Free(by + "nothing sticks after it");

            mouse.button(1, true);
            mouse.button(1, false);
            Got(by + "the next click is the game's again", "button 1 down, button 1 up");

            for (UINT button = 1; button <= 5; ++button)
                mouse.button(button, true);
            Open(true);
            game::Forget();
            for (UINT button = 1; button <= 5; ++button)
                mouse.button(button, false);
            Free(by + "buttons held as the menu opened are let go");
            for (const sandbox::Event& event : game::Read().events)
                if (event.kind != Kind::Button || event.down)
                    Check(false, by + "it got more than their release");
            Open(false);

            mouse.button(2, true);
            Open(true);
            Open(false);
            mouse.button(2, false);
            Free(by + "a button held through opening and closing is let go");
            game::Stop();
        }

        void Typing(bool on)
        {
            xt::input::keyboard::SetWantsText(on);
            xt::input::SetTyping(on);
        }

        void TryKeys(const Keys& keys, const std::string& layout)
        {
            sandbox::Options options;
            options.keys = keys.reads;
            options.keySnapshots = keys.snapshots;
            options.mouse = "none";
            options.recenter = false;
            options.pad = "none";
            Check(game::Start(window, options), std::string("the game reads its keys from ") + keys.name);
            const std::string by = std::format("keys by {}, {}: ", keys.name, layout);
            const bool characters = std::string(keys.reads) == "messages";
            const auto tap = [&](UINT key) {
                keys.key(key, true);
                keys.key(key, false);
                clock += 200;
            };

            game::Forget();
            tap('G');
            Got(by + "with the menu closed the game gets a key",
                characters ? "key 0x47 down, character 0x67, key 0x47 up" : "key 0x47 down, key 0x47 up");

            keys.key(VK_F1, true);
            keys.key(VK_F1, false);
            Pump();
            Check(xt::input::MenuOpen(), by + "the open key opens the menu");
            tap(VK_UP);
            tap(VK_RETURN);
            Got(by + "it gets none of the menu's keys", "nothing");
            Typing(true);
            tap('G');
            Got(by + "it gets none of what's typed in a box", "nothing");

            keys.key('G', true);
            Typing(false);
            Open(false);
            if (characters)
                WindowKey('G', true, true);
            else if (keys.snapshots)
                game::Frame();
            keys.key('G', false);
            Got(by + "a typed key still held after the menu closed stays the menu's", "nothing");
            Free(by + "nothing sticks after it");
            clock += 200;

            keys.key('G', true);
            Open(true);
            Typing(true);
            keys.key('G', false);
            Typing(false);
            Free(by + "a key held as the menu opened is let go");
            Open(false);

            keys.key('G', true);
            Open(true);
            Open(false);
            keys.key('G', false);
            Free(by + "a key held through opening and closing is let go");
            clock += 200;
            game::Stop();
        }

        LRESULT CALLBACK Proc(HWND target, UINT message, WPARAM wParam, LPARAM lParam)
        {
            LRESULT result = 0;
            return game::OnMessage(target, message, wParam, lParam, result) ? result : DefWindowProcW(target, message, wParam, lParam);
        }

        void Play(bool snapshots)
        {
            WNDCLASSW type{};
            type.lpfnWndProc = &Proc;
            type.hInstance = GetModuleHandleW(nullptr);
            type.lpszClassName = L"xtoffline";
            RegisterClassW(&type);
            // Never shown. DirectInput won't take a message-only one.
            window = CreateWindowExW(WS_EX_NOACTIVATE, type.lpszClassName, L"", WS_POPUP, 0, 0, 1280, 720, nullptr, nullptr,
                type.hInstance, nullptr);

            Answer(Exported(L"user32.dll", "GetForegroundWindow"), &Front);
            Answer(Exported(L"user32.dll", "SetCursorPos"), &KeepCursor);
            Answer(Exported(L"user32.dll", "ClipCursor"), &KeepClip);
            Answer(Exported(L"user32.dll", "GetRawInputData"), &RawData);
            Answer(Exported(L"user32.dll", "GetRawInputBuffer"), &RawBuffer);
            Answer(Exported(L"kernel32.dll", "GetTickCount64"), &Clock);
            Answer(reinterpret_cast<void*>(&xt::render::Drawing), &Draws);
            AnswerDevices();

            // A real pad on the desk has no say in this.
            xt::catalog::Find("settings.menu.padopen")->Load(xt::Stored{false});
            xt::catalog::Find("settings.menu.cursor")->Load(xt::Stored{true});
            Check(xt::input::Init(window), "the kit took the window");
            auto& layout = dynamic_cast<xt::Choice&>(*xt::catalog::Find("settings.menu.layout"));
            for (const auto& [index, name] : {std::pair{1, "keyboard layout"}, std::pair{2, "controller layout"}})
            {
                layout.Pick(index);
                for (const Mouse& mouse : mice)
                    if (mouse.snapshots == snapshots)
                        TryMouse(mouse, name);
                for (const Keys& keys : keyboards)
                    if (keys.snapshots == snapshots)
                        TryKeys(keys, name);
            }
            xt::input::Shutdown();
            DestroyWindow(window);
        }

        // The kit stops looking at snapshots once a game has read events, so each has a run of its own.
        constexpr Scene scenes[] = {
            {"input", [] {}, [] { Play(false); }},
            {"input-snapshots", [] {}, [] { Play(true); }},
        };
    }

    std::span<const Scene> InputScenes()
    {
        return scenes;
    }
}
