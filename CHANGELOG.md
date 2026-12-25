# Changelog

Each release lists what a mod has to change to move to it under "Mod changes". Everything else is under "Changes".

## Unreleased

### Mod changes

- An Unreal mod with markers on things that move can give each one a `Marker::mover`, hand the actors to `camera::Track` and
  pass `camera::Place` to `markers::SetPlacer`. It isn't required, but those markers jump a little until it does.

### Changes

- Markers on things that move stay on them. The Unreal layer keeps where each one was together with that frame's camera, so
  both come from the frame on screen.
- `markers::SetPlacer` lets a mod say where a moving marker is as each frame is drawn.

## 0.4.0

### Mod changes

- `xtkit_mod(<target>)` can take the place of the block that makes the mod's target. It globs `src`, sets the flags and
  `MOD_VERSION`, links the kit and has the hot loader and the page pictures behind `MOD_HOTLOAD`. It isn't required.
- A saved row's id can't go on from another saved row's id, like `world.enemies.style` next to `world.enemies`.
  settings.toml can't hold both. That crashed the game on the first save. Now one of them isn't saved, and the log names it.
- Set `.download` in `XT_MOD`, after `.version`, to the mod's Nexus page to turn on the update check. It isn't required.
  The mod's GitHub repo needs releases with tags like `v1.3.0`. Put the file on Nexus before the GitHub release goes up,
  since that's when players are told.
- An Unreal mod that draws markers can drop its own camera code for `xt/unreal/camera.h`. It isn't required, but its
  markers shake while the view turns until it does.
- A mod that picks a sort for a list with sections now gets one list with no headings. Leave the sort alone to keep them.

### Changes

- Every mod has hotkeys now, with nothing to wire up. With keyboard and mouse, point at a switch, slider, choice or
  button, press B and then the key, like F2, Shift + F2 or Ctrl + Shift + F2. A click on the faint keycap that shows
  after the row's name does the same. Backspace takes the hotkey off again, and Esc or eight seconds with no key cancels.
  The keys stay after the name, and searching for `hotkey` or `shift + f2` finds the row. The welcome tells new players
  and a note tells everyone else once.
- A hotkey works with the menu open or closed and a toast says what it did. A slider goes between its default and the
  value the player gave it, a choice goes to the next option, and a button that asks first wants a second press. The game
  doesn't get the key, apart from mouse buttons. Alt can't be part of one.
- The Unreal layer has the marker camera now, so a mod doesn't keep its own copy. `camera::Follow` takes the camera
  manager and `camera::Project` goes to `markers::SetProjector`. Each frame gets the camera it was made with, so markers
  no longer run ahead of the picture and shake while the view turns. A mod gets it once it uses them.
- `bounds::Of` in the Unreal layer gives the box around a mesh in the world. Physics moves the mesh of a body or a
  dropped gun and leaves the actor behind, so markers go by the mesh.
- Help and notes in the kit's own menu text have no full stop at the end, like the mods' rows.
- A mod can tell the player when a newer version is out. It asks GitHub once when the game starts, shows a note and puts a
  button on the About tab that opens the mod's page. It never downloads anything. Check for Updates turns it off.
- A class the game was still loading could crash a lookup in the Unreal layer. The crash was caught but the lock stayed
  held, so every feature that looked something up after it was off until restart. Lookups hold no lock while they read
  the game now, and try again later.
- The Unreal layer could look for the game's functions before the game had made its first objects, and then no hook went
  in until a restart. It waits for them now.
- Select mode in the item browser. The Select switch, or Ctrl or Shift and a click, picks several entries and the action
  runs for all of them. Select All takes what the filters show. On a controller it's Select Several under More. An action
  opts in with `Action::many`, so nothing changes for a mod until it does.
- An entry in the item browser keeps its place while the list is open, even when what it's sorted by changes. A teleport
  list sorted by distance used to move the place you went to away from under you. It sorts again when the player changes
  the sort or a filter, or comes back to the list.
- The item browser's grid on a controller shows an entry's group or detail under its name, the same as with a mouse. Two
  entries with the same name looked alike there.
- The page list on a controller is calmer. Each page is its icon and name, and the one you're on shows its tabs and how much
  is on.
- Each page's icon has its own colour on a controller, and Settings is grey. A page took its first card's
  colour before, so a mod could end up with four blue ones. A mod has nothing to set.
- `dev/update.py` moves every mod to the kit in one go and shows which pages look different.
- `dev/pack.py` also ships the licences in a mod's `assets/licenses`. `folder` can be left out of `dev/mod.toml` when the
  zip unpacks next to the game's exe.
