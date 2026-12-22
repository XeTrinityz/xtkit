#include "xt/ui/markers.h"

#include <algorithm>
#include <cfloat>
#include <map>
#include <mutex>

#include <imgui.h>

#include "xt/novus/support.h"

namespace xt::markers
{
    namespace
    {
        std::mutex lock;
        std::map<std::string, std::vector<Marker>> kinds;
        Projector projector;

        constexpr float LabelSize = 15.0f;
        constexpr float ChevronWidth = 9.0f;
        constexpr float ChevronHeight = 7.0f;
        constexpr float PictureSize = 24.0f;
        constexpr float BarWidth = 34.0f;
        constexpr float BarHeight = 3.0f;
        constexpr float PlatePadding = 5.0f;
        constexpr ImU32 Plate = IM_COL32(10, 14, 22, 180);
        constexpr ImU32 Outline = IM_COL32(0, 0, 0, 220);
        // Near markers are full size and solid. They fade and shrink out to this far, then stay there.
        constexpr float FadeStart = 15.0f;
        constexpr float FadeEnd = 200.0f;
        constexpr float FarAlpha = 0.45f;
        constexpr float FarSize = 0.7f;

        ImU32 WithAlpha(ImU32 colour, float alpha)
        {
            const auto a = static_cast<ImU32>(static_cast<float>((colour >> IM_COL32_A_SHIFT) & 0xFF) * alpha);
            return (colour & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
        }

        struct Placed
        {
            const Marker* marker;
            ImVec2 at;
        };
    }

    void SetProjector(Projector project)
    {
        std::scoped_lock guard(lock);
        projector = std::move(project);
    }

    void Set(const std::string& kind, std::vector<Marker> markers)
    {
        std::scoped_lock guard(lock);
        if (markers.empty())
            kinds.erase(kind);
        else
            kinds[kind] = std::move(markers);
    }

    void Clear()
    {
        std::scoped_lock guard(lock);
        kinds.clear();
    }

    void Draw(ImDrawList* list, const ImVec2& display)
    {
        std::scoped_lock guard(lock);
        if (!projector || kinds.empty())
            return;
        std::vector<Placed> placed;
        for (const auto& [kind, markers] : kinds)
            for (const auto& marker : markers)
                if (float x = 0, y = 0; projector(marker.position, x, y))
                    placed.push_back({&marker, ImVec2(x * display.x, y * display.y)});
        if (placed.empty())
            return;
        // The far ones first, so the near ones sit on top.
        std::sort(placed.begin(), placed.end(),
            [](const Placed& a, const Placed& b) { return a.marker->distance > b.marker->distance; });

        // Scaled with the screen's height, so 4K doesn't shrink them.
        const float screen = std::max(display.y / 1080.0f, 1.0f);
        using novus::render::Face;
        using novus::render::Fonts;
        using novus::render::Weight;
        ImFont* font = Fonts::At(LabelSize * screen, Weight::SemiBold, Face::Body);
        const float em = Fonts::EmScale(Face::Body);
        for (const auto& [marker, at] : placed)
        {
            const float distant = std::clamp((marker->distance - FadeStart) / (FadeEnd - FadeStart), 0.0f, 1.0f);
            const float alpha = 1.0f - distant * (1.0f - FarAlpha);
            const float s = screen * (1.0f - distant * (1.0f - FarSize));
            const ImU32 colour = WithAlpha(marker->colour, alpha);
            const ImU32 outline = WithAlpha(Outline, alpha);

            float top = at.y;
            if (ui::icons::Has(marker->icon))
            {
                // The picture sits on the spot. A dark copy just below keeps it readable over a bright scene.
                const float size = PictureSize * s;
                ui::icons::Draw(marker->icon, ImVec2(at.x + 1.5f * s, at.y + 1.5f * s), size, outline, 0.0f, list);
                ui::icons::Draw(marker->icon, at, size, colour, 0.0f, list);
                top -= ui::icons::Extent(marker->icon, size).y / 2 + 5 * s;
            }
            else
            {
                // A chevron pointing down at the spot.
                const float halfWidth = ChevronWidth * s / 2, height = ChevronHeight * s;
                const ImVec2 chevron[] = {{at.x - halfWidth, at.y - height}, {at.x + halfWidth, at.y - height}, {at.x, at.y}};
                list->AddTriangleFilled(chevron[0], chevron[1], chevron[2], colour);
                list->AddPolyline(chevron, 3, outline, ImDrawFlags_Closed, s);
                top -= height + 3 * s;
            }
            if (!marker->label.empty() && font)
            {
                const float size = LabelSize * s * em, pad = PlatePadding * s;
                const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.0f, marker->label.c_str());
                const ImVec2 from(at.x - extent.x / 2 - pad, top - extent.y - pad / 2);
                list->AddRectFilled(from, ImVec2(at.x + extent.x / 2 + pad, top), WithAlpha(Plate, alpha), 4 * s);
                list->AddText(font, size, ImVec2(from.x + pad, from.y + pad / 4), colour, marker->label.c_str());
                top = from.y - 2 * s;
            }
            // Only once it's below full. A full bar on everything reads as an underline.
            if (marker->bar >= 0.0f && marker->bar < 0.999f)
            {
                const float width = BarWidth * s;
                const ImVec2 from(at.x - width / 2, top - BarHeight * s), to(at.x + width / 2, top);
                list->AddRectFilled(from, to, outline);
                list->AddRectFilled(from, ImVec2(from.x + width * std::clamp(marker->bar, 0.0f, 1.0f), to.y), colour);
            }
        }
    }
}
