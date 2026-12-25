#pragma once

#include <type_traits>
#include <vector>

#include <imgui.h>

// Game textures. A mod reads its game's art however that game keeps it and adds each picture once at start. The menu
// shows one in place of a kit glyph wherever it's given. Until the atlas is ready, or for an icon nobody added, Has() is
// false and the glyph shows.
namespace xt::ui::icons
{
    // A mod numbers its own icons from here. Zero means no icon.
    inline constexpr int FirstFree = 1;

    // One of the mod's icons. Any enum turns into one, so a mod keeps its own list of names.
    struct Icon
    {
        int id = 0;

        constexpr Icon() = default;

        template <class E>
            requires std::is_enum_v<E>
        constexpr Icon(E value) : id(static_cast<int>(value))
        {
        }

        explicit constexpr operator bool() const
        {
            return id > 0;
        }

        friend constexpr bool operator==(Icon, Icon) = default;
        friend constexpr auto operator<=>(Icon, Icon) = default;
    };

    struct Image
    {
        int width = 0;
        int height = 0;
        std::vector<unsigned char> alpha;
        // Red, green and blue for each pixel. Empty for a picture that's only a shape.
        std::vector<unsigned char> colour;
    };

    // The part from `left`, `top` of `width` by `height`, shrunk to `toHeight` by averaging every pixel under each new
    // one, so thin lines fade rather than break up.
    Image Shrink(const Image& source, int left, int top, int width, int height, int toHeight);

    // From the mod's loader, before Finish. False when the picture is blank. A coloured icon is drawn in its own
    // colours and only takes the tint's alpha. The rest are drawn white and take the tint. drawnSmall skips the
    // biggest size, to keep the atlas down for icons only ever drawn small.
    bool Add(Icon icon, const Image& image, bool coloured = false, bool drawnSmall = false);
    // Packs everything added. Once, after the last Add.
    void Finish();

    // Any thread. True once Finish is done.
    bool Ready();

    // Render thread, before ImGui::NewFrame. Hands the atlas to ImGui once Finish is done.
    void Upload();

    bool Has(Icon icon);
    // How big the icon is at a size. A square icon is that size. Wide and narrow ones land halfway between keeping the
    // height and keeping the area, so a wide one neither dwarfs the others nor shrinks to a sliver. Zero when it isn't
    // there.
    ImVec2 Extent(Icon icon, float size);
    // Exactly this tall, as wide as its shape. For key prompts, which must line up. Zero when it isn't there.
    ImVec2 AtHeight(Icon icon, float height);
    // Centred on the point and tinted with the colour. Given a width, an icon wider than that shrinks to fit it and keeps
    // its shape. Without a draw list it goes on the foreground one.
    void Draw(Icon icon, ImVec2 centre, float size, ImU32 colour, float maxWidth = 0, ImDrawList* list = nullptr);
    // Fills the box, which the caller sizes from AtHeight or Extent.
    void DrawIn(Icon icon, ImVec2 min, ImVec2 max, ImU32 colour, ImDrawList* list = nullptr);
}
