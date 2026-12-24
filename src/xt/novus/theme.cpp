#include "xt/novus/theme.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <mutex>

#include <nlohmann/json.hpp>

#include "xt/novus/support.h"
#include "xt/novus/color.h"

namespace xt::novus {
namespace {

std::mutex g_mutex;

// Authored values are kept apart from resolved ones so rescaling never compounds rounding.
Theme g_authored;
Theme g_resolved;
float g_scale = 1.f;
// Kept separately because g_scale is clamped and dividing wouldn't recover this.
float g_autoScale = 1.f;

std::string g_loadedName = "default";
uint64_t g_loadedMTime = 0;
double g_lastPollSeconds = 0.0;

// Below the minimum micro text stops being legible. Above the maximum one window eats a 4K screen.
constexpr float kMinScale = 0.80f;
constexpr float kMaxScale = 2.60f;

// Parses "#RRGGBB" or "#RRGGBBAA" into the packed ABGR ImU32 that ImGui wants.
bool ParseHexColor(const std::string& s, ImU32& out) {
    if (s.size() < 7 || s[0] != '#') return false;
    auto hex = [&](size_t i) -> int {
        const char c = s[i];
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    int v[8]{};
    const size_t digits = (s.size() >= 9) ? 8 : 6;
    for (size_t i = 0; i < digits; ++i) {
        v[i] = hex(i + 1);
        if (v[i] < 0) return false;
    }
    const int r = v[0] * 16 + v[1];
    const int g = v[2] * 16 + v[3];
    const int b = v[4] * 16 + v[5];
    const int a = digits == 8 ? (v[6] * 16 + v[7]) : 255;
    out = IM_COL32(r, g, b, a);
    return true;
}

// The tile hues in Tile enum order. One table so the JSON reader and the built-in palette
// walk the same list.
struct TileSpec {
    const char* key;
    const char* from;
    const char* to;
    const char* glow;
    const char* soft;
    const char* text;
};

// Glow and soft carry their alpha in the hex because they are washes. Keeping the alpha here
// rather than at call sites keeps every tile's glow even.
constexpr TileSpec kTiles[static_cast<size_t>(Tile::_Count)]{
    {"blue",    "#5DB1FF", "#2F7FFF", "#3B9EFF8C", "#3B9EFF1F", "#9AD0FF"},
    {"emerald", "#5CE0B0", "#22B582", "#46D39A80", "#46D39A1F", "#7FE9C0"},
    {"amber",   "#FFD27A", "#E2A23A", "#EDB45473", "#EDB4541F", "#F4CF8E"},
    {"rose",    "#FF7A8C", "#E23A55", "#ED566C80", "#ED566C1F", "#FFA8B4"},
    {"cyan",    "#68E6F0", "#22A9C4", "#34C5E080", "#34C5E01F", "#8FE6F4"},
    {"purple",  "#B79CFF", "#7A5CFF", "#8A6CFF80", "#8A6CFF1F", "#C7B6FF"},
    {"teal",    "#5CE0C8", "#22B5A0", "#34C9B080", "#34C9B01F", "#8FE8D8"},
    {"nitro",   "#FF6FDB", "#E02BB4", "#FF4CD280", "#FF4CD21F", "#FF8EE0"},
    {"slate",   "#8A9BB8", "#56678A", "#7F93B380", "#7F93B31F", "#C2D2EA"},
    {"orange",  "#FF9A62", "#E5602A", "#F47B4080", "#F47B401F", "#FFBE9C"},
};

// The built-in palette.
Theme BuiltIn() {
    Theme t;
    t.name = "Novus";

    // The shell radial runs from surface at the lit centre to surfaceAlt at 55% and veil at the
    // rim. DrawShellSurface lays them out on the ellipse.
    ParseHexColor("#060C16", t.color.veil);
    ParseHexColor("#14223D", t.color.surface);
    ParseHexColor("#0A1322", t.color.surfaceAlt);

    // Only slightly darker than the surface. Any darker and wells read as holes.
    ParseHexColor("#070D18", t.color.well);

    ParseHexColor("#141F33", t.color.card);
    ParseHexColor("#101A2B", t.color.cardAlt);

    // White at 10% and 6%, so a hairline reads the same on a card, a well or the panel.
    ParseHexColor("#FFFFFF1A", t.color.stroke);
    ParseHexColor("#FFFFFF0F", t.color.strokeSoft);

    ParseHexColor("#F0F5FC", t.color.ink);
    ParseHexColor("#C2D2EA", t.color.inkMute);
    ParseHexColor("#7F93B3", t.color.inkFaint);

    ParseHexColor("#5DB1FF", t.color.accent);
    ParseHexColor("#2F7FFF", t.color.accentDeep);
    ParseHexColor("#5BB1FF29", t.color.accentWash);
    ParseHexColor("#FFFFFF", t.color.onAccent);

    ParseHexColor("#79D0FF", t.color.info);
    ParseHexColor("#3B82FF", t.color.infoDeep);

    ParseHexColor("#46D39A", t.color.ok);
    ParseHexColor("#EDB454", t.color.warn);
    ParseHexColor("#ED566C", t.color.danger);

    ParseHexColor("#03070E", t.color.shade);
    ParseHexColor("#78A0E60F", t.color.grid);

    for (size_t i = 0; i < static_cast<size_t>(Tile::_Count); ++i) {
        ParseHexColor(kTiles[i].from, t.tile.at[i].from);
        ParseHexColor(kTiles[i].to, t.tile.at[i].to);
        ParseHexColor(kTiles[i].glow, t.tile.at[i].glow);
        ParseHexColor(kTiles[i].soft, t.tile.at[i].soft);
        ParseHexColor(kTiles[i].text, t.tile.at[i].text);
    }

    return t;
}

void ReadColor(const nlohmann::json& j, const char* key, ImU32& dst) {
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return;
    ImU32 parsed = 0;
    if (ParseHexColor(it->get<std::string>(), parsed)) {
        dst = parsed;
    } else {
        Log::Warn(Cat::Ui, "theme colour '{}' is not a #RRGGBB value; keeping the default", key);
    }
}

void ReadFloat(const nlohmann::json& j, const char* key, float& dst) {
    auto it = j.find(key);
    if (it != j.end() && it->is_number()) dst = it->get<float>();
}

Theme Parse(const nlohmann::json& j) {
    Theme t = BuiltIn();

    if (auto it = j.find("name"); it != j.end() && it->is_string()) t.name = it->get<std::string>();

    if (auto c = j.find("color"); c != j.end() && c->is_object()) {
        ReadColor(*c, "veil", t.color.veil);
        ReadColor(*c, "surface", t.color.surface);
        ReadColor(*c, "surfaceAlt", t.color.surfaceAlt);
        ReadColor(*c, "well", t.color.well);
        ReadColor(*c, "card", t.color.card);
        ReadColor(*c, "cardAlt", t.color.cardAlt);
        ReadColor(*c, "stroke", t.color.stroke);
        ReadColor(*c, "strokeSoft", t.color.strokeSoft);
        ReadColor(*c, "ink", t.color.ink);
        ReadColor(*c, "inkMute", t.color.inkMute);
        ReadColor(*c, "inkFaint", t.color.inkFaint);
        ReadColor(*c, "accent", t.color.accent);
        ReadColor(*c, "accentDeep", t.color.accentDeep);
        ReadColor(*c, "accentWash", t.color.accentWash);
        ReadColor(*c, "onAccent", t.color.onAccent);
        ReadColor(*c, "info", t.color.info);
        ReadColor(*c, "infoDeep", t.color.infoDeep);
        ReadColor(*c, "ok", t.color.ok);
        ReadColor(*c, "warn", t.color.warn);
        ReadColor(*c, "danger", t.color.danger);
        ReadColor(*c, "shade", t.color.shade);
        ReadColor(*c, "grid", t.color.grid);
    }
    if (auto tl = j.find("tile"); tl != j.end() && tl->is_object()) {
        for (size_t i = 0; i < static_cast<size_t>(Tile::_Count); ++i) {
            auto h = tl->find(kTiles[i].key);
            if (h == tl->end() || !h->is_object()) continue;
            ReadColor(*h, "from", t.tile.at[i].from);
            ReadColor(*h, "to", t.tile.at[i].to);
            ReadColor(*h, "glow", t.tile.at[i].glow);
            ReadColor(*h, "soft", t.tile.at[i].soft);
            ReadColor(*h, "text", t.tile.at[i].text);
        }
    }
    if (auto r = j.find("radius"); r != j.end() && r->is_object()) {
        ReadFloat(*r, "sm", t.radius.sm);
        ReadFloat(*r, "md", t.radius.md);
        ReadFloat(*r, "lg", t.radius.lg);
        ReadFloat(*r, "xl", t.radius.xl);
        ReadFloat(*r, "pill", t.radius.pill);
    }
    if (auto s = j.find("space"); s != j.end() && s->is_object()) {
        ReadFloat(*s, "xs", t.space.xs);
        ReadFloat(*s, "sm", t.space.sm);
        ReadFloat(*s, "md", t.space.md);
        ReadFloat(*s, "lg", t.space.lg);
        ReadFloat(*s, "xl", t.space.xl);
        ReadFloat(*s, "xxl", t.space.xxl);
        ReadFloat(*s, "xxxl", t.space.xxxl);
    }
    if (auto ty = j.find("type"); ty != j.end() && ty->is_object()) {
        ReadFloat(*ty, "display", t.type.display);
        ReadFloat(*ty, "title", t.type.title);
        ReadFloat(*ty, "greet", t.type.greet);
        ReadFloat(*ty, "h1", t.type.h1);
        ReadFloat(*ty, "cardTitle", t.type.cardTitle);
        ReadFloat(*ty, "h2", t.type.h2);
        ReadFloat(*ty, "body", t.type.body);
        ReadFloat(*ty, "small", t.type.small);
        ReadFloat(*ty, "micro", t.type.micro);
        ReadFloat(*ty, "mono", t.type.mono);
    }
    if (auto e = j.find("elev"); e != j.end() && e->is_object()) {
        ReadFloat(*e, "card", t.elev.card);
        ReadFloat(*e, "panel", t.elev.panel);
        ReadFloat(*e, "modal", t.elev.modal);
    }
    if (auto m = j.find("motion"); m != j.end() && m->is_object()) {
        ReadFloat(*m, "fast", t.motion.fast);
        ReadFloat(*m, "base", t.motion.base);
        ReadFloat(*m, "slow", t.motion.slow);
        ReadFloat(*m, "expand", t.motion.expand);
    }
    // "opacity" is ignored on purpose so a theme file can't make the shell see-through.
    if (auto f = j.find("fx"); f != j.end() && f->is_object()) {
        ReadFloat(*f, "grid", t.fx.grid);
    }

    // Time constants over 0.3 make the UI feel like it is fighting the user.
    t.motion.fast = std::clamp(t.motion.fast, 0.f, 0.3f);
    t.motion.base = std::clamp(t.motion.base, 0.f, 0.3f);
    t.motion.slow = std::clamp(t.motion.slow, 0.f, 0.3f);

    // Wider range since `expand` is a duration, not a time constant. The floor stops a theme from
    // making disclosures snap open.
    t.motion.expand = std::clamp(t.motion.expand, 0.05f, 1.2f);

    t.fx.grid = std::clamp(t.fx.grid, 0.f, 1.f);
    return t;
}

// Round to whole pixels. A hairline at a fractional coordinate smears across two rows.
[[nodiscard]] float Snap(float v) noexcept {
    return v < 1.f ? v : std::round(v);
}

// The user's accent, or 0. Read under g_mutex with everything else it affects.
ImU32 g_accentOverride = 0;

// Relative luminance. ApplyAccent picks the ink on accent fills by this, since white text on a
// pale accent is unreadable.
[[nodiscard]] float Luma(ImU32 c) noexcept {
    return (0.2126f * static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF) +
            0.7152f * static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF) +
            0.0722f * static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF)) /
           255.f;
}

