#include "xt/input/wndproc.h"

#include <array>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <mutex>
#include <string>

#include <imgui.h>

#include "xt/core/hooks.h"
#include "xt/core/log.h"
#include "xt/features/catalog.h"
#include "xt/features/hotkeys.h"
#include "xt/features/settings.h"
#include "xt/input/actions.h"
#include "xt/input/buttons.h"
#include "xt/input/camera.h"
#include "xt/input/oscursor.h"
#include "xt/input/dinput.h"
#include "xt/input/keyboard.h"
#include "xt/input/pad.h"
#include "xt/input/rawinput.h"
#include "xt/mod.h"
#include "xt/novus/shell.h"
#include "xt/render/render.h"

// The Win32 backend leaves this declaration commented out of its header.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

namespace xt::input
{
    namespace
    {
        // From [keys] in settings.toml, read once at start. Atomic since the key guide reads the cursor key.
        std::atomic<UINT> toggleKey = VK_F1;
        std::atomic<UINT> cursorKey = VK_F2;

        constexpr std::pair<const char*, UINT> NamedKeys[] = {
            {"INSERT", VK_INSERT},
            {"DELETE", VK_DELETE},
            {"HOME", VK_HOME},
            {"END", VK_END},
            {"PAGEUP", VK_PRIOR},
            {"PAGEDOWN", VK_NEXT},
            {"PAUSE", VK_PAUSE},
            {"SCROLLLOCK", VK_SCROLL},
            // Mouse buttons, for the cursor key. Polled, since some games send no mouse messages.
            {"MOUSE3", VK_MBUTTON},
            {"MMB", VK_MBUTTON},
            {"MOUSE4", VK_XBUTTON1},
            {"MOUSE5", VK_XBUTTON2},
            {"NUMPADPLUS", VK_ADD},
            {"NUMPADMINUS", VK_SUBTRACT},
            {"NUMPADMULTIPLY", VK_MULTIPLY},
            {"NUMPADDIVIDE", VK_DIVIDE},
            {"NUMPADPERIOD", VK_DECIMAL},
        };

        UINT KeyCode(std::string_view name)
        {
            std::string upper(name);
            for (char& c : upper)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));

            if (upper.size() == 1 && ((upper[0] >= 'A' && upper[0] <= 'Z') || (upper[0] >= '0' && upper[0] <= '9')))
                return static_cast<UINT>(upper[0]);
            if (upper.size() >= 2 && upper.size() <= 3 && upper[0] == 'F')
            {
                const int number = std::atoi(upper.c_str() + 1);
                if (number >= 1 && number <= 12)
                    return VK_F1 + static_cast<UINT>(number - 1);
            }
            if (upper.starts_with("NUMPAD") && upper.size() == 7 && upper[6] >= '0' && upper[6] <= '9')
                return VK_NUMPAD0 + static_cast<UINT>(upper[6] - '0');

