#pragma once

#include <string>
#include <string_view>
#include <vector>

// settings.toml in the data folder. Each part of a feature's id but the last is a table, so page.tab.name is
// [page.tab] name. Plus [keys] and [hotkeys].
namespace xt::settings
{
    // Once at start, after the pages are added and before the first frame.
    void Load();

    // Saved rows whose id goes on from another's, like world.enemies.style next to world.enemies. A key in the file can't
    // be a value and a table, so one of the two isn't saved. Load logs them.
    std::vector<std::string> Clashes();

    // A feature changed. Saves one second after the last change, from Update.
    void Touched();
    // Every frame on the render thread. The first one also runs `changed` on each row the file set.
    void Update();
    // Writes now if anything changed. For shutdown and the game closing.
    void SaveNow();

    // The key name bound to a menu action in [keys], like "F1".
    std::string Key(std::string_view action);
    // Binds a menu action to a key name, like the Open Key row does. Saved like any change.
    void SetKey(std::string_view action, std::string name);
}