- `dev/shoot.py` takes `"every": true` for all pages in both layouts.
- The pictures `dev/shoot.py` makes show Middle Mouse for looking around, like the menu does after the welcome.
- A sort runs through the whole item browser. It only sorted inside each section before. A list with sections has a By
  section order, which it starts in, and a third press on a column's name goes back to it.
- The names over an item browser are its only sort with keyboard and mouse. The grid has them too, and so does a list with
  no numbers. The sort box in the page head is gone.
- On a controller, LB and RB glide between the ends of the tabs and the ends of a browser's categories. They jumped, and
  the tabs with them. The panel under the list keeps its size while the menu grows for it.
- On a controller, LB and RB stop at the end of a page's tabs. The next page's name shows there and one more press goes to
  it. Pressing fast never leaves the page. It ran straight on into the next page before.
- Letters no longer go missing after the menu's size or layout changes. A page's name could show with gaps in it.
- All the icons are redrawn with more detail, and both layouts have a cleaner look.
- New icons called ring, amulet, helmet, mask, monolith, chest, door, prism, shard, relic, dna, scroll, ghost and wings.
- New icons called saucer, alien, raygun, cow, brain, jetpack, probe, psychic, abduct, hologram and turret.
- New icons called smg, shotgun, sniper, launcher, revolver, taser, grenade, flashbang, ninebang, gas, pepperspray,
  battering-ram, ballistic-shield, breaching-charge, door-wedge, lockpick, body-armor, tactical-helmet, knife and ammo.
  The pistol, rifle and magazine are redrawn to match. `ammo` was another name for the bullet icon and is three loose
  rounds now. `helmet` is still the knight's one.
- The Unreal layer also reads games on 4.22, from before names moved to a pool and properties stopped being objects.
- A list with one thing in it says "1 item". It said "1 items".
- A fact's name in an item's panel no longer drops its last letter to a new line.
- A row says which section it's from while the list is sorted another way.
- The menu takes about a third of the time it did to draw with keyboard and mouse, and about two thirds with a
  controller. An icon, the menu's background and a marker that stands still are worked out once and kept for as long as
  nothing about them changes. Nothing looks different.
- On DirectX 12 the game no longer waits for the GPU when new letters or item pictures come on screen. That was a
  stall of a few milliseconds when the menu opened, a page changed or a list's pictures came in.
- A list's pictures go to the GPU once each. While they came in, each new one went up again with the ones before it.
- `xtoffline --bench` prints what a frame costs in each layout, with no game and no window.

## 0.3.0

### Mod changes

- `xt::novus::Notify::Post` takes a kind, a title and a text. The `Info`, `Success`, `Warn` and `Error` next to it,
  `ToastField`, the toast history and the `LogRow` widget are gone. Nothing changes for a mod that uses `xt::toast`.
- Nothing has to change for the new developer tools. To use them:
  - Add `xtkit_shots(<target>)` after `xtkit_hotload` for pictures of the mod's pages.
  - Add `dev/mod.toml` and pack with the kit's `dev/pack.py` in place of a copy of it. The top of that script says what
    goes in the file.
  - An Unreal mod can call `xtkit_unreal(<target> ENGINE 5.2 LAYOUT game/layout.h)` and drop its own `src/core`. The
    header holds the engine offsets of its game in `xt::unreal::off`.

### Changes

- A click in the menu no longer reaches the game. Its release got through, and some games press their buttons on that
  alone. This holds for games that read raw input or DirectInput too, and for a click that ends after the menu closed.
- The menu draws right in HDR games, in HDR10 and scRGB, on D3D11 and D3D12. It looks like it does in SDR, and HDR
  Brightness in Settings says how bright its white is. The HDR setting turns it on or off by hand for a game the kit gets
  wrong. Both rows only show in a game they matter to.
- A mouse button held while the menu opens no longer sticks in a game that reads raw input.
- A letter still held after the menu closed no longer types into the game.
- A dev build with `xtkit_hotload` can be driven by a script. `dev/remote.py` lists, sets and presses rows over a pipe only
  this user on this PC can open, with the game in the background. `dev/checks.py` runs a mod's list of checks with it.
- `dev/shoot.py` draws a mod's own pages to transparent pictures, with no game and no window.
- The item browser has a new layout for keyboard and mouse. The sort, the grid and list buttons and the whole-list buttons
  sit beside the search. The row that only said how many were shown is gone, and the pane is as tall as the page.
