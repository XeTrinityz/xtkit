#include "xt/input/keyboard.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <utility>

#include <imgui.h>

#include "xt/features/hotkeys.h"
#include "xt/input/actions.h"
#include "xt/input/held.h"
#include "xt/input/wndproc.h"
#include "xt/render/render.h"

// Defined in the Win32 backend, which leaves it out of its header.
ImGuiKey ImGui_ImplWin32_KeyEventToImGuiKey(WPARAM wParam, LPARAM lParam);

namespace xt::input::keyboard
{
    namespace
    {
        // A quick tap can be over in one source before the other reports it. The same key going down again from a
        // different source this soon is that tap, not a new press.
        constexpr ULONGLONG EchoMs = 120;
        // DirectInput presses in a row with no key message in between before the window counts as silent. Then
        // DirectInput has to do the typing too.
        constexpr int SilentAfter = 3;

        std::mutex lock;
        std::array<uint8_t, 256> heldBy{};
        std::array<bool, 256> taken{};
        std::array<bool, 256> lastTaken{};
        std::array<uint8_t, 256> pressedBy{};
        std::array<ULONGLONG, 256> pressedAt{};
        int sinceWindow = 0;
        std::atomic<bool> wantsText = false;
        std::atomic<bool> capturing = false;
        std::atomic<bool> altTried = false;
        // Under `lock`.
        Combo captured;

        bool Held(UINT key)
        {
            return heldBy[key] != 0;
        }

        // With the lock held. The sides are told apart by some sources and not by others.
        Combo WithHeld(UINT key)
        {
            return {key, Held(VK_CONTROL) || Held(VK_LCONTROL) || Held(VK_RCONTROL),
                Held(VK_SHIFT) || Held(VK_LSHIFT) || Held(VK_RSHIFT)};
        }

        bool IsModifier(UINT key)
        {
            return key == VK_SHIFT || key == VK_CONTROL || key == VK_MENU || (key >= VK_LSHIFT && key <= VK_RMENU);
        }

        // With the lock held. True when the press is a hotkey's.
        bool TakeHotkey(UINT key)
        {
            if (MenuOpen() && (capturing || Typing() || wantsText))
                return false;
            // AltGr comes with a Ctrl of its own, and not every source reports the Alt.
            if (GetAsyncKeyState(VK_MENU) & 0x8000)
                return false;
            return hotkeys::Press(WithHeld(key), UsesKey(key));
        }

        // The menu's keys. Esc is only Back in the controller layout, since the keyboard and mouse menu leaves it to the
        // game.
        bool ActionOf(UINT key, Action& action)
        {
            switch (key)
            {
            case VK_UP:
                action = Action::Up;
                return true;
            case VK_DOWN:
                action = Action::Down;
                return true;
            case VK_LEFT:
                action = Action::Left;
                return true;
            case VK_RIGHT:
                action = Action::Right;
                return true;
            case VK_RETURN:
                action = Action::Select;
                return true;
            case VK_BACK:
                action = Action::Back;
                return true;
            case VK_ESCAPE:
                action = Action::Back;
                return !KeyboardLayout();
            case VK_PRIOR:
                action = Action::PrevTab;
                return true;
            case VK_NEXT:
                action = Action::NextTab;
                return true;
            case VK_DELETE:
                action = Action::Reset;
                return true;
            case VK_SPACE:
                action = Action::Options;
                return true;
            case 'B':
                action = Action::Hotkey;
                return KeyboardLayout();
            default:
                return false;
            }
        }

        bool Repeats(Action action)
        {
            return action == Action::Up || action == Action::Down || action == Action::Left || action == Action::Right;
        }

        void Pressed(UINT key)
        {
            // With the menu closed the open key always opens it, whatever still waits for a key.
            if (key == ToggleKey() && !(capturing && MenuOpen()))
            {
                RequestToggle();
                return;
            }
            if (capturing)
            {
                if (IsModifier(key))
                    return;
                if (GetAsyncKeyState(VK_MENU) & 0x8000)
                {
                    NoteAltTried(key);
                    return;
                }
                captured = WithHeld(key);
                capturing = false;
                return;
            }
            if (key == CursorKey())
            {
                RequestCursorToggle();
                return;
            }
            // In a box, Enter keeps what's typed and Esc drops it. The letters come as characters.
            if (Typing())
            {
                if (key == VK_RETURN)
                    Push(Action::Select);
                else if (key == VK_ESCAPE)
                    Push(Action::Back);
                return;
            }
            Action action;
            // While the keyboard and mouse menu types in a box, ImGui gets the keys and they move nothing.
            if (!ActionOf(key, action) || (KeyboardLayout() && wantsText))
                return;
            Push(action);
            if (Repeats(action))
                Hold(action, true);
        }

        void Released(UINT key)
        {
            Action action;
            if (ActionOf(key, action) && Repeats(action))
                Hold(action, false);
        }

