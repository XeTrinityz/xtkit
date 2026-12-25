# xtkit

The menu and plumbing my C++ mods share, so every one of them looks and handles the same.

It has the menu in two layouts, a window for keyboard and mouse and a sheet for a controller, the row types (toggle,
slider, choice, button, group, readout, text field), settings.toml, keyboard, mouse and pad input, the DX11 and DX12
Present hooks, logs, pattern scans and MinHook hooks. Nothing in it knows about any one game.

## Using it in a mod

Add it to the mod as a submodule and pull it in from CMake.

```
git submodule add https://github.com/XeTrinityz/xtkit.git external/xtkit
```

```cmake
set(XTKIT_DIR "${CMAKE_SOURCE_DIR}/external/xtkit" CACHE PATH "xtkit source folder")
add_subdirectory("${XTKIT_DIR}" xtkit)
target_link_libraries(MyMod PRIVATE xtkit::xtkit)
```

The mod's vcpkg.json needs imgui (dx11-binding, dx12-binding, win32-binding, freetype), minhook, nlohmann-json and
tomlplusplus. Copy `builtin-baseline` from the kit's vcpkg.json too. The baseline picks the imgui version, and the kit
won't build on an older imgui.

## Updating

Each release is tagged, like `v0.1.0`. To move a mod to a newer one:

```
git -C external/xtkit fetch --tags
git -C external/xtkit checkout v0.4.0
git add external/xtkit
```

Read [CHANGELOG.md](CHANGELOG.md) first. Each release lists what a mod has to change, like renamed calls, new vcpkg
packages, a new baseline or settings.toml keys that moved. The kit doesn't keep old names around, so a player's
settings can reset after an update. The log's first line says which kit a mod was built on.

A mod's whole start and stop is one block in its main file. The kit writes DllMain, starts everything in the right
order on its own thread, adds the Settings page, reads settings.toml, and at shutdown puts every feature back on the
game thread before it lets go.

```cpp
#include "xt/entry.h"

XT_MOD({
    .game = "Pacific Drive",      // the mod is "That Pacific Drive Mod"
    .version = "1.3.0",
    .download = "https://www.nexusmods.com/pacificdrive/mods/1",  // optional, turns on the update check
    .pages = &pages::Add,
    .art = &art::Load,            // optional, game art for rows through xt::ui::icons
    .start = &game::Start,        // scans, and the game-thread hook that calls xt::ticker::Tick
    .stop = &game::Stop,
});
```

The rest of `xt::Setup` is optional: `early` for hooks that must go in before the game makes its window, which runs
inside DllMain, `settings` for the mod's own cards on the Settings page, `loaded` for anything that depends on a saved
setting, `ticks` for the mod's own work around the 20 Hz ticks, and `overlay` for anything else drawn outside the
menu. `xt::game::Post` runs a job on the game thread from anywhere. A loader that unloads
mods calls the exported `xt_Shutdown`.

With `download` set, the mod asks GitHub for the latest release of its repo when the game starts. The repo is
`XeTrinityz/` and the mod's id, like `XeTrinityz/ThatPacificDriveMod`, and has to be public. If the release's tag, like
`v1.4.0`, is newer than `version`, the player gets a note and a button that opens the `download` page. Nothing is
downloaded, and Check for Updates on the About tab turns it off. Put the file on Nexus before the GitHub release goes up.

The kit calls the mod "That <Game> Mod" and draws that title, its mark and the About page itself. Pages and cards use
the kit's own glyphs by name, so a mod with no game art still looks finished.

Players put their own hotkeys on rows in the keyboard and mouse menu, by pointing at one and pressing B, or by clicking
the keycap that shows after its name. Every switch, slider, choice and button can have one and a mod does nothing for it.
They're saved by the row's id under `[hotkeys]` in settings.toml, so a row that gets a new id loses its hotkey. The key's
press runs the row the same way the menu does, so `block` and `wait` hold for it too.

A page looks like this.

```cpp
auto& page = AddPage("Player", "user");
auto& basics = AddTab(page, "Basics");
auto* god = Make<Toggle>("player.basics.god", "Invincibility", "Nothing hurts you");
god->tick = [] { game::SetGod(true); };
Add(basics, "Health", {god}).Look("shield", "rose");
```

A big list from the game, like every item, goes in a browser that takes a whole tab. The mod gives the entries, the
art and what to do with one. The kit draws it in both layouts.

```cpp
auto* spawn = Make<Browser>("items.spawn", "Spawn", "Every item there is");
spawn->categories = {{"Weapons", "crosshair", "rose"}, {"Food", "heart", "emerald"}};
spawn->columns = {{"Weight", " kg"}, {"Value", ""}};
spawn->primary = {"Spawn", [](const browse::Entry& entry, int count) { return game::Spawn(entry.key, count); }, 99};
spawn->art = &art::Read;
AddBrowser(page, "Spawn", spawn);
spawn->Set(game::ReadItems());
```

An entry's `about` is a few lines of text. One like `Perks: Bold Level 2` shows as a name and its value. `spawn->more`
gives an entry rows of its own, like a typed durability or a Repair button. They sit with its actions.

Set `spawn->primary.many = true` when the action also makes sense for several entries at once. The browser then gets a
Select switch, and the action runs for each one that's selected.

