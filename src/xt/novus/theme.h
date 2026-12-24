#pragma once

// Design tokens. Every colour, radius and gap the widgets draw with comes from here.
// Values are authored at a 1080p reference and resolved each frame against the scale, so T()
// is already display-correct. The theme file is hot-reloaded.

#include <cstddef>
#include <string>
#include <vector>

#include <imgui.h>

namespace xt::novus {

struct ThemeColors {
    // The darkest stop of the shell gradient and the tooltip ground. Never drawn over the game.
    ImU32 veil = 0;

    // Panel body. The shell radial falls from surface at the top to surfaceAlt at about 55% and
    // veil at the bottom.
    ImU32 surface = 0;
    ImU32 surfaceAlt = 0;

    // The recessed plane, darker than the surface. Only for read-only slots that hold something,
    // like a path or a segmented track. Controls use a faint white wash, see DrawField.
    ImU32 well = 0;

    // Cards are barely lighter than the ground and read by their hairline and top highlight.
    ImU32 card = 0;
    ImU32 cardAlt = 0;

    // Low-alpha white hairlines so they sit on any surface. stroke is 10% for visible divisions,
    // strokeSoft is 6% for resting card edges.
    ImU32 stroke = 0;
    ImU32 strokeSoft = 0;

    // Three text tiers. inkFaint is for units, hints and counts.
    ImU32 ink = 0;
    ImU32 inkMute = 0;
    ImU32 inkFaint = 0;

    // accent to accentDeep is the gradient on primary actions, toggles and selection. accentWash
    // is the resting fill under them. onAccent is the ink on accent fills, so contrast survives an
    // accent swap.
    ImU32 accent = 0;
    ImU32 accentDeep = 0;
    ImU32 accentWash = 0;
    ImU32 onAccent = 0;

    // The informational secondary, for links and chrome that tells rather than offers.
    ImU32 info = 0;
    ImU32 infoDeep = 0;

    // Semantic status.
    ImU32 ok = 0;
    ImU32 warn = 0;
    ImU32 danger = 0;

    // Near-black shadow tint. Shadows on a dark ground are wide rather than dense.
    ImU32 shade = 0;

    // The faint grid ruled across the shell.
    ImU32 grid = 0;
};

// One icon tile hue. A gradient pair, the glow under it, a 12% wash for chips and soft fills,
// and a lightened text tint that reads on the dark ground.
struct ThemeTile {
    ImU32 from = 0;
    ImU32 to = 0;
    ImU32 glow = 0;
    ImU32 soft = 0;
    ImU32 text = 0;
};

// The tile hues. Nitro is a loud pink, so keep it for things that should stand out. Slate is a grey for Settings.
enum class Tile {
    Blue = 0,
    Emerald,
    Amber,
    Rose,
    Cyan,
    Purple,
    Teal,
    Nitro,
    Slate,
    Orange,
    _Count
};

struct ThemeTiles {
    ThemeTile at[static_cast<size_t>(Tile::_Count)];
};

struct ThemeRadius {
    // sm for chips and small buttons, md for rows and fields, lg for cards, xl for the window.
    float sm = 8.f, md = 12.f, lg = 16.f, xl = 12.f, pill = 999.f;
};

struct ThemeSpace {
    float xs = 4.f, sm = 8.f, md = 12.f, lg = 16.f, xl = 24.f, xxl = 32.f, xxxl = 40.f;
};

// The type scale, in reference pixels.
struct ThemeType {
    float display = 30.f;   // wordmarks and empty states
    float title = 18.f;     // the window title
    float greet = 20.f;     // large greeting text
    float h1 = 19.f;        // page titles
    float cardTitle = 16.f; // centred card headers
    float h2 = 15.f;        // row labels and card titles
    float body = 14.f;      // body text
    float small = 13.f;     // help and values
    float micro = 12.f;     // chips and captions, the smallest text there is
    float mono = 12.f;      // fixed-width numbers
};

struct ThemeElev {
    // Heavy, because a soft shadow vanishes on a dark ground.
    float card = 0.38f, panel = 0.72f, modal = 0.95f;
};

// fast, base and slow are exponential time constants, not durations. `expand` is a duration in
// seconds for Anim::Ramp. It is the ceiling for a large disclosure, and small ones get down to half.
struct ThemeMotion {
    float fast = 0.09f, base = 0.16f, slow = 0.28f;
    float expand = 0.34f;
};

// Effects that are not a colour or a distance. There is no scrim or body opacity on purpose.
// The shell sits over the game separated by its shadow and edge, and see-through glass over
// moving game art looks unfinished.
struct ThemeFx {
    float grid = 0.35f;       // visibility of the app-shell grid, 0 turns it off
};

struct Theme {
    std::string name = "Novus";
    ThemeColors color;
    ThemeTiles tile;
    ThemeRadius radius;
    ThemeSpace space;
    ThemeType type;
    ThemeElev elev;
    ThemeMotion motion;
    ThemeFx fx;
};

class ThemeStore {
public:
    // Loads a theme by name from the themes folder. Falls back to the built-in palette so a
    // missing or broken file never leaves the UI unstyled.
    static void Load(std::string_view name);

    // Reloads the theme file if its mtime changed. Call once per frame. It only checks every 500ms.
    static void PollHotReload();

    // Recomputes the scale and the resolved tokens. The shell calls it once per frame before any
    // widget reads a token. `dpiScale` drives the automatic part, `viewportHeight` only caps it so
    // the shell fits a small game window, and `userScale` is the menu size setting on top.
    static void Resolve(float viewportHeight, float dpiScale, float userScale);

    // The resolved, scaled theme. This is what T() returns.
    [[nodiscard]] static const Theme& Current() noexcept;

    // The theme as authored on disk, unscaled.
    [[nodiscard]] static const Theme& Authored() noexcept;

    [[nodiscard]] static float Scale() noexcept;

    // The DPI part of the scale without the user's menu size, clamped to fit the window.
    // For things drawn over the game rather than inside the shell.
    [[nodiscard]] static float AutoScale() noexcept;

    // Every .json in the themes directory, for the picker.
    [[nodiscard]] static std::vector<std::string> Available();

    // A user accent laid over whatever theme is loaded, without touching the file. The deep stop,
    // the wash and the ink on accent fills are derived from it. 0 clears it.
    // It is applied at Load and Resolve, so it survives a hot reload.
    static void SetAccentOverride(ImU32 rgb);
    [[nodiscard]] static ImU32 AccentOverride() noexcept;

};

// The resolved theme. Read every token through this.
[[nodiscard]] inline const Theme& T() noexcept { return ThemeStore::Current(); }

// The tile hue by enum. Bounds-checked since a Tile can come from a cast or a config file.
[[nodiscard]] inline const ThemeTile& Tone(Tile which) noexcept {
    const auto i = static_cast<size_t>(which);
    return T().tile.at[i < static_cast<size_t>(Tile::_Count) ? i : 0];
}

// The raw scale factor. Prefer Px() unless another system needs the number itself.
[[nodiscard]] inline float Scale() noexcept { return ThemeStore::Scale(); }

// Scales a one-off distance authored at the 1080p reference. Every bare pixel number in a draw
// call goes through this, or it is only right on one monitor.
[[nodiscard]] inline float Px(float reference) noexcept {
    return reference * ThemeStore::Scale();
}

}  // namespace xt::novus
