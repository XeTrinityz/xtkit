#pragma once

#include <vector>

#include "xt/novus/prompts.h"

// The controller layout. A sheet down one side of the screen that a pad drives by focus alone, with no pointer.
// Pages, tabs and a row's own options are lists the player steps into with A and back out of with B, so the menu needs
// only the D-pad, the face buttons and the bumpers. The triggers and the right stick stay with the game.
namespace xt::novus::pad
{
    // Reference pixels, 1080p. Toasts in this layout are built from the same ones.
    inline constexpr float Margin = 32;
    inline constexpr float LabelSize = 20;
    inline constexpr float HelpSize = 16;

    // Render thread, every frame between ImGui::NewFrame and ImGui::Render, after the theme is resolved. False once it
    // has nothing left to draw.
    bool Frame(bool open);
    // Puts the sheet on a page's tab, by index, as if the player had stepped in from the top.
    void Show(int page, int tab);
    // Where the menu is, for the other layout to pick up. False on the page list.
    bool Where(int& page, int& tab);
    // Screen pixels to one of this layout's reference pixels, open or not. It isn't the theme's scale.
    float Scale();
    // What the prompt bar said in the last frame, for checks.
    const std::vector<prompts::Prompt>& Prompts();
    // The player has the sheet on the right side of the screen, open or not.
    bool OnRight();
}