// Re-hues a ground colour toward the accent without making it lighter. The accent is scaled down
// to the ground's luminance first, since a plain mix lifts the whole shell.
[[nodiscard]] ImU32 Tint(ImU32 ground, ImU32 accent, float amount) noexcept {
    const float al = Luma(accent);
    if (al < 0.004f) return ground;
    const float k = Luma(ground) / al;
    auto ch = [&](int shift) {
        const float v = static_cast<float>((accent >> shift) & 0xFF) * k;
        return static_cast<ImU32>(std::clamp(v, 0.f, 255.f)) << shift;
    };
    const ImU32 matched = ch(IM_COL32_R_SHIFT) | ch(IM_COL32_G_SHIFT) | ch(IM_COL32_B_SHIFT) |
                          (ground & IM_COL32_A_MASK);
    return Col::Mix(ground, matched, amount);
}

// How far the shell ground follows the accent. At 1.0 the panel turns into a solid block of the
// user's hue.
constexpr float kGroundTint = 0.55f;

void ApplyAccent(Theme& t, ImU32 accent) {
    if (accent == 0) return;

    t.color.accent = Col::Opaque(accent);
    t.color.accentDeep = Col::Opaque(Col::Darken(t.color.accent, 0.32f));
    t.color.accentWash = Col::Alpha(t.color.accent, 0.16f);

    t.color.onAccent =
        Luma(t.color.accent) > 0.6f ? IM_COL32(10, 14, 24, 255) : IM_COL32(255, 255, 255, 255);

    // The shell radial stops and the grid over them, so the grid matches its ground.
    t.color.surface = Tint(t.color.surface, t.color.accent, kGroundTint);
    t.color.surfaceAlt = Tint(t.color.surfaceAlt, t.color.accent, kGroundTint);
    t.color.veil = Tint(t.color.veil, t.color.accent, kGroundTint);
    t.color.grid = Tint(t.color.grid, t.color.accent, kGroundTint);
}

