#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "xt/ui/icons.h"

struct ImDrawList;
struct ImVec2;

namespace xt
{
    class Choice;
}

namespace xt::catalog
{
    struct Tab;
    struct Section;
}

// Markers drawn over the game, menu open or not, and under the menu. The mod gives the points and says where each
// lands on screen. The kit draws them.
namespace xt::markers
{
    // How much of a marker is drawn. Icon leaves the name and distance out, and Dot leaves the icon and bar out too.
    enum class Show
    {
        Full,
        Icon,
        Dot,
    };

    // How every marker looks. Size and opacity are 1 for normal.
    struct Style
    {
        Show show = Show::Full;
        float size = 1.0f;
        float opacity = 1.0f;
        // The distance the kit writes under a pin's name.
        bool distance = true;
        // Pins far away close to a dot. Without it they stay open.
        bool shrink = true;
    };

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
        // Whatever the marker is on, when that moves, by any number the mod's Placer knows it by. 0 stays at `position`.
        uint64_t mover = 0;
        // Drawn grey, like for something that's already been taken. Only with a glyph.
        bool spent = false;
        // Used in place of the style's, like for one kind that's only icons.
        std::optional<Show> show{};
    };

    // Where a world position lands on screen, x and y from 0 to 1, or false when it can't be seen or nothing should
    // show, like on a loading screen. Called on the render thread as it draws.
    using Projector = std::function<bool(const float* position, float& x, float& y)>;

    // Before the first frame.
    void SetProjector(Projector project);

    // Puts `position` where a mover was in the frame being drawn, or leaves it alone. Called on the render thread, before
    // the Projector.
    using Placer = std::function<void(uint64_t mover, float* position)>;

    // Before the first frame.
    void SetPlacer(Placer place);

    // Any thread. Replaces every marker of one kind, like "enemies". An empty list clears that kind.
    void Set(const std::string& kind, std::vector<Marker> markers);

    // Any thread. The rows from AddRows win over it, once a mod has them.
    void SetStyle(const Style& style);

    // Before the first frame. Adds a card with rows for all of Style, and the kit draws by them. The rows' ids start with
    // `id`, like "world.look". Turning everything off leaves them alone.
    catalog::Section& AddRows(catalog::Tab& tab, const std::string& id);

    // Before the first frame. A row for one kind's own style, for the options of the row that shows the kind. Give what
    // Picked says to each marker's `show`.
    Choice* ShowRow(const std::string& id);
    std::optional<Show> Picked(const Choice& row);

    // Any thread. Clears every kind.
    void Clear();

    // Render thread, from the kit's frame. Draws every marker where the projector puts it now.
    void Draw(ImDrawList* list, const ImVec2& display);
}
