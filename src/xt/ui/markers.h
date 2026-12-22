#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "xt/ui/icons.h"

struct ImDrawList;
struct ImVec2;

// Markers drawn over the game, menu open or not, and under the menu. The mod gives the points and says where each
// lands on screen. The kit draws them.
namespace xt::markers
{
    // A world position, a colour (ImGui's packed ABGR), a label, how far away it is in metres, which fades and shrinks
    // it, and when it's 0 to 1, a bar over it, like health. With one of the mod's pictures, that's drawn on the spot in
    // place of the chevron, once the game's art is read.
    struct Marker
    {
        float position[3] = {};
        uint32_t colour = 0;
        std::string label;
        float distance = 0;
        float bar = -1.0f;
        ui::icons::Icon icon{};
        // One of the kit's glyph names. With one, the marker is a round pin with the glyph in it, and the kit writes the
        // distance under the label. A far one is only a dot until it's near or in the middle of the screen, and a label
        // that would cover a more important one isn't drawn.
        std::string glyph;
        // Drawn grey, like for something that's already been taken. Only with a glyph.
        bool spent = false;
    };

    // Where a world position lands on screen, x and y from 0 to 1, or false when it can't be seen or nothing should
    // show, like on a loading screen. Called on the render thread as it draws.
    using Projector = std::function<bool(const float* position, float& x, float& y)>;

    // Before the first frame.
    void SetProjector(Projector project);

    // Any thread. Replaces every marker of one kind, like "enemies". An empty list clears that kind.
    void Set(const std::string& kind, std::vector<Marker> markers);

    // Any thread. Clears every kind.
    void Clear();

    // Render thread, from the kit's frame. Draws every marker where the projector puts it now.
    void Draw(ImDrawList* list, const ImVec2& display);
}