Theme ResolveFrom(const Theme& src, float scale) {
    Theme t = src;
    ApplyAccent(t, g_accentOverride);

    t.radius.sm = Snap(src.radius.sm * scale);
    t.radius.md = Snap(src.radius.md * scale);
    t.radius.lg = Snap(src.radius.lg * scale);
    t.radius.xl = Snap(src.radius.xl * scale);
    // pill is a sentinel meaning "fully round", not a distance.
    t.radius.pill = src.radius.pill;

    t.space.xs = Snap(src.space.xs * scale);
    t.space.sm = Snap(src.space.sm * scale);
    t.space.md = Snap(src.space.md * scale);
    t.space.lg = Snap(src.space.lg * scale);
    t.space.xl = Snap(src.space.xl * scale);
    t.space.xxl = Snap(src.space.xxl * scale);
    t.space.xxxl = Snap(src.space.xxxl * scale);

    // Type isn't snapped. ImGui rasterises glyphs at the exact size asked, so fractions stay sharp.
    t.type.display = src.type.display * scale;
    t.type.title = src.type.title * scale;
    t.type.greet = src.type.greet * scale;
    t.type.h1 = src.type.h1 * scale;
    t.type.cardTitle = src.type.cardTitle * scale;
    t.type.h2 = src.type.h2 * scale;
    t.type.body = src.type.body * scale;
    t.type.small = src.type.small * scale;
    t.type.micro = src.type.micro * scale;
    t.type.mono = src.type.mono * scale;

    return t;
}

}  // namespace

