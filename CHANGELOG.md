# Changelog

Each release lists what a mod has to change to move to it under "Mod changes". Everything else is under "Changes".

## Unreleased

### Mod changes

- `Setup::early` runs inside `Start`, on the thread that loads the mod, and no longer on the start thread. Under
  `XT_MOD` that is the loader lock, so it mustn't load a library or wait on another thread.

### Changes

- The kit's mark is T ? M, for "That <Game> Mod", in place of the hex nut.
- `xt::scan::Need`, `NeedGlobal`, `Pointers`, `Needed` and `Missed`, `xt::hooks::CreateAt` and `EnableMade`, and
  `xt::patch`.
- `xt::markers` draws world markers from a projector the mod gives.
- `Setup::settings` adds a mod's own cards to the Settings page.
- `browse::Outcome::pending` for a browser action that ends later.
- `Browser::picks` for choices that belong to a whole browser, like where a given item goes.
- `Browser::more` for rows that belong to one entry, like a part's Health %.
- `Browser::Listed()` says whether the menu is showing a browser's list.
- `Browser::SelectedKey()` gives the selected entry's key from any thread while the list shows.
- A row's `Feature::icon` is drawn before its label in both layouts. A card with a picture on any row keeps the column
  for all of them.
- `Feature::wait` locks a row without turning its feature off, and `Feature::Stopped()` gives the reasons that do.
- `markers::Marker::icon` draws one of the mod's pictures on the spot in place of the chevron.
- `novus::prompts::DrawCameraPanel` shows the free camera's controls from a mod's overlay.
- No feature ticks again after the unload restore, so a hot reload no longer stacks a value a feature holds.
- `Feature::Work()` marks a row busy with a job that ends later, and `Working()` says so until its `Flash` or ten
  seconds. A browser's actions do it themselves. A button isn't pressed again while it's busy.
- `Slider::parse` reads a value typed the way `text` shows it, like 14:30.
- A browser with no category chips and no filter starts its list level with the sort in the keyboard and mouse layout.
- `prompts::Hint::PrevTab` and `NextTab` draw one bumper on its own.
- Del and Space are the menu's while keys drive the keyboard and mouse layout, for reset and options, and don't reach
  the game then.
- The mouse stays with the menu in a DirectInput game run under the Steam overlay. The overlay gives a mouse its own
  read functions, and the kit only hooked the keyboard's.

## 0.1.0

The first release. The menu in both layouts, settings.toml, input, the DX11 and DX12 hooks, logs, scans and hooks.

### Mod changes

- None. Built against imgui 1.93.1, with the vcpkg baseline in vcpkg.json.
