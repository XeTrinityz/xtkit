#include "xt/ui/markers.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>
#include <map>
#include <mutex>

#include <imgui.h>

#include "xt/features/catalog.h"
#include "xt/novus/look.h"
#include "xt/novus/mesh.h"
#include "xt/novus/support.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::markers
{
    namespace
    {
        std::mutex lock;
        std::map<std::string, std::vector<Marker>> kinds;
        Projector projector;
        Placer placer;
        Style given;

        struct Rows
        {
            Choice* show = nullptr;
            Slider* size = nullptr;
            Slider* opacity = nullptr;
            Toggle* distance = nullptr;
            Toggle* shrink = nullptr;
        };
        Rows rows;

        // With the lock held.
        Style Current()
        {
            if (!rows.show)
                return given;
            return {static_cast<Show>(rows.show->Index()), rows.size->Value() / 100, rows.opacity->Value() / 100, rows.distance->On(),
                rows.shrink->On()};
        }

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

        // Pins are open this near, and closed to a dot this far.
        constexpr float OpenNear = 40.0f;
        constexpr float ClosedFar = 110.0f;
        // One this close to the middle of the screen opens too, in pixels at 1080p.
        constexpr float LookInner = 45.0f;
        constexpr float LookOuter = 130.0f;
        constexpr float PinRadius = 14.0f;
        constexpr float DotRadius = 4.0f;
        // How open a pin that is only ever a dot is, so it is a bit bigger than a far one.
        constexpr float OnlyDot = 0.15f;
        // The tail's tip hangs this far under the glass, and its sides start this far out to the left and right.
        constexpr float TailLength = 10.0f;
        constexpr float TailWidth = 12.0f;
        constexpr float NameSize = 15.0f;
        constexpr float NoteSize = 12.5f;
        constexpr ImU32 Spent = IM_COL32(150, 158, 170, 255);
        constexpr ImU32 NameColour = IM_COL32(240, 244, 250, 255);

        float Smooth(float from, float to, float value)
        {
            const float t = std::clamp((value - from) / (to - from), 0.0f, 1.0f);
            return t * t * (3 - 2 * t);
        }

        struct Pin
        {
            const Marker* marker;
            ImVec2 at;
            float look;
            float open;
            bool named;
            // The size of the name, and half the height of the pill around it. A pin with no room for its label sits as
            // high as one with a pill, so it stays put when the label comes or goes.
            ImVec2 name;
            float half;
            bool labelled = false;
            ImVec2 from, to;
            float text = 0;
            // How far it is, as its label says it.
            char note[48] = "";
        };

        // The dark glass behind a pin, a circle or a pill drawn out to a point at the tip. It's see-through, so a pointer of
        // its own would show where the two overlap.
        void DrawGlass(ImDrawList* list, const ImVec2& from, const ImVec2& to, const ImVec2& tip, ImU32 colour, float alpha,
            float screen)
        {
            if (alpha <= 0)
                return;
            novus::mesh::Key key(list, novus::mesh::kGlass);
            key << from << to << tip << colour << alpha << screen;
            const novus::mesh::Kept kept(list, key);
            if (kept)
                return;
            constexpr float Down = 1.5707963f, Up = Down * 3, Turn = Down * 4;
            const float round = (to.y - from.y) / 2, middle = from.y + round;
            const float left = from.x + round, right = to.x - round;
            const float wide = std::min(TailWidth * screen, round);
            // How far around the round ends the tail's sides start. With none, they start on the flat part.
            const float turnL = std::max(wide - (tip.x - left), 0.0f) / round;
            const float turnR = std::max(wide - (right - tip.x), 0.0f) / round;
            // Where a side starts, or further on in the direction the edge has there.
            const auto side = [&](float way, float turn, float on) {
                const float out = wide - turn * round + std::sin(turn) * round - std::cos(turn) * on;
                return ImVec2(tip.x + way * out, middle + std::cos(turn) * round + std::sin(turn) * on);
            };
            const auto tail = [&] {
                list->PathLineTo(side(1, turnR, 0));
                list->PathBezierQuadraticCurveTo(side(1, turnR, wide * 0.6f), tip, 8);
                list->PathBezierQuadraticCurveTo(side(-1, turnL, wide * 0.6f), side(-1, turnL, 0), 8);
            };
            const auto outline = [&] {
                // The fill fans out from the first point. Straight over the tip, that reaches all of the shape.
                list->PathLineTo(ImVec2(tip.x, from.y));
                // The arcs stop just short of the points next to them. Two on one spot would leave a speck.
                constexpr float Short = 0.04f;
                list->PathArcTo(ImVec2(right, middle), round, Up + Short, Turn + Down - turnR - Short, 24);
                tail();
                list->PathArcTo(ImVec2(left, middle), round, Down + turnL + Short, Up - Short, 24);
            };
            // One set of points makes the fill and the line around it.
            outline();
            list->AddConvexPolyFilled(list->_Path.Data, list->_Path.Size, WithAlpha(IM_COL32(10, 14, 22, 205), alpha));
            list->PathStroke(WithAlpha(colour, alpha * 0.25f), ImDrawFlags_Closed | ImDrawFlags_StrokeInside, 1 * screen);

            // The marker's colour comes up on the way to the tip.
            const ImVec2 base(tip.x, to.y), full(tip.x, (tip.y + to.y) / 2);
            const ImU32 solid = WithAlpha(colour, alpha);
            const int first = list->VtxBuffer.Size;
            list->PathLineTo(base);
            tail();
            list->AddConvexPolyFilled(list->_Path.Data, list->_Path.Size, solid);
            // The line is the tail alone, without the point the fill starts from.
            list->AddPolyline(list->_Path.Data + 1, list->_Path.Size - 1, solid, ImDrawFlags_StrokeInside, 1.6f * screen);
            list->PathClear();
            novus::GradientPaint(list, first, full, base, solid, WithAlpha(colour, 0));
        }

        void DrawPins(ImDrawList* list, const std::vector<Placed>& placed, const ImVec2& display, float screen, const Style& style)
        {
            using novus::render::Face;
            using novus::render::Fonts;
            using novus::render::Weight;
            ImFont* bold = Fonts::At(NameSize * screen, Weight::SemiBold, Face::Body);
            ImFont* plain = Fonts::At(NoteSize * screen, Weight::Medium, Face::Body);
            const float em = Fonts::EmScale(Face::Body);
            // How near the middle counts as looking stays the same at any size.
            const float reach = screen / style.size;
            const float nameSize = NameSize * screen * em, noteSize = NoteSize * screen * em;
            const float radius = PinRadius * screen, gap = 10 * screen, padX = 17 * screen, padY = 6 * screen;
            const float tail = TailLength * screen, wide = TailWidth * screen;
            const float noteLine = style.distance ? noteSize : 0;

            std::vector<Pin> pins;
            pins.reserve(placed.size());
            for (const auto& [marker, at] : placed)
            {
                if (marker->glyph.empty())
                    continue;
                const float x = at.x - display.x / 2, y = at.y - display.y / 2;
                const float look = 1 - Smooth(LookInner, LookOuter, std::sqrt(x * x + y * y) / reach);
                const Show show = marker->show.value_or(style.show);
                const float near = style.shrink ? 1 - Smooth(OpenNear, ClosedFar, marker->distance) : 1.0f;
                const bool named = show == Show::Full && !marker->label.empty() && bold && plain;
                const ImVec2 name = named ? bold->CalcTextSizeA(nameSize, FLT_MAX, 0, marker->label.c_str()) : ImVec2();
                // On one line it's still taller than the pin in its end.
                const float half = named ? std::max((name.y + noteLine) / 2 + padY, radius + padY / 2) : radius + padY;
                pins.push_back({marker, at, look, show == Show::Dot ? OnlyDot : std::max(look, near), named, name, half});
            }

            // What's looked at first, then the nearest, so those get their labels. Spent ones get what room is left.
            std::stable_sort(pins.begin(), pins.end(), [](const Pin& a, const Pin& b) {
                if (a.marker->spent != b.marker->spent)
                    return b.marker->spent;
                return a.look != b.look ? a.look > b.look : a.marker->distance < b.marker->distance;
            });
            // Two boxes for each label, its pill and its tail, so what's beside the tail stays free.
            std::vector<ImVec4> taken;
            taken.reserve(pins.size() * 2);
            const auto isFree = [&taken](const ImVec4& box) {
                return std::none_of(taken.begin(), taken.end(), [&box](const ImVec4& other) {
                    return box.x < other.z && box.z > other.x && box.y < other.w && box.w > other.y;
                });
            };
            const auto isUnder = [&taken](const ImVec2& at) {
                return std::any_of(taken.begin(), taken.end(), [&at](const ImVec4& box) {
                    return at.x > box.x && at.x < box.z && at.y > box.y && at.y < box.w;
                });
            };
            for (auto& pin : pins)
            {
                if (pin.open < 0.35f || !pin.named)
                    continue;
                if (style.distance)
                    *std::format_to_n(pin.note, sizeof(pin.note) - 1, "{:.0f} m", pin.marker->distance).out = 0;
                const float under = style.distance ? plain->CalcTextSizeA(noteSize, FLT_MAX, 0, pin.note).x : 0;
                const float width = pin.half + radius + gap + padX + std::max(pin.name.x, under);
                const float bottom = pin.at.y - tail;
                const ImVec4 pointer(pin.at.x - wide, bottom, pin.at.x + wide, pin.at.y);
                // The pin sits in the round end. The label goes to its left when there's no room on the right.
                ImVec4 box;
                for (const bool left : {false, true})
                {
                    const float x = left ? pin.at.x + pin.half - width : pin.at.x - pin.half;
                    box = ImVec4(x, bottom - 2 * pin.half, x + width, bottom);
                    pin.labelled = box.x >= 0 && box.z <= display.x && isFree(box) && isFree(pointer);
                    pin.from = ImVec2(box.x, box.y);
                    pin.to = ImVec2(box.z, box.w);
                    pin.text = left ? box.x + padX : pin.at.x + radius + gap;
                    if (pin.labelled)
                        break;
                }
                if (pin.labelled)
                    taken.insert(taken.end(), {box, pointer});
            }

            for (auto it = pins.rbegin(); it != pins.rend(); ++it)
            {
                const Pin& pin = *it;
                const Marker& marker = *pin.marker;
                // One under a label would shine through the text.
                if (!pin.labelled && isUnder(pin.at))
                    continue;
                // One with no room for its label stays small, so a crowd reads as dots around one pin. A near one keeps
                // its pin.
                float open = pin.labelled || !pin.named ? pin.open
                                                                  : std::min(pin.open, 0.3f + 0.7f * Smooth(0.8f, 1.0f, pin.open));
                // A dot sits on the spot, and goes up over it as it opens. Under a label it stays down.
                float rise = Smooth(OnlyDot, 0.4f, pin.open);
                if (!pin.labelled && isUnder(ImVec2(pin.at.x, pin.at.y - (tail + pin.half) * rise)))
                {
                    open = std::min(open, OnlyDot);
                    rise = 0;
                }
                const float r = (DotRadius + (PinRadius - DotRadius) * open) * screen;
                const ImVec2 middle(pin.at.x, pin.at.y - std::lerp(r, tail + pin.half, rise));
                const float alpha = style.opacity * (marker.spent ? 0.55f : 1.0f) * (0.7f + 0.3f * open);
                const ImU32 colour = marker.spent ? Spent : marker.colour;

                // The pin's own glass goes as the pill comes up.
                const float shown = pin.labelled ? alpha * Smooth(0.35f, 0.45f, pin.open) : 0;
                const float round = r + std::min(padY, pin.half - radius) * rise;
                DrawGlass(list, ImVec2(middle.x - round, middle.y - round), ImVec2(middle.x + round, middle.y + round), pin.at,
                    colour, (alpha - shown) * rise, screen);
                if (pin.labelled)
                {
                    DrawGlass(list, pin.from, pin.to, pin.at, colour, shown, screen);
                    const ImVec2 text(pin.text, (pin.from.y + pin.to.y - pin.name.y - noteLine) / 2);
                    list->AddText(bold, nameSize, text, WithAlpha(marker.spent ? Spent : NameColour, shown), marker.label.c_str());
                    if (style.distance)
                        list->AddText(plain, noteSize, ImVec2(text.x, text.y + pin.name.y), WithAlpha(colour, shown), pin.note);
                }

                novus::mesh::Key key(list, novus::mesh::kPin);
                key << middle << r << screen << colour << alpha << open;
                if (const novus::mesh::Kept kept(list, key); !kept)
                {
                    for (int ring = 3; ring > 0; --ring)
                        list->AddCircleFilled(middle, r + static_cast<float>(ring) * 2 * screen, WithAlpha(colour, alpha * 0.07f));
                    list->AddCircleFilled(middle, r, WithAlpha(IM_COL32(12, 17, 27, 240), alpha));
                    // A dot has no room for the glyph, so it's filled in the marker's colour.
                    list->AddCircleFilled(middle, r - 1 * screen, WithAlpha(colour, alpha * (1 - 0.86f * Smooth(0.2f, 0.6f, open))));
                    list->AddCircle(middle, r, WithAlpha(colour, alpha), 0, 1.6f * screen);
                }
                if (const float glyph = Smooth(0.35f, 0.65f, open); glyph > 0)
                    novus::DrawIconCentred(list, novus::look::Glyph(marker.glyph), middle, r * 1.15f, WithAlpha(colour, alpha * glyph));
                if (marker.bar >= 0 && marker.bar < 0.999f && open > 0.3f)
                {
                    // Around the pin from the top, like a clock.
                    constexpr float Top = -1.5707963f, Turn = 6.2831853f;
                    list->PathArcTo(middle, r + 3 * screen, Top, Top + Turn * std::clamp(marker.bar, 0.0f, 1.0f));
                    list->PathStroke(WithAlpha(colour, alpha), 0, 2.5f * screen);
                }
            }
        }
    }

    void SetProjector(Projector project)
    {
        std::scoped_lock guard(lock);
        projector = std::move(project);
    }

    void SetPlacer(Placer place)
    {
        std::scoped_lock guard(lock);
        placer = std::move(place);
    }

    void Set(const std::string& kind, std::vector<Marker> markers)
    {
        std::scoped_lock guard(lock);
        if (markers.empty())
            kinds.erase(kind);
        else
            kinds[kind] = std::move(markers);
    }

    void SetStyle(const Style& style)
    {
        std::scoped_lock guard(lock);
        given = style;
        given.size = std::clamp(style.size, 0.25f, 4.0f);
        given.opacity = std::clamp(style.opacity, 0.0f, 1.0f);
    }

    catalog::Section& AddRows(catalog::Tab& tab, const std::string& id)
    {
        Rows made;
        made.show = catalog::Make<Choice>(id + ".style", "Style", "What each marker shows",
            std::vector<std::string>{"Icon and Name", "Icon Only", "Dot"});
        made.size = catalog::Make<Slider>(id + ".size", "Size", "How big markers are", 50.0f, 200.0f, 5.0f, 100.0f, "%");
        made.opacity = catalog::Make<Slider>(id + ".opacity", "Opacity", "How solid markers are", 20.0f, 100.0f, 5.0f, 100.0f, "%");
        made.distance = catalog::Make<Toggle>(id + ".distance", "Show Distance", "Under each name", true);
        made.shrink = catalog::Make<Toggle>(id + ".shrink", "Shrink Far Ones", "To dots, until you look at them", true);
        for (Feature* row : std::initializer_list<Feature*>{made.show, made.size, made.opacity, made.distance, made.shrink})
            row->preference = true;
        {
            std::scoped_lock guard(lock);
            rows = made;
        }
        return catalog::Add(tab, "Look", {made.show, made.size, made.opacity, made.distance, made.shrink}).Look("eye", "blue");
    }

    Choice* ShowRow(const std::string& id)
    {
        auto* row = catalog::Make<Choice>(id, "Style", "What these markers show",
            std::vector<std::string>{"Same as the Rest", "Icon and Name", "Icon Only", "Dot"});
        row->preference = true;
        return row;
    }

    std::optional<Show> Picked(const Choice& row)
    {
        const int index = row.Index();
        return index > 0 ? std::optional(static_cast<Show>(index - 1)) : std::nullopt;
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
        size_t most = 0;
        for (const auto& [kind, markers] : kinds)
            most += markers.size();
        placed.reserve(most);
        for (const auto& [kind, markers] : kinds)
            for (const auto& marker : markers)
            {
                float position[3] = {marker.position[0], marker.position[1], marker.position[2]};
                if (marker.mover && placer)
                    placer(marker.mover, position);
                if (float x = 0, y = 0; projector(position, x, y))
                    placed.push_back({&marker, ImVec2(x * display.x, y * display.y)});
            }
        if (placed.empty())
            return;
        // The far ones first, so the near ones sit on top.
        std::sort(placed.begin(), placed.end(),
            [](const Placed& a, const Placed& b) { return a.marker->distance > b.marker->distance; });

        // Scaled with the screen's height, so 4K doesn't shrink them.
        const Style style = Current();
        const float screen = std::max(display.y / 1080.0f, 1.0f) * style.size;
        using novus::render::Face;
        using novus::render::Fonts;
        using novus::render::Weight;
        ImFont* font = Fonts::At(LabelSize * screen, Weight::SemiBold, Face::Body);
        const float em = Fonts::EmScale(Face::Body);
        for (const auto& [marker, at] : placed)
        {
            if (!marker->glyph.empty())
                continue;
            const float distant = std::clamp((marker->distance - FadeStart) / (FadeEnd - FadeStart), 0.0f, 1.0f);
            const float alpha = style.opacity * (1.0f - distant * (1.0f - FarAlpha));
            const Show show = marker->show.value_or(style.show);
            const float s = screen * (1.0f - distant * (1.0f - FarSize));
            const ImU32 colour = WithAlpha(marker->colour, alpha);
            const ImU32 outline = WithAlpha(Outline, alpha);

            float top = at.y;
            if (show == Show::Dot)
            {
                list->AddCircleFilled(at, DotRadius * s, colour);
                list->AddCircle(at, DotRadius * s, outline, 0, s);
                continue;
            }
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
            if (show == Show::Full && !marker->label.empty() && font)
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
        DrawPins(list, placed, display, screen, style);
    }
}
