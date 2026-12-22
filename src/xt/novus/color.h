#pragma once

// Colour arithmetic. Mix is called by nearly every widget every frame, so it is a header-only
// integer lerp rather than a round trip through ImVec4.

#include <algorithm>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

#include <imgui.h>

namespace xt::novus::Col {

[[nodiscard]] inline ImU32 Mix(ImU32 a, ImU32 b, float t) noexcept {
    t = std::clamp(t, 0.f, 1.f);
    const int ti = static_cast<int>(t * 255.f + 0.5f);
    auto ch = [&](int shift) {
        const int av = (a >> shift) & 0xFF;
        const int bv = (b >> shift) & 0xFF;
        return static_cast<ImU32>(av + (bv - av) * ti / 255) << shift;
    };
    return ch(IM_COL32_R_SHIFT) | ch(IM_COL32_G_SHIFT) | ch(IM_COL32_B_SHIFT) | ch(IM_COL32_A_SHIFT);
}

// Scales alpha and keeps RGB. Mixing toward transparent black would darken a fade.
[[nodiscard]] inline ImU32 Alpha(ImU32 c, float a) noexcept {
    a = std::clamp(a, 0.f, 1.f);
    const ImU32 rgb = c & ~IM_COL32_A_MASK;
    const int base = (c >> IM_COL32_A_SHIFT) & 0xFF;
    return rgb | (static_cast<ImU32>(base * a) << IM_COL32_A_SHIFT);
}

// Forces full alpha and keeps RGB, for surfaces that must hide what is behind them even if a
// theme gives an eight-digit hex.
[[nodiscard]] inline ImU32 Opaque(ImU32 c) noexcept {
    return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(255) << IM_COL32_A_SHIFT);
}

[[nodiscard]] inline ImU32 White(float a = 1.f) noexcept {
    return IM_COL32(255, 255, 255, static_cast<int>(std::clamp(a, 0.f, 1.f) * 255.f));
}

[[nodiscard]] inline ImU32 Black(float a = 1.f) noexcept {
    return IM_COL32(0, 0, 0, static_cast<int>(std::clamp(a, 0.f, 1.f) * 255.f));
}

// Nudges toward white or black, for hover and pressed variants of a token colour.
[[nodiscard]] inline ImU32 Lighten(ImU32 c, float t) noexcept {
    return Mix(c, (c & IM_COL32_A_MASK) | 0x00FFFFFF, t);
}

[[nodiscard]] inline ImU32 Darken(ImU32 c, float t) noexcept {
    return Mix(c, c & IM_COL32_A_MASK, t);
}


// Parses a hex colour with a leading '#', "0x" or neither, in six digits or the three-digit
// shorthand. Anything else returns nothing, so a half-typed value just doesn't commit.
// The hex field and the picker share this so they always agree.
[[nodiscard]] inline std::optional<ImU32> ParseHex(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    if (!s.empty() && s.front() == '#') s.remove_prefix(1);
    else if (s.size() > 2 && (s[0] == '0') && (s[1] == 'x' || s[1] == 'X')) s.remove_prefix(2);
    if (s.size() != 3 && s.size() != 6) return std::nullopt;

    int nibble[6]{};
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c >= '0' && c <= '9') nibble[i] = c - '0';
        else if (c >= 'a' && c <= 'f') nibble[i] = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') nibble[i] = c - 'A' + 10;
        else return std::nullopt;
    }

    // The shorthand doubles each digit, so #5bf is #55bbff.
    const int r = s.size() == 3 ? nibble[0] * 17 : nibble[0] * 16 + nibble[1];
    const int g = s.size() == 3 ? nibble[1] * 17 : nibble[2] * 16 + nibble[3];
    const int b = s.size() == 3 ? nibble[2] * 17 : nibble[4] * 16 + nibble[5];
    return IM_COL32(r, g, b, 255);
}

// "#RRGGBB", as the colour band, the hex field and the picker all show it.
[[nodiscard]] inline std::string FormatHex(ImU32 rgb) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", (rgb >> IM_COL32_R_SHIFT) & 0xFF,
                  (rgb >> IM_COL32_G_SHIFT) & 0xFF, (rgb >> IM_COL32_B_SHIFT) & 0xFF);
    return buf;
}
}  // namespace xt::novus::Col
