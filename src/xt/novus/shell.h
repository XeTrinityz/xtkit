#pragma once

// The keyboard and mouse layout: a window with a page rail, tabs and cards, drawn from the catalog. It runs on ImGui's
// own input, which the window procedure hands it while it's open.
namespace xt::novus
{
    // Render thread, every frame from menu::Frame. False once it has nothing left to draw.
    bool Frame(bool open);
    // Puts the window on a page's tab, by index.
    void Show(int page, int tab);
    // Where the menu is, for the other layout to pick up. A tab of -1 keeps the page's own.
    bool Where(int& page, int& tab);
    // Any thread. Whether the pointer or the ring is on a row that can take a hotkey, so B is the menu's.
    bool HotkeyOffered();
}
