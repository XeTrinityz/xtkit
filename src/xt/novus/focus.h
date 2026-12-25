#pragma once

#include <vector>

#include <imgui.h>

#include "xt/input/actions.h"

// The keyboard focus ring of the keyboard and mouse layout. Widgets register as stops while they draw, and the arrow
// keys move between last frame's stops. ImGui's own keyboard navigation stays off.
namespace xt::novus::focus
{
    enum class Kind
    {
        Rail,
        Tabs,
        Field,
        // Anything on the page itself. The ring starts on the first one, or on the `preferred` one when there is one.
        Body,
        // A row whose value Left and Right step, so those keys don't move off it.
        Value,
    };

    // Once a frame before anything registers, with the keys meant for the menu.
    void Begin(const std::vector<input::Press>& actions);
    // Registers a stop for this frame, before the widget culls itself. True when it has the ring. `preferred` is the one
    // that's picked in a list. The ring starts there, and comes back there from beside the list.
    bool Item(ImGuiID id, ImVec2 min, ImVec2 max, Kind kind, bool preferred = false);
    // Enter was pressed on this stop this frame.
    [[nodiscard]] bool Pressed(ImGuiID id);
    // How many steps Left and Right moved the focused Value stop this frame, taken once.
    [[nodiscard]] int Step();
    // The reset key or the options key came this frame with the ring on a stop.
    [[nodiscard]] bool ResetPressed();
    [[nodiscard]] bool OptionsPressed();
    // The hotkey key came this frame, with the ring up or not.
    [[nodiscard]] bool HotkeyPressed();
    // The ring is up, so keys are driving the menu.
    [[nodiscard]] bool Shown();
    // Backspace, for the popup or dialog on top. Taken once.
    [[nodiscard]] bool TakeBack();
    // After the last stop. Handles a Back nobody took and draws the ring.
    void Draw();
}
