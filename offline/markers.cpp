#include "scene.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include "stage.h"
#include "xt/ui/markers.h"

namespace offline
{
    using namespace stage;
    using namespace xt;
    using markers::Marker;
    using markers::Show;

    namespace
    {
        constexpr uint32_t Cyan = IM_COL32(79, 208, 236, 255);
        constexpr uint32_t Rose = IM_COL32(244, 114, 134, 255);
        constexpr uint32_t Amber = IM_COL32(245, 190, 90, 255);
        constexpr uint32_t Emerald = IM_COL32(74, 214, 160, 255);
        constexpr uint32_t Blue = IM_COL32(110, 170, 255, 255);
        constexpr uint32_t Purple = IM_COL32(180, 140, 255, 255);

        // Where on the screen, from 0 to 1, in place of a spot in a world.
        Marker At(float x, float y, uint32_t colour, const char* glyph, const char* label, float distance)
        {
            Marker marker;
            marker.position[0] = x;
            marker.position[1] = y;
            marker.colour = colour;
            marker.glyph = glyph;
            marker.label = label;
            marker.distance = distance;
            return marker;
        }

        // One of each kind of marker there is.
        std::vector<Marker> Sheet()
        {
            std::vector<Marker> list = {
                At(0.06f, 0.16f, Cyan, "package", "Mixed Supplies", 15),
                At(0.24f, 0.16f, Rose, "skull", "Drone", 22),
                At(0.42f, 0.16f, Amber, "hive", "Egg", 31),
                At(0.60f, 0.16f, Blue, "log-out", "Service Lift to the Lower Decks", 8),
                At(0.80f, 0.16f, Emerald, "user", "Colonist", 12),
                // Too close to the right edge for its label.
                At(0.985f, 0.30f, Purple, "wind", "Spawn Point", 38),
            };
            // Taken already, and hurt.
            list.push_back(At(0.06f, 0.34f, Cyan, "package", "Ammo", 18));
            list.back().spent = true;
            const float health[] = {0.85f, 0.5f, 0.15f};
            for (int i = 0; i < 3; ++i)
            {
                list.push_back(At(0.24f + 0.18f * static_cast<float>(i), 0.34f, Rose, "skull", "Warrior", 20));
                list.back().bar = health[i];
            }
            // From open to a dot, most of it within a few metres. The one mid-screen is open at any distance.
            const float distances[] = {40, 65, 76, 79, 110, 82, 85, 90, 110};
            for (int i = 0; i < 9; ++i)
                list.push_back(At(0.05f + 0.115f * static_cast<float>(i), 0.52f, Amber, "flask", "Sample", distances[i]));
            // Each way to show one.
            const std::pair<Show, const char*> shows[] = {{Show::Full, "Full"}, {Show::Icon, "Icon"}, {Show::Dot, "Dot"}};
            for (int i = 0; i < 3; ++i)
            {
                list.push_back(At(0.06f + 0.14f * static_cast<float>(i), 0.70f, Emerald, "medkit", shows[i].second, 10));
                list.back().show = shows[i].first;
                list.push_back(At(0.06f + 0.14f * static_cast<float>(i), 0.86f, Blue, "", shows[i].second, 10));
                list.back().show = shows[i].first;
                list.back().bar = 0.6f;
            }
            // Hurt, with no label.
            for (int i = 0; i < 2; ++i)
            {
                list.push_back(At(0.41f + 0.05f * static_cast<float>(i), 0.70f, Rose, "skull", "Warrior", 10));
                list.back().show = Show::Icon;
                list.back().bar = health[i];
            }
            // Several in one spot, near and further off.
            const char* names[] = {"Drone", "Warrior", "Praetorian", "Facehugger", "Crusher"};
            for (int i = 0; i < 5; ++i)
            {
                const float x = 0.035f * static_cast<float>(i % 3), y = 0.05f * static_cast<float>(i / 2);
                list.push_back(At(0.60f + x, 0.74f + y, Rose, "skull", names[i], 12 + 4.0f * static_cast<float>(i)));
                list.push_back(At(0.42f + x, 0.84f + y, Rose, "skull", names[i], 56 + 4.0f * static_cast<float>(i)));
            }
            // Right at the top and the bottom.
            list.push_back(At(0.86f, 0.02f, Cyan, "monitor", "Terminal", 14));
            list.push_back(At(0.86f, 0.985f, Cyan, "monitor", "Terminal", 14));
            return list;
        }

