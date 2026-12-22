#pragma once

#include <imgui.h>

#include "xt/features/browser.h"

// The keyboard and mouse look of a browser tab: category chips, sort and view along the top, the grid or list of
// entries, and the selected one's card on the right.
namespace xt::novus
{
    // How the shell draws a row and a button, so the browser's controls confirm and flash like every other row. The
    // button's is true when it ran.
    using RowDrawer = void (*)(Feature* row);
    using ButtonDrawer = bool (*)(xt::Button* button, float width);
    // How the shell draws a run of rows, with the buttons among them sharing lines.
    using RowsDrawer = void (*)(const std::vector<Feature*>& rows);

    // Render thread. Fills `size` from the cursor.
    void DrawBrowser(Browser& browser, ImVec2 size, RowDrawer row, ButtonDrawer button);
    // The same, with `more` drawing the selected entry's own rows, Browser::More, under its actions. Without it they
    // are drawn one by one with `row`.
    void DrawBrowser(Browser& browser, ImVec2 size, RowDrawer row, ButtonDrawer button, RowsDrawer more);

    // The browser's buttons for the whole list. They go in the page head beside the search, so they're there with
    // nothing picked and with an empty list. Side by side when `room` holds them all, or else behind one Actions
    // button.
    // The width they take, or 0 for a browser with none.
    [[nodiscard]] float BrowserExtrasWidth(const Browser& browser, float room);
    // Render thread, from the cursor. Give it the room the width was asked with.
    void DrawBrowserExtras(Browser& browser, float room, ButtonDrawer button);
}