Glyph names are listed in the sandbox's Glyphs page and on the contact sheet `dev/shots.ps1` makes. A name the kit
doesn't know is logged at start.

`xt::novus::menu::Show("Items", "Spawn")` puts the menu on a page's tab, like for a hotkey that opens a list.

`xt::toast::Success("Saved")` and its Info, Warn and Error siblings show a short note from any thread, beside the menu or
in a corner while it's closed. `xt::toast::Success("Refill", "Topped up 12.")` puts a title over it.

`xt::scan::Need` finds a pattern that must match once and logs what stops working when it doesn't.
`xt::hooks::CreateAt` hooks a function found that way, and `xt::patch::Patch` swaps a few bytes of the game's code while
a feature is on.

`xt::markers::Set("enemies", list)` draws markers over the game, with a label, a distance fade and a bar. The mod gives
the world positions and a projector that says where each lands on screen. Give a marker a `glyph` and it's drawn as a
round pin that opens when it's near or looked at and is a dot when it's far. `xt::markers::AddRows(tab, "world.look")` lets
the player pick only icons or dots, the size, the opacity and whether distances show.

A mod's overlay can draw the same button prompts the menu does, for the pad or keyboard in use, with
`xt::novus::prompts::DrawRow`. A free camera's key hints are one call.

## Unreal games

`xtkit_unreal(ThatGameMod ENGINE 5.2 LAYOUT game/layout.h)` compiles the kit's Unreal layer into the mod: the object array,
names, properties by name, `ProcessEvent`, the game thread and console variables, under `xt::unreal`. The kit has the
code and none of the numbers. The layout header is the mod's, with every offset, vtable slot, flag and pattern of its
game's engine in `namespace xt::unreal::off`. Vectors are floats before UE 5 and doubles after. A mod that doesn't call it
has none of this in it.

## Developer tools

These need Python 3.11 or newer. The first three only work with a dev build, one that calls `xtkit_hotload`.

`dev/remote.py` drives the menu of a running game through a local pipe, by row id and without focus. `list` shows every
row, `set player.god on` sets one, `press` and `run` do what a click does, and `save lists.json` writes down what every
browser holds. `--help` has the rest. A button that asks first is refused until it gets `--yes`.

`dev/checks.py` runs the checks in a mod's `dev/checks.toml` and sorts every row into seen working, partly checked or never
run. A row that took its value is only partly checked. It counts as seen when something read from the game proves it.

`dev/shoot.py` draws the pages in a plan to transparent PNGs, in either layout. It needs `xtkit_shots(<target>)` in the
mod's CMakeLists.txt after `xtkit_hotload`. `xtkit_mod` already does both.

`dev/update.py` builds every mod in `dev/mods.toml` on this copy of the kit and draws all their pages. It lists what the
changelog asks of each mod and puts the pages that changed side by side. It can also install the builds and make the zips.
`--help` has the rest.

`dev/pack.py` makes a mod's release zip from its release build and `dev/mod.toml`. It refuses a build that's out of date,
needs a runtime or has any of the dev tools in it.

`dev/drive.py` works every row of the sandbox through the pipe and checks each one. With
`--exe build/release/offline/Release/xtoffline.exe --serve` it opens no window.

## Building on its own

`dev/build.ps1` builds the library alone, plus the sandbox. It needs Visual Studio with the C++ CMake tools.

## Sandbox

`build/release/sandbox/Release/xtsandbox.exe` is a stand-in game with the menu on it. It has sample pages with every
kind of row, so the menu can be tried without starting a game. It sets itself up the same way a mod does, in
`sandbox/main.cpp`.

Options pick how the game reads its input, so it can act like the games the kit has trouble with. `--help` lists them.

- `--api d3d11` or `d3d12`.
- `--keys` from the window, raw input or DirectInput. `dinput-exclusive` leaves the window with no key messages, like
  Metro Exodus in fullscreen.
- `--mouse` from the window, raw input or an exclusive DirectInput mouse. The game puts the cursor back in the middle
  every frame unless `--recenter off`.
- `--pad` picks the XInput library. `fake` and `fake-nested` are stand-ins a script can press buttons on. The nested one
  reads through two libraries, like Metro Exodus does.
- `--early` hooks the kit in before the game makes its swap chain.
- `--prompts xbox` or `playstation` pins the pad's button prompts.
- `--items 3000` fills the Spawn browser with that many entries, for a stress run.
- `--contact-sheet` draws every glyph with its name over the game.

- `--hdr pq` and `--hdr scrgb` give the game an HDR picture. Windows has to have HDR on to show it.
- `--background` opens it behind every other window, for driving it with `dev/remote.py`.

The lines at the bottom right show what reached the game.

`--script` plays a test from `sandbox/scripts` with real keyboard and mouse input, takes screenshots and checks what the
menu and the game saw. `dev/sandbox.ps1` plays every script on every kind of input and lists what failed. A script
brings the window to the front for a few seconds, and won't start while a fullscreen window is in front.

`dev/shots.ps1` takes the screenshots the design is checked against: each layout at 1080p and 4K on D3D11 and D3D12,
and the glyph contact sheet. The window can be bigger than the screen for the 4K ones.

## License

All rights reserved. Free to download and use for yourself. Re-uploading, selling, modifying or reusing any of it needs
my permission. See `LICENSE`.
