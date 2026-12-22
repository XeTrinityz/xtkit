#pragma once

#include <imgui.h>

#include "xt/features/browser.h"

// The keyboard and mouse look of a browser tab: category chips, sort and view along the top, the grid or list of
// entries, and the selected one's card on the right.
namespace xt::novus
{
    // How the shell draws a row and a button, so the browser's controls confirm and flash like every other row.
    using RowDrawer = void (*)(Feature* row);
    using ButtonDrawer = void (*)(xt::Button* button, float width);

    // Render thread. Fills `size` from the cursor.
    void DrawBrowser(Browser& browser, ImVec2 size, RowDrawer row, ButtonDrawer button);
}
