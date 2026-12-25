#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "xt/input/keyboard.h"

namespace xt
{
    class Feature;
}

// The keys a player puts on rows from the keyboard and mouse menu. A mod has nothing to set up. They're kept in
// settings.toml under [hotkeys], by the row's id.
namespace xt::hotkeys
{
    using input::Combo;

    struct Saved
    {
        std::string id;
        // Like "CTRL+SHIFT+F2".
        std::string combo;
        // The value a slider's hotkey goes back to.
        std::optional<float> value;
    };

    // Whether a row can have one. Rows that only show, open or take typing can't.
    bool Allowed(const Feature& row);
    // The row's keys as keycaps show them, like {"Shift", "F2"}. Empty when it has none.
    std::vector<std::string> KeysOf(const Feature& row);
    // Whether a search for `query` means this row's hotkey, like "shift+f2". "hotkey" finds every row with one.
    bool Matches(const Feature& row, std::string_view query);

    // Render thread. False when the key can't be a hotkey, and the row keeps the one it had. A combination another row
    // had moves to this one.
    bool Bind(const Feature& row, const Combo& combo);
    void Clear(const Feature& row);
    // Takes a key by itself off the row that has it, for the menu's own key.
    void Release(UINT key);

    // Any thread. A key went down with these held. True when it's a hotkey, which then runs on the next frame. The one
    // that asks for the most held keys wins, so F2 still works while the player sprints with Shift. `menus` says the menu
    // has a use for the key, and then only one with Ctrl or Shift counts.
    bool Press(const Combo& combo, bool menus);
    // Render thread, every frame, with the menu open or not. Runs what was pressed.
    void Frame();

    // For settings.toml.
    void Restore(std::vector<Saved> saved);
    std::vector<Saved> All();
}
