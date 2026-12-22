#pragma once

// The controller layout. A sheet down one side of the screen that a pad drives by focus alone, with no pointer.
// Pages, tabs and a row's own options are lists the player steps into with A and back out of with B, so the menu needs
// only the D-pad, the face buttons and the bumpers. The triggers and the right stick stay with the game.
namespace xt::novus::pad
{
    // Render thread, every frame between ImGui::NewFrame and ImGui::Render, after the theme is resolved. False once it
    // has nothing left to draw.
    bool Frame(bool open);
    // Puts the sheet on a page's tab, by index, as if the player had stepped in from the top.
    void Show(int page, int tab);
    // Where the menu is, for the other layout to pick up. False on the page list. A tab of -1 is a page's tab list.
    bool Where(int& page, int& tab);
}
