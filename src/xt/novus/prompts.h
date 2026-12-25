#pragma once

#include <string>
#include <vector>

#include <imgui.h>

#include "xt/input/actions.h"

// Button and key prompts, drawn by the kit for a keyboard, an Xbox pad and a PlayStation pad, so no mod has to find
// them in its game.
namespace xt::novus::prompts
{
    // What a prompt stands for. Pairs show both buttons in one.
    enum class Hint
    {
        Move,
        Change,
        Select,
        Back,
        Reset,
        Options,
        Tabs,
        // One side of Tabs on its own, for a bumper that does something else, like shift on the on-screen keyboard.
        PrevTab,
        NextTab,
        // Keyboard only, the key that gives the menu a pointer.
        Cursor,
        // Keyboard only, keep or cancel what's typed.
        Enter,
        Escape,
        // What opens and closes the menu: the open key, or both sticks pressed in.
        Open,
        // Keyboard only, puts a hotkey on what the pointer is on.
        Hotkey,
        // Mouse only. A pad shows nothing for these.
        LeftClick,
        RightClick,
        MiddleClick,
        DoubleClick,
        Wheel,
    };

    struct Prompt
    {
        Hint hint;
        std::string label;
        // The one that matters most in the row, which stands out from the rest.
        bool strong = false;
    };

    // Which pad's buttons to show. The device used last, unless Settings pins a pad style.
    input::Device Device();

    // The glyph alone, its left edge at `at.x` and centred on `at.y`. Returns its width.
    float DrawHint(ImDrawList* dl, input::Device device, Hint hint, ImVec2 at, float height, float alpha = 1.f);
    float HintWidth(input::Device device, Hint hint, float height);

    // A row of prompts with their labels, laid out from the right edge leftwards when `rightAligned`. Returns the width.
    float DrawRow(ImDrawList* dl, const std::vector<Prompt>& prompts, ImVec2 at, float height, float labelSize,
        bool rightAligned = false, float alpha = 1.f);
    float RowWidth(const std::vector<Prompt>& prompts, float height, float labelSize);

    // The free camera's controls for the device used last, in a panel at the top centre of the screen: move, look, up,
    // down and teleport, plus fast and speed on a keyboard. The kit owns those keys, so it draws them. `title` goes on
    // the left and `note` on the right, like the speed. Fades in while `shown` and out after. Render thread, from a
    // mod's overlay, every frame.
    void DrawCameraPanel(ImDrawList* dl, const ImVec2& display, const char* title, const char* note, bool shown);
}