        void Pages()
        {
            markers::SetProjector([](const float* position, float& x, float& y) {
                x = position[0];
                y = position[1];
                return true;
            });
        }

        // What's drawn in one colour, in the columns around a spot. It ends in the middle of the soft edge.
        ImRect Drawn(uint32_t colour, float x = 0, float reach = FLT_MAX)
        {
            ImRect solid(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX), clear = solid;
            for (const auto& vertex : ImGui::GetBackgroundDrawList()->VtxBuffer)
                if (((vertex.col ^ colour) & ~IM_COL32_A_MASK) == 0 && std::abs(vertex.pos.x - x) < reach)
                    (vertex.col & IM_COL32_A_MASK ? solid : clear).Add(vertex.pos);
            return ImRect(ImLerp(solid.Min, clear.Min, 0.5f), ImLerp(solid.Max, clear.Max, 0.5f));
        }

        // Whether a see-through shape lies over itself somewhere, which shows as a dark speck.
        bool Folded(uint32_t colour)
        {
            const ImDrawList* list = ImGui::GetBackgroundDrawList();
            for (int i = 0; i < list->IdxBuffer.Size; i += 3)
            {
                const ImDrawVert& a = list->VtxBuffer[list->IdxBuffer[i]];
                const ImDrawVert& b = list->VtxBuffer[list->IdxBuffer[i + 1]];
                const ImDrawVert& c = list->VtxBuffer[list->IdxBuffer[i + 2]];
                const float turn = (b.pos.x - a.pos.x) * (c.pos.y - a.pos.y) - (b.pos.y - a.pos.y) * (c.pos.x - a.pos.x);
                if ((((a.col ^ colour) | (b.col ^ colour) | (c.col ^ colour)) & ~IM_COL32_A_MASK) == 0 && turn < -0.001f)
                    return true;
            }
            return false;
        }

