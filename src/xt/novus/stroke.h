#pragma once

#include <imgui.h>

// Lines and shapes for the kit's glyphs, made from the draw list's own path. ImGui spikes sharp corners and leaves line
// ends square, and dots over the ends show as darker spots in a see-through colour. These come out as one mesh.
namespace xt::novus::stroke {

enum class Cap {
    Round,
    // Runs into the middle of another line of the same width, so it stops at that line's edge.
    Join,
    // Flat right where the path ends.
    Cut,
    // Runs into a corner between two others, like the shaft of an arrow into its head.
    Point,
};

struct End {
    Cap cap = Cap::Round;
    // Which way the line it joins goes, when they don't meet square. For a corner, the way one side leaves it.
    ImVec2 along{};
    // The corner's other side, when the two aren't even.
    ImVec2 other{};
    // The other side is where this line's own mirror image starts.
    bool mirrored = false;

    constexpr End() = default;
    constexpr End(Cap c, ImVec2 a = {}, ImVec2 b = {}, bool m = false) : cap(c), along(a), other(b), mirrored(m) {}
};

// Both clear the path, like ImGui's own.
void Line(ImDrawList* dl, ImU32 col, float width, bool closed = false, End start = {}, End end = {});
// Any outline that doesn't cross itself, in either direction.
void Fill(ImDrawList* dl, ImU32 col);

// How many pieces an arc needs to look round.
int Steps(float radius, float angle);

}  // namespace xt::novus::stroke