        // With the lock held. What a DirectInput key did, for the keyboard and mouse menu. ImGui drops an event that
        // matches what it already has, so a key the window also reported counts once.
        void FeedImGui(UINT key, bool down)
        {
            std::scoped_lock held(render::InputLock());
            if (!ImGui::GetCurrentContext())
                return;
            ImGuiIO& io = ImGui::GetIO();
            io.AddKeyEvent(ImGuiMod_Ctrl, Held(VK_CONTROL) || Held(VK_LCONTROL) || Held(VK_RCONTROL));
            io.AddKeyEvent(ImGuiMod_Shift, Held(VK_SHIFT) || Held(VK_LSHIFT) || Held(VK_RSHIFT));
            io.AddKeyEvent(ImGuiMod_Alt, Held(VK_MENU) || Held(VK_LMENU) || Held(VK_RMENU));
            const ImGuiKey mapped = ImGui_ImplWin32_KeyEventToImGuiKey(key, 0);
            if (mapped != ImGuiKey_None)
                io.AddKeyEvent(mapped, down);
        }

        // With the lock held. The character a key makes, for a game whose window gets no key messages to turn into
        // characters.
        void Type(UINT key)
        {
            BYTE state[256]{};
            for (UINT each = 0; each < 256; ++each)
                if (Held(each))
                    state[each] = 0x80;
            if (state[VK_LSHIFT] || state[VK_RSHIFT])
                state[VK_SHIFT] = 0x80;
            if (state[VK_LCONTROL] || state[VK_RCONTROL])
                state[VK_CONTROL] = 0x80;
            if (state[VK_LMENU] || state[VK_RMENU])
                state[VK_MENU] = 0x80;
            if (GetKeyState(VK_CAPITAL) & 1)
                state[VK_CAPITAL] = 1;
            wchar_t made[4]{};
            // The last flag keeps this from eating a dead key the game is in the middle of.
            const int count = ToUnicode(key, MapVirtualKeyW(key, MAPVK_VK_TO_VSC), state, made, 4, 4);
            for (int i = 0; i < count; ++i)
            {
                const wchar_t character = made[i];
                const bool printable = character >= 0x20 && character != 0x7F;
                if (KeyboardLayout())
                {
                    std::scoped_lock held(render::InputLock());
                    if (printable && ImGui::GetCurrentContext())
                        ImGui::GetIO().AddInputCharacterUTF16(character);
                }
                else if (printable || character == L'\b')
                    PushText(character);
            }
        }
    }

    bool OnKey(Source source, UINT key, bool down, bool repeat)
    {
        if (!key || key >= 256)
            return false;
        const auto bit = static_cast<uint8_t>(1u << static_cast<int>(source));
        // Anything but the window. A game that reads one of those may leave its window without key messages.
        const bool direct = source != Source::Window;

        std::scoped_lock guard(lock);
        if (!direct)
            sinceWindow = 0;
        // The keyboard and mouse menu with the pointer, which reads its keys through ImGui.
        const bool menuKeys = MenuOpen() && KeyboardLayout() && CursorMode();

        if (!down)
        {
            const bool was = taken[key];
            heldBy[key] &= static_cast<uint8_t>(~bit);
            if (!heldBy[key])
            {
                taken[key] = false;
                if (was)
                    Released(key);
            }
            if (direct && menuKeys)
                FeedImGui(key, false);
            return was;
        }

        // Down again from the same source with no repeat means its release went missing, so this is a new press.
        if ((heldBy[key] & bit) && !repeat)
        {
            heldBy[key] = 0;
            taken[key] = false;
        }
        const bool held = heldBy[key] != 0;
        heldBy[key] |= bit;
        if (held)
            return taken[key];

        const ULONGLONG now = GetTickCount64();
        if (pressedBy[key] != bit && now - pressedAt[key] < EchoMs)
        {
            taken[key] = lastTaken[key];
            return taken[key];
        }
        pressedBy[key] = bit;
        pressedAt[key] = now;
        if (direct && sinceWindow < SilentAfter)
            ++sinceWindow;

        const bool focused = Focused();
        if (focused)
            SetLastDevice(Device::Keyboard);
        const bool hotkey = focused && TakeHotkey(key);
        taken[key] = hotkey || (focused && UsesKey(key));
        lastTaken[key] = taken[key];
        if (taken[key] && !hotkey)
            Pressed(key);
        if (direct && menuKeys)
            FeedImGui(key, true);
        if (direct && sinceWindow >= SilentAfter && MenuOpen() && (Typing() || (menuKeys && wantsText)))
            Type(key);
        return taken[key];
    }

    void Clear()
    {
        std::scoped_lock guard(lock);
        for (UINT key = 0; key < 256; ++key)
            if (taken[key])
                Released(key);
        heldBy.fill(0);
        taken.fill(false);
    }

    void Capture(bool on)
    {
        std::scoped_lock guard(lock);
        captured = {};
        capturing = on;
        altTried = false;
    }

    bool Capturing()
    {
        return capturing;
    }

    Combo TakeCaptured()
    {
        std::scoped_lock guard(lock);
        return std::exchange(captured, {});
    }

    bool TakeAltTried()
    {
        return altTried.exchange(false);
    }

    void NoteAltTried(UINT key)
    {
        // Alt + Tab is only the player leaving.
        if (capturing && !IsModifier(key) && key != VK_TAB)
            altTried = true;
    }

    void SetWantsText(bool text)
    {
        wantsText = text;
    }

    bool WantsText()
    {
        return wantsText;
    }
}

namespace xt::input::held
{
    bool Key(UINT key)
    {
        if (!key || key >= 256 || !Focused())
            return false;
        std::scoped_lock guard(keyboard::lock);
        return keyboard::Held(key);
    }
}
