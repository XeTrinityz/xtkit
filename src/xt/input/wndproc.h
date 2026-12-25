#pragma once

#include <string>
#include <string_view>
#include <windows.h>

#include "xt/input/keyboard.h"

namespace xt::input
{
    // Subclasses the game window and starts every other reader: raw input, DirectInput, the cursor and the pads. The
    // game loses a key only while the menu is using it. While the menu has the pointer it takes the mouse too.
    bool Init(HWND window);

    // False when another mod hooked the window after us, so ours can't be taken out safely.
    bool Shutdown();

    // From the render thread. The menu closes on the game thread, which owns the cursor.
    void Close();

    // From any thread. The menu opens or closes on the game thread.
    void RequestToggle();

    bool MenuOpen();
    // Whether the menu opened, or last opened, as the keyboard and mouse one, which ImGui draws on its own input.
    bool KeyboardLayout();
    bool CursorMode();
    // The window Init took. Null before that.
    HWND Window();
    // Any thread. The key that opens the menu, as a virtual key.
    UINT ToggleKey();
    // Any thread. The key that flips cursor mode, as a virtual key.
    UINT CursorKey();
    // From any thread. Cursor mode flips on the game thread, while the menu is open.
    void RequestCursorToggle();
    // From the Open Key row. False when the key can't be used, and the old one stays. Taking the cursor key moves the
    // cursor to the old open key.
    bool SetToggleKey(std::string_view name);
    // From the welcome or the settings. False when the key can't be used, like the left button or the open key.
    bool SetCursorKey(std::string_view name);
    // A key's name as [keys] spells it, like "F2" or "MOUSE3". Empty for one it doesn't name.
    std::string NameOfKey(UINT code);
    // The other way round. 0 for a name it doesn't know and for a key the menu can't do without.
    UINT KeyNamed(std::string_view name);
    // Render thread. For a "press a key" prompt: the next key or extra mouse button that goes down is kept from the
    // game and comes back from TakeCapturedKey, named as [keys] spells it. Only while the game window is in front.
    void CaptureNextKey(bool on);
    std::string TakeCapturedKey();
    // The same with what was held, and for any key at all, like Esc. Its key is 0 until there is one.
    Combo TakeCapturedCombo();
    // The cursor key in use, which is F2 when [keys] asked for one that can't be used.
    std::string CursorKeyName();

    // Any thread. Whether a key going down right now is the menu's. The open key always is. The rest only while the
    // menu is open and has a use for them, so the game keeps every other key.
    bool UsesKey(UINT key);
    // Any thread. The last device or the Layout row changed. On Auto the open menu switches layout at once.
    void DeviceChanged();
    // From the render thread, when Windows stopped drawing the cursor while the menu has the pointer.
    void RequestPointer();
}