        // A pin has to point at its spot and be the same shape at every size.
        void Measure()
        {
            constexpr uint32_t Glass = IM_COL32(10, 14, 22, 0);
            constexpr uint32_t Disc = IM_COL32(12, 17, 27, 0);
            const auto draw = [](std::vector<Marker> list, const markers::Style& style) {
                markers::Set("sheet", std::move(list));
                markers::SetStyle(style);
                Steps(2);
            };

            float off = 0, least = FLT_MAX, most = 0, mirror = 0;
            bool folded = false, inView = true;
            for (const int height : {1080, 2160})
                for (const float size : {0.5f, 0.75f, 1.0f, 1.35f, 1.5f, 2.0f})
                    for (const auto& [show, distance] :
                        {std::pair{Show::Full, true}, std::pair{Show::Full, false}, std::pair{Show::Icon, true}})
                    {
                        const float width = static_cast<float>(height * 16 / 9);
                        const float scale = size * static_cast<float>(height) / 1080;
                        Size(height * 16 / 9, height);
                        ImRect edges[2];
                        for (const bool right : {false, true})
                        {
                            const float x = right ? 0.97f : 0.03f;
                            draw({At(x, 0.4f, Blue, "log-out", "Service Lift to the Lower Decks", 8)},
                                {.show = show, .size = size, .distance = distance});
                            const ImRect glass = Drawn(Glass);
                            const ImVec2 pin = Drawn(Disc).GetCenter();
                            const float tip = std::abs(glass.Max.y - 0.4f * static_cast<float>(height));
                            off = std::max({off, tip, std::abs(pin.x - x * width)});
                            // The pin is halfway up the glass, so its top gives its bottom too.
                            const float tail = (glass.Max.y - (2 * pin.y - glass.Min.y)) / scale;
                            least = std::min(least, tail);
                            most = std::max(most, tail);
                            folded = folded || Folded(Glass);
                            const float wide = (show == Show::Full ? 200 : 30) * scale;
                            inView = inView && glass.Min.x >= 0 && glass.Max.x <= width && glass.GetWidth() > wide;
                            edges[right] = glass;
                        }
                        const auto& [left, right] = edges;
                        mirror = std::max({mirror, std::abs(left.Min.x + right.Max.x - width), std::abs(left.Max.x + right.Min.x - width)});
                    }
            Check(off < 0.05f, std::format("the tip is on the spot at every size, {:.3f} px off at most", off));
            Check(most - least < 0.05f,
                std::format("the tail reaches the same share of the size under the glass, {:.2f} to {:.2f}", least, most));
            Check(inView && mirror < 0.05f, "at the left and right edge a label is in view, and one is the other mirrored");
            Check(!folded, "the glass never lies over itself");

            Size(1920, 1080);
            const ImVec2 spot(0.3f * 1920, 0.4f * 1080);
            float last = 0, step = 0;
            off = 0;
            for (float distance = 110; distance >= 40; distance -= 0.5f)
            {
                draw({At(0.3f, 0.4f, Amber, "flask", "Sample", distance)}, {});
                const float middle = Drawn(Disc).GetCenter().y;
                step = std::max(step, last > 0 ? std::abs(middle - last) : 0);
                last = middle;
                if (const ImRect glass = Drawn(Glass); glass.Max.y > 0)
                    off = std::max(off, std::abs(glass.Max.y - spot.y));
            }
            // The pill comes up over the pin's own glass, and the soft edges of the two tips aren't as wide.
            Check(step < 2.5f && off < 0.5f,
                std::format("a pin opens with no jump, {:.1f} px in half a metre at most", step));

            const Marker middle = At(0.3f, 0.4f, Amber, "flask", "Sample", 60);
            draw({middle}, {});
            const ImVec2 labelled = Drawn(Disc, spot.x, 20).GetCenter();
            // Two nearer ones take the room on both sides.
            draw({middle, At(0.22f, 0.4f, Rose, "skull", "Drone", 20), At(0.335f, 0.4f, Rose, "skull", "Drone", 20)}, {});
            const ImVec2 alone = Drawn(Disc, spot.x, 20).GetCenter();
            Check(Drawn(Glass, spot.x, 40).GetWidth() < 40 && std::abs(alone.y - labelled.y) < 0.05f,
                "a pin stays put when its label goes");

            // The far one's spot is clear of the near one's label, and its head isn't.
            draw({At(0.3f, 0.4f, Rose, "skull", "Praetorian", 20), At(0.33f, 0.403f, Amber, "flask", "Sample", 30)}, {});
            const ImRect dot = Drawn(Disc, 0.33f * 1920, 20);
            Check(dot.GetWidth() < 12 && std::abs(dot.Max.y - 0.403f * 1080) < 0.5f,
                "a pin with a label over its head is a dot on its spot");
        }

        void Look()
        {
            open = false;
            markers::Set("sheet", Sheet());
            for (const float size : {0.5f, 0.75f, 1.0f, 1.35f, 2.0f})
            {
                markers::SetStyle({.size = size});
                Steps(5);
                Shot(std::format("size-{:03.0f}", size * 100));
            }
            markers::SetStyle({.distance = false});
            Steps(5);
            Shot("no-distance");
            markers::SetStyle({.show = Show::Icon});
            Steps(5);
            Shot("icon-only");
            markers::SetStyle({.opacity = 0.5f});
            Steps(5);
            Shot("half-opacity");
            markers::SetStyle({});
            for (const auto& [width, height] : {std::pair{1280, 720}, std::pair{3840, 2160}})
            {
                Size(width, height);
                Steps(5);
                Shot(std::format("screen-{}", height));
            }
            Measure();
            markers::Clear();
        }

        constexpr Scene scenes[] = {
            {"markers", &Pages, &Look},
        };
    }

    std::span<const Scene> MarkerScenes()
    {
        return scenes;
    }
}
