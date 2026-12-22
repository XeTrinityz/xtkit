#pragma once

#include <imgui.h>

// Every glyph the kit draws, to look through and check each is used where it fits.
namespace sandbox::glyphs
{
    // A page with every glyph in a browser, grouped and searchable.
    void AddPage();

    // All of them on one sheet filling the screen, with their names, for --contact-sheet.
    void DrawSheet(ImDrawList* draw, ImVec2 screen);
}