void ThemeStore::Load(std::string_view name) {
    const auto path = core::Paths::ThemeFile(name);

    Theme parsed = BuiltIn();
    auto text = platform::ReadTextFile(path);
    if (!text) {
        Log::Warn(Cat::Ui, "theme '{}' not found; using the built-in palette", name);
    } else {
        try {
            parsed = Parse(nlohmann::json::parse(*text));
        } catch (const std::exception& e) {
            Log::Error(Cat::Ui, "theme '{}' is not valid JSON ({}); using the built-in palette",
                       name, e.what());
            parsed = BuiltIn();
        }
    }

    std::lock_guard lk(g_mutex);
    g_authored = std::move(parsed);
    // Resolve right away so this frame doesn't draw with the old theme's geometry.
    g_resolved = ResolveFrom(g_authored, g_scale);
    g_loadedName = name;
    g_loadedMTime = platform::FileMTimeMs(path);
    Log::Info(Cat::Ui, "theme '{}' loaded", g_authored.name);
}

void ThemeStore::Resolve(float viewportHeight, float dpiScale, float userScale) {
    // The automatic part is the monitor's DPI, not the game's render
    // resolution, so a token is the same physical size as anywhere else.
    const float automatic = dpiScale > 0.25f ? dpiScale : 1.f;

    // The shell has to fit the game window, so the cap goes on after the
    // user's multiplier. 420 is the smallest usable shell height with headroom.
    const float fit = viewportHeight > 200.f ? viewportHeight / 420.f : kMaxScale;

    const float next = std::clamp(automatic * std::clamp(userScale, 0.5f, 2.f), kMinScale,
                                  std::max(kMinScale, std::min(kMaxScale, fit)));
    // Set before the early-out, which only guards rebuilding the tokens.
    g_autoScale = std::min(automatic, fit);

    std::lock_guard lk(g_mutex);
    // Load() resolves on its own, so only a scale change needs handling here.
    if (std::fabs(next - g_scale) < 0.0005f) return;
    g_scale = next;
    g_resolved = ResolveFrom(g_authored, g_scale);
}