            for (const auto& [text, code] : NamedKeys)
                if (upper == text)
                    return code;
            return 0;
        }

        // The other way round, in the same spelling.
        std::string KeyName(UINT code)
        {
            if (code >= VK_F1 && code <= VK_F12)
                return "F" + std::to_string(code - VK_F1 + 1);
            if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9'))
                return std::string(1, static_cast<char>(code));
            if (code >= VK_NUMPAD0 && code <= VK_NUMPAD9)
                return "NUMPAD" + std::to_string(code - VK_NUMPAD0);
            for (const auto& [text, named] : NamedKeys)
                if (code == named)
                    return text;
            return {};
        }

        // The menu's own keys can't be taken, or the menu couldn't be used. F10 comes as a system key the menu never
        // sees.
        bool Usable(UINT code)
        {
            return code && code != VK_UP && code != VK_DOWN && code != VK_LEFT && code != VK_RIGHT && code != VK_RETURN &&
                   code != VK_BACK && code != VK_F10;
        }

        UINT ReadKey(std::string_view action, UINT fallback)
        {
            const std::string name = settings::Key(action);
            const UINT code = KeyCode(name);
            if (!Usable(code))
            {
                log::Warn("keys: '{}' can't be used for {}, kept the default", name, action);
                return fallback;
            }
            return code;
        }

        std::atomic<HWND> window = nullptr;
        // Never cleared, so a Proc call already running during Shutdown still reaches the game.
        WNDPROC original = nullptr;
        // Read by the render thread in Close while shutdown may clear it.
        std::atomic<bool> installed = false;
        std::atomic<bool> open = false;
        // Which layout the menu is in, kept after it closes so its last frames draw the same way.
        std::atomic<bool> keyboardMenu = false;
        // In the keyboard and mouse menu, whether the pointer is the menu's. Off, the mouse looks around in the game
        // and the menu stays up.
        std::atomic<bool> pointerOn = true;
        Choice* layoutSetting = nullptr;
        // What the player picked. It stays on while the menu is closed, so it comes back on the next open.
        std::atomic<bool> cursor = false;
        Toggle* cursorSetting = nullptr;
        bool pointerShown = false;
        int cursorShown = 0;
        UINT closeMessage = 0;
        UINT toggleMessage = 0;
        UINT cursorMessage = 0;
        UINT syncMessage = 0;
        UINT pointerMessage = 0;
        HCURSOR arrow = nullptr;
        // Where the mouse last was in the window, to tell real movement from a message that only repeats it.
        LPARAM lastMouse = 0;
        // Two sources can report the same press of the open key a moment apart. One of them counts.
        constexpr ULONGLONG ToggleGapMs = 150;
        ULONGLONG lastToggle = 0;

        // The keys that drive the controller layout.
        bool IsMenuKey(WPARAM key)
        {
            switch (key)
            {
            case VK_UP:
            case VK_DOWN:
            case VK_LEFT:
            case VK_RIGHT:
            case VK_RETURN:
            case VK_BACK:
            case VK_ESCAPE:
            case VK_PRIOR:
            case VK_NEXT:
            case VK_DELETE:
            case VK_SPACE:
                return true;
            default:
                return false;
            }
        }

        // The keys the keyboard and mouse menu moves its focus ring with, resets a row with and opens its options with.
        // Every other key stays the game's, Esc too.
        bool IsDeskKey(UINT key)
        {
            switch (key)
            {
            case VK_UP:
            case VK_DOWN:
            case VK_LEFT:
            case VK_RIGHT:
            case VK_RETURN:
            case VK_BACK:
            case VK_PRIOR:
            case VK_NEXT:
            case VK_DELETE:
            case VK_SPACE:
                return true;
            default:
                return false;
            }
        }

        bool IsMouseInput(UINT message)
        {
            return (message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) || message == WM_INPUT;
        }

        // The game thread only.
        Buttons buttons;

        bool PointerIsMenus()
        {
            return open && (keyboardMenu ? pointerOn.load() : cursor.load());
        }

        enum class Release
        {
            None,
            Games,
            Menus,
        };

        // Whose release this is, when it is one. Some games press what is under the mouse on the release alone, so a
        // click in the menu keeps its own.
        Release TakeRelease(UINT message, WPARAM wParam)
        {
            const unsigned extra = GET_XBUTTON_WPARAM(wParam) == XBUTTON2 ? 16u : 8u;
            unsigned button = 0;
            bool down = false;
            switch (message)
            {
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
                down = true;
                [[fallthrough]];
            case WM_LBUTTONUP:
                button = 1;
                break;
            case WM_RBUTTONDOWN:
            case WM_RBUTTONDBLCLK:
                down = true;
                [[fallthrough]];
            case WM_RBUTTONUP:
                button = 2;
                break;
            case WM_MBUTTONDOWN:
            case WM_MBUTTONDBLCLK:
                down = true;
                [[fallthrough]];
            case WM_MBUTTONUP:
                button = 4;
                break;
            case WM_XBUTTONDOWN:
            case WM_XBUTTONDBLCLK:
                down = true;
                [[fallthrough]];
            case WM_XBUTTONUP:
                button = extra;
                break;
            default:
                return Release::None;
            }
            const bool pass = buttons.Pass(button, down, PointerIsMenus());
            return down ? Release::None : pass ? Release::Games : Release::Menus;
        }

        // Runs on the game thread, the same one that hid the cursor, so the show counter matches.
        void ShowPointer(bool value)
        {
            if (value == pointerShown)
                return;
            pointerShown = value;
            if (!value)
                PushButton(false);
            oscursor::Hold(value, window);
            // Taking the cursor and giving it back can move it. That isn't the player's hand on the mouse.
            if (POINT at{}; oscursor::Position(at) && ScreenToClient(window, &at))
                lastMouse = MAKELPARAM(at.x, at.y);
            if (value)
            {
                ReleaseCapture();
                cursorShown = 0;
                while (ShowCursor(TRUE) < 0)
                    ++cursorShown;
                ++cursorShown;
            }
            else
            {
                for (; cursorShown > 0; --cursorShown)
                    ShowCursor(FALSE);
            }
        }

        // The game hid the cursor again while the menu has the pointer, like when its window comes back to the front.
        void ShowPointerAgain()
        {
            if (!pointerShown)
                return;
            if (oscursor::Drawn())
            {
                oscursor::Set(nullptr);
                return;
            }
            oscursor::Set(arrow);
            int count = ShowCursor(TRUE);
            // Above zero means this thread wasn't the one hiding it, so the count goes back.
            if (count > 0)
            {
                ShowCursor(FALSE);
                return;
            }
            ++cursorShown;
            while (count < 0)
            {
                count = ShowCursor(TRUE);
                ++cursorShown;
            }
        }

        // Auto takes the device used last. The layout row's options are Auto, Keyboard & Mouse, Controller.
        int LayoutPick()
        {
            return layoutSetting ? layoutSetting->Index() : 0;
        }

        bool WantsKeyboardLayout()
        {
            const int layout = LayoutPick();
            return layout == 1 || (layout == 0 && LastDevice() == Device::Keyboard);
        }

        // ImGui lets go of every key and button it thinks is down when it loses focus.
        void FocusImGui(bool focused)
        {
            std::scoped_lock held(render::InputLock());
            if (ImGui::GetCurrentContext())
                ImGui::GetIO().AddFocusEvent(focused);
        }

        void SetCursorMode(bool value)
        {
            // The keyboard and mouse menu always has the pointer when it opens, so the cursor key flips between using
            // it and looking around.
            if (keyboardMenu)
            {
                pointerOn = !pointerOn;
                ShowPointer(open && pointerOn);
                log::Info("menu pointer {}", pointerOn ? "on" : "off, looking around");
                return;
            }
            cursor = value;
            if (cursorSetting)
                cursorSetting->Step(value ? 1 : -1);
            ShowPointer(open && (value || keyboardMenu));
            log::Info("cursor mode {}", value ? "on" : "off");
        }

        void SetOpen(bool value)
        {
            if (value && !render::Drawing())
            {
                log::Info("menu can't open, nothing is drawing it");
                return;
            }
            if (!value)
                ShowPointer(false);
            Clear();
            if (value)
            {
                keyboardMenu = WantsKeyboardLayout();
                pointerOn = true;
            }
            open = value;
            FocusImGui(value);
            if (value)
                ShowPointer(cursor || keyboardMenu);
            log::Info("menu {}", value ? "open" : "closed");
        }

        void Flip()
        {
            const ULONGLONG now = GetTickCount64();
            if (now - lastToggle < ToggleGapMs)
                return;
            lastToggle = now;
            SetOpen(!open);
        }

        // The layout changed under an open menu, so the pointer follows it. On the game thread, which owns the cursor.
        void Sync()
        {
            if (!open)
                return;
            ShowPointer(keyboardMenu ? pointerOn.load() : cursor.load());
            log::Info("menu layout is {}", keyboardMenu ? "keyboard and mouse" : "controller");
        }

        // Mouse buttons, the wheel and real movement make the keyboard and mouse the last device. The game thread only.
        void NoteMouse(UINT message, LPARAM lParam)
        {
            if (message == WM_MOUSEMOVE)
            {
                const int travel = std::abs(static_cast<short>(LOWORD(lParam)) - static_cast<short>(LOWORD(lastMouse))) +
                                   std::abs(static_cast<short>(HIWORD(lParam)) - static_cast<short>(HIWORD(lastMouse)));
                lastMouse = lParam;
                MouseUsed(travel);
            }
            else if (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN ||
                     message == WM_XBUTTONDOWN || message == WM_MOUSEWHEEL)
                MouseUsed(1000);
        }

        // By scan code, whether the menu took the key's last press. The game thread only.
        std::array<bool, 512> scanTaken{};

        size_t ScanOf(LPARAM lParam)
        {
            return static_cast<size_t>(lParam >> 16) & 0x1FF;
        }

        // A key also arrives as the character it makes, with the key's own scan code. One from a press the menu took is
        // the menu's too, and stays so while the key is held after the menu closes.
        bool TakenCharacter(UINT message, LPARAM lParam)
        {
            return (message == WM_CHAR || message == WM_DEADCHAR) && scanTaken[ScanOf(lParam)];
        }

        void FeedImGui(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
        {
            std::scoped_lock held(render::InputLock());
            if (ImGui::GetCurrentContext())
                ImGui_ImplWin32_WndProcHandler(hwnd, message, wParam, lParam);
        }

        LRESULT CALLBACK Proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
        {
            hooks::Guard guard;

            if (message == closeMessage)
            {
                if (open)
                    SetOpen(false);
                return 0;
            }

            if (message == toggleMessage)
            {
                Flip();
                return 0;
            }

            if (message == cursorMessage)
            {
                if (open)
                    SetCursorMode(!cursor);
                return 0;
            }

            if (message == syncMessage)
            {
                Sync();
                return 0;
            }

            if (message == pointerMessage)
            {
                ShowPointerAgain();
                return 0;
            }

            if (message == WM_DESTROY && hwnd == window)
            {
                render::Stop();
                settings::SaveNow();
                log::Info("game closing, menu stopped");
            }

            if (message == WM_DEVICECHANGE)
                pad::Rescan();
            // A raw key is the game's to read, minus the keys the menu has. Of the raw mouse it only gets the release of a
            // button it holds.
            const bool rawGames = message == WM_INPUT && rawinput::Read(lParam);
            const bool mouseInput = IsMouseInput(message) && !rawGames;
            // The releases of whatever is held go to the window that took over.
            if (message == WM_KILLFOCUS || (message == WM_ACTIVATEAPP && !wParam))
                keyboard::Clear();

            // Alt combinations stay the game's and Windows', like Alt+F4 with F4 as the open key. Their releases still
            // count, so a key let go with Alt down isn't left held.
            // F10 comes this way with no Alt, which bit 29 tells.
            if (message == WM_SYSKEYDOWN && (lParam & (1 << 29)) && !(lParam & (1 << 30)))
                keyboard::NoteAltTried(static_cast<UINT>(wParam));
            const bool keyDown = message == WM_KEYDOWN;
            const bool keyUp = message == WM_KEYUP || message == WM_SYSKEYUP;
            const bool taken = (keyDown || keyUp) && keyboard::OnKey(keyboard::Source::Window, static_cast<UINT>(wParam),
                                                         keyDown, (lParam & (1 << 30)) != 0);
            if (keyDown || keyUp)
                scanTaken[ScanOf(lParam)] = keyDown && taken;
            NoteMouse(message, lParam);
            const Release release = TakeRelease(message, wParam);

            // The keyboard and mouse menu is ImGui's: it gets every message and the mouse is the menu's.
            if (open && keyboardMenu && pointerOn)
            {
                FeedImGui(hwnd, message, wParam, lParam);
                // The game's own answer would put its cursor back, or none at all.
                if (message == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT)
                {
                    oscursor::Set(oscursor::Drawn() ? nullptr : arrow);
                    return TRUE;
                }
                if (message == WM_INPUT && !rawGames)
                    return DefWindowProcW(hwnd, message, wParam, lParam);
                if (mouseInput && release != Release::Games)
                    return 0;
                if (taken || (message == WM_CHAR && keyboard::WantsText()) || TakenCharacter(message, lParam))
                    return 0;
                return CallWindowProcW(original, hwnd, message, wParam, lParam);
            }

            if (taken)
                return 0;

            // While the controller menu has a box open to type in, the characters go to it.
            if (open && Typing() && message == WM_CHAR)
            {
                if (wParam == '\b' || (wParam >= 0x20 && wParam != 0x7F))
                    PushText(static_cast<wchar_t>(wParam));
                return 0;
            }

            if (TakenCharacter(message, lParam))
                return 0;
            // A click that began in the menu and ends after it let go of the mouse. ImGui still has to hear of it, since
            // it captured the mouse for the click.
            if (release == Release::Menus && !PointerIsMenus())
            {
                FeedImGui(hwnd, message, wParam, lParam);
                return 0;
            }

            // The controller menu's own pointer. The keyboard and mouse menu's is handled above.
            const bool padPointer = open && !keyboardMenu && cursor;
            if (!(padPointer && mouseInput) && camera::OnMessage(message, wParam, lParam))
                return message == WM_INPUT ? DefWindowProcW(hwnd, message, wParam, lParam) : 0;

            if (!open)
                return CallWindowProcW(original, hwnd, message, wParam, lParam);

            if (padPointer)
            {
                if (message == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT)
                {
                    oscursor::Set(oscursor::Drawn() ? nullptr : arrow);
                    return TRUE;
                }
                // WM_INPUT must reach DefWindowProc so the system frees the raw input.
                if (message == WM_INPUT && !rawGames)
                    return DefWindowProcW(hwnd, message, wParam, lParam);
                if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK)
                    PushButton(true);
                else if (message == WM_LBUTTONUP)
                    PushButton(false);
                else if (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK)
                    Push(Action::Back);
                else if (message == WM_MOUSEWHEEL)
                    PushWheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA);
                if (mouseInput && release != Release::Games)
                    return 0;
            }

            return CallWindowProcW(original, hwnd, message, wParam, lParam);
        }
    }

    bool Init(HWND target)
    {
        window = target;
        closeMessage = RegisterWindowMessageW((mod::WideId() + L".Close").c_str());
        toggleMessage = RegisterWindowMessageW((mod::WideId() + L".Toggle").c_str());
        cursorMessage = RegisterWindowMessageW((mod::WideId() + L".Cursor").c_str());
        syncMessage = RegisterWindowMessageW((mod::WideId() + L".Sync").c_str());
        pointerMessage = RegisterWindowMessageW((mod::WideId() + L".Pointer").c_str());
        toggleKey = ReadKey("toggle", VK_F1);
        cursorKey = ReadKey("cursor", VK_F2);
        if (cursorKey == toggleKey)
        {
            cursorKey = toggleKey == VK_F2 ? VK_F1 : VK_F2;
            log::Warn("keys: the cursor key is the same as the toggle key, so cursor is {}", KeyName(cursorKey));
        }
        cursorSetting = dynamic_cast<Toggle*>(catalog::Find("settings.menu.cursor"));
        layoutSetting = dynamic_cast<Choice*>(catalog::Find("settings.menu.layout"));
        cursor = cursorSetting && cursorSetting->On();
        arrow = LoadCursorW(nullptr, IDC_ARROW);
        oscursor::Init();

        // Read before the swap, so a message that lands in between still reaches the game.
        original = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC));
        const auto previous = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Proc)));
        if (!previous)
        {
            log::Error("input window hook failed, error {}", GetLastError());
            return false;
        }
        original = previous;
        installed = true;
        log::Info("input hooked window {}", static_cast<void*>(window));
        pad::Init(window);
        rawinput::Init();
        dinput::Init();
        return true;
    }

    bool Shutdown()
    {
        if (!installed)
            return true;

        if (reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC)) != &Proc)
        {
            log::Error("input window was hooked again after us, staying loaded");
            return false;
        }

        // The cursor counter belongs to the game thread, so close the menu from there. If the game thread
        // doesn't answer, the counter can't be put back, so stay loaded.
        if (open && !SendMessageTimeoutW(window, closeMessage, 0, 0, SMTO_ABORTIFHUNG, 1000, nullptr))
        {
            log::Error("game thread didn't close the menu, staying loaded");
            return false;
        }
        open = false;
        pad::Shutdown();
        SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(original));
        installed = false;
        log::Info("input released");
        return true;
    }

    void Close()
    {
        if (installed && open)
            PostMessageW(window, closeMessage, 0, 0);
    }

    void RequestToggle()
    {
        if (installed)
            PostMessageW(window, toggleMessage, 0, 0);
    }

    void RequestCursorToggle()
    {
        if (installed)
            PostMessageW(window, cursorMessage, 0, 0);
    }

    UINT CursorKey()
    {
        return cursorKey;
    }

    bool MenuOpen()
    {
        return open;
    }

    HWND Window()
    {
        return window;
    }

    bool KeyboardLayout()
    {
        return keyboardMenu;
    }

    UINT ToggleKey()
    {
        return toggleKey;
    }

    bool SetToggleKey(std::string_view name)
    {
        const UINT code = KeyCode(name);
        if (!Usable(code))
            return false;
        const UINT old = toggleKey.exchange(code);
        if (code == cursorKey)
        {
            cursorKey = old;
            settings::SetKey("cursor", KeyName(old));
            log::Info("keys: cursor moved to {} to make way", KeyName(old));
        }
        hotkeys::Release(code);
        settings::SetKey("toggle", KeyName(code));
        log::Info("keys: menu opens with {}", KeyName(code));
        return true;
    }

    bool SetCursorKey(std::string_view name)
    {
        const UINT code = KeyCode(name);
        if (!Usable(code) || code == VK_LBUTTON || code == VK_RBUTTON || code == toggleKey)
            return false;
        cursorKey = code;
        settings::SetKey("cursor", KeyName(code));
        log::Info("keys: cursor key is {}", KeyName(code));
        return true;
    }

    std::string NameOfKey(UINT code)
    {
        return KeyName(code);
    }

    UINT KeyNamed(std::string_view name)
    {
        const UINT code = KeyCode(name);
        return Usable(code) ? code : 0;
    }

    void CaptureNextKey(bool on)
    {
        keyboard::Capture(on);
    }

    std::string TakeCapturedKey()
    {
        const Combo combo = TakeCapturedCombo();
        const std::string name = KeyName(combo.key);
        // One with no name, like Esc, isn't an answer, so the prompt goes on waiting.
        if (combo.key && name.empty())
            keyboard::Capture(true);
        return name;
    }

    Combo TakeCapturedCombo()
    {
        if (const Combo combo = keyboard::TakeCaptured(); combo.key)
            return combo;
        if (!keyboard::Capturing() || !Focused())
            return {};
        // The extra mouse buttons don't come through the keyboard, so their state is read while a prompt waits.
        static bool down[3] = {};
        constexpr UINT Buttons[3] = {VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
        for (int i = 0; i < 3; ++i)
        {
            const bool now = (GetAsyncKeyState(static_cast<int>(Buttons[i])) & 0x8000) != 0;
            const bool fresh = now && !down[i];
            down[i] = now;
            if (fresh)
            {
                keyboard::Capture(false);
                return {Buttons[i], (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0, (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0};
            }
        }
        return {};
    }

    std::string CursorKeyName()
    {
        return KeyName(cursorKey);
    }

    bool CursorMode()
    {
        return PointerIsMenus();
    }

    bool UsesKey(UINT key)
    {
        if (key == toggleKey)
            return true;
        if (!open)
            return false;
        if (key == cursorKey || Typing() || keyboard::Capturing())
            return true;
        // Keys only drive the controller layout when it was picked by hand. On Auto a key brings up the keyboard and
        // mouse layout instead.
        if (!keyboardMenu)
            return LayoutPick() == 2 && IsMenuKey(key);
        if (!pointerOn)
            return false;
        // A box being typed in takes every key.
        return keyboard::WantsText() || IsDeskKey(key) || (key == 'B' && novus::HotkeyOffered());
    }

    void DeviceChanged()
    {
        if (!installed || !open)
            return;
        const bool keyboard = WantsKeyboardLayout();
        if (keyboardMenu.exchange(keyboard) == keyboard)
            return;
        pointerOn = true;
        PostMessageW(window, syncMessage, 0, 0);
    }

    void RequestPointer()
    {
        if (installed)
            PostMessageW(window, pointerMessage, 0, 0);
    }
}
