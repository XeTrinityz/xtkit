#pragma once

#include <imgui.h>

#include "xt/features/browser.h"

// The keyboard and mouse look of a browser tab: the chips that filter the list, the grid or list of entries, and the
// selected one's card on the right.
namespace xt::novus
{
    // How the shell draws a button, so the browser's confirm and flash like every other one. True when it ran. With no
    // `tip` its help doesn't show on hover.
    using ButtonDrawer = bool (*)(xt::Button* button, float width, bool tip);
    // The row the pointer or the focus ring is on, with where it is, or no row.
    struct Pointed
    {
        const Feature* row = nullptr;
        ImVec2 min;
        ImVec2 max;
    };
    // How the shell draws an entry's own rows, small and two to a line where they fit.
    struct CellDrawer
    {
        float (*height)(const std::vector<Feature*>& rows, float width);
        // From the cursor.
        Pointed (*draw)(const std::vector<Feature*>& rows, float width);
    };

    // Render thread. Fills `size` from the cursor. The selected entry's card is `paneW` wide, so its edge can line up with
    // the search over it.
    void DrawBrowser(Browser& browser, ImVec2 size, float paneW, ButtonDrawer button, const CellDrawer& cells);

    // What a browser has in the page head, beside the search: its buttons for the whole list, then the sort and the view.
    // They're there with nothing picked and with an empty list. In less room the sort is only its arrow, and then the
    // buttons go behind one. A list whose column names sort by everything has no sort here, so it takes the page's width
    // and the pane's, the same as DrawBrowser gets.
    [[nodiscard]] float BrowserHeadWidth(const Browser& browser, float room, float pageW, float paneW);
    // Render thread, from the cursor. Give it the room the width was asked with.
    void DrawBrowserHead(Browser& browser, float room, float pageW, float paneW, ButtonDrawer button);
}