- The pane shows all an entry has. More is gone. The entry's own rows sit over its actions, two to a line, and a line at
  the bottom says what each one does. A long entry scrolls while the actions stay in place.
- A list has its column names over the numbers. A press on one sorts by it and another turns the order around. The sort
  box is only there when the names can't do it, like in the grid.
- A browser with states and only one category shows the states as chips.
- A line in `Entry::about` like `Perks: Bold Level 2` shows as a name and its value. The controller layout shows the text
  under the entry too, and names a lone number.
- The browser's Count row is called Amount, so it isn't mixed up with how many there are. Its id is the same.
- An empty or locked browser says why once, in the same words in both layouts.
- The browser in the controller layout keeps three rows or more on short screens like a handheld's. The part under the
  list goes down to one line there.
- The sort in the controller layout has an arrow for the way round, and short words in a list's column aren't cut.
- The arrow keys reach the buttons beside a short list, and come back to the entry they left.
- `dev/pack.py` and `dev/build-mod.ps1` build a release for any mod. A zip with any dev part in it is refused.
- `xtkit_unreal` adds the code Unreal mods used to copy, for UE 4 with float vectors and UE 5 with doubles.
- A menu opened while the game is in the background leaves the cursor alone.
- `markers::Marker::glyph` draws a marker as a round pin with a glyph, and `spent` greys it out. The glass behind it runs
  down to a point that ends on the spot, at every size. Markers without a glyph look the same as before.
- The keyboard layout shows eight pages in the left bar before it scrolls, up from seven.
- The left bar is a little wider, so page names like Research, Progress and Commander show whole at every Menu Scale. A
  longer one still ends in dots and has its tooltip.
- The menu opens with the cursor in the middle of the window when the game had it hidden. It used to show up wherever the
  game left it.
- Markers have a style. They can be an icon and a name, only an icon or only a dot, with a size, an opacity, the distance
  on or off, and far ones as dots or not. `markers::AddRows` puts it all in a mod's menu, `markers::SetStyle` sets it
  from code, and `Marker::show` with `markers::ShowRow` gives one kind its own. A mod that uses none of them looks the
  same as before.
- Toasts have a new look. Each is a card like the menu's, with a status tile, the row's name and the result under it, in
  the sizes of the layout in use. They line up with the top of the menu, newest first. With no room beside it only the
  newest shows, over the title bar.
- A row has one toast at a time. Its next result takes that card, and the same result again counts up. Longer text stays
  up longer. The mouse on a toast holds it and a click sends it away. Animations off covers them too.
- `xt::toast::Success("Refill", "Topped up 12.")` and its siblings take a title. The ones with only a text still work.
- A `Flash` that failed with no text says Failed.

## 0.2.0

### Mod changes

- `Setup::early` runs inside `Start`, on the thread that loads the mod, and no longer on the start thread. Under
  `XT_MOD` that is the loader lock, so it mustn't load a library or wait on another thread.
- A browser action's `run` returns `browse::Outcome` in place of a string. One that returns a `std::string` still
  builds. One that returns a plain string literal has to wrap it, like `browse::Outcome("Added")`.

### Changes

- The kit's mark is T ? M, for "That <Game> Mod", in place of the hex nut.
- `xtkit_hotload` in CMake builds a dev loader that swaps a new build of the mod into the running game.
- Pads work in both layouts, and switching layout keeps the page and tab.
- The left stick stays with the game while the menu is open.
- Settings has a menu opacity, and a row that stops both sticks from opening the menu. Animations off covers the
  keyboard and mouse layout too.
- Results show as toasts beside the menu in both layouts, and a `Flash` can say the job failed.
- The controller menu is only as tall as it needs to be, and help that doesn't fit its row shows above the prompts.
- The keyboard and mouse layout shows a row's options, its full help and why it's locked.
- Long names fit in dropdowns and in both browsers.
- 70 or so more glyphs.
- `Slider::read` and `write` for a value the game owns, and `Slider::text` to name a value.
- `Button::read` shows what the button acts on, and `Button::Remember` keeps a line of its own.
- `Section::Show` puts live values in a card's header, and `Section::Mode` a choice.
- Browser entries can have a group, a state like Owned, a tone and the game's own texture. The texture shows under
  D3D11 only.
- `Browser::states` adds a second filter, `Browser::bulk` acts on every entry shown, `Browser::extras` adds buttons for
  the whole list, and an action can offer Max as its count.
- `xt::input::held` reads held keys and triggers.
- A free camera asks for raw mouse movement when the game isn't reading it, and puts things back after.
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