void ThemeStore::PollHotReload() {
    // Every 500ms rather than every frame, since an mtime check is a syscall.
    const double now = ImGui::GetTime();
    {
        std::lock_guard lk(g_mutex);
        if (now - g_lastPollSeconds < 0.5) return;
        g_lastPollSeconds = now;
    }

    std::string name;
    uint64_t known = 0;
    {
        std::lock_guard lk(g_mutex);
        name = g_loadedName;
        known = g_loadedMTime;
    }

    const uint64_t mtime = platform::FileMTimeMs(core::Paths::ThemeFile(name));
    if (mtime != 0 && mtime != known) Load(name);
}

const Theme& ThemeStore::Current() noexcept {
    // Unlocked on purpose. It is read thousands of times a frame on the render thread. A torn
    // read during a hot reload only shows one frame of mixed values.
    return g_resolved;
}

const Theme& ThemeStore::Authored() noexcept { return g_authored; }

float ThemeStore::Scale() noexcept { return g_scale; }
float ThemeStore::AutoScale() noexcept { return g_autoScale; }

void ThemeStore::SetAccentOverride(ImU32 rgb) {
    std::lock_guard lk(g_mutex);
    const ImU32 next = rgb == 0 ? 0 : Col::Opaque(rgb);
    if (next == g_accentOverride) return;
    g_accentOverride = next;
    // Resolve() skips work when the scale hasn't moved, so re-resolve here or the colour won't show.
    g_resolved = ResolveFrom(g_authored, g_scale);
}

ImU32 ThemeStore::AccentOverride() noexcept { return g_accentOverride; }

std::vector<std::string> ThemeStore::Available() {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(core::Paths::ThemesDir(), ec)) {
        if (ec) break;
        if (!e.is_regular_file(ec) || e.path().extension() != ".json") continue;
        out.push_back(e.path().stem().string());
    }
    std::sort(out.begin(), out.end());
    if (out.empty()) out.push_back("default");
    return out;
}

}  // namespace xt::novus
