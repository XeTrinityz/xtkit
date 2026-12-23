// The glyph bodies, the name table and the mark.

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "xt/novus/color.h"
#include "xt/novus/icons.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus {
namespace {

constexpr float kGrid = 24.f;
constexpr float kPi = 3.14159265f;

// A pen over a 24x24 grid mapped into the caller's box. Icon bodies are written in grid units, so
// none of them carry a scale factor.
struct Pen {
    ImDrawList* dl;
    ImVec2 origin;
    float unit;     // pixels per grid unit
    ImU32 col;
    float stroke;   // pixels

    [[nodiscard]] ImVec2 At(float x, float y) const noexcept {
        return ImVec2(origin.x + x * unit, origin.y + y * unit);
    }

    void Line(float x1, float y1, float x2, float y2) const {
        dl->AddLine(At(x1, y1), At(x2, y2), col, stroke);
    }

    // Open polyline with round caps. ImGui has no cap style, so the caps are two dots, which keeps
    // strokes from looking chopped.
    void Path(std::initializer_list<ImVec2> pts, bool closed = false) const {
        dl->PathClear();
        for (const ImVec2& p : pts) dl->PathLineTo(At(p.x, p.y));
        dl->PathStroke(col, closed ? ImDrawFlags_Closed : 0, stroke);
        if (!closed && pts.size() > 1 && stroke > 1.6f) {
            const float r = stroke * 0.5f;
            const ImVec2 a = *pts.begin();
            const ImVec2 b = *(pts.end() - 1);
            dl->AddCircleFilled(At(a.x, a.y), r, col, 8);
            dl->AddCircleFilled(At(b.x, b.y), r, col, 8);
        }
    }

    void Poly(std::initializer_list<ImVec2> pts) const {
        dl->PathClear();
        for (const ImVec2& p : pts) dl->PathLineTo(At(p.x, p.y));
        dl->PathFillConvex(col);
    }

    void Circle(float cx, float cy, float r, bool filled = false) const {
        if (filled) {
            dl->AddCircleFilled(At(cx, cy), r * unit, col, 0);
        } else {
            dl->AddCircle(At(cx, cy), r * unit, col, 0, stroke);
        }
    }

    // Angles in turns (0..1) clockwise from three o'clock, which is easier to author than radians.
    void Arc(float cx, float cy, float r, float from, float to) const {
        dl->PathClear();
        dl->PathArcTo(At(cx, cy), r * unit, from * 2.f * kPi, to * 2.f * kPi, 0);
        dl->PathStroke(col, 0, stroke);
    }

    void Rect(float x, float y, float w, float h, float rounding, bool filled = false) const {
        const ImVec2 a = At(x, y);
        const ImVec2 b = At(x + w, y + h);
        if (filled) {
            dl->AddRectFilled(a, b, col, rounding * unit);
            return;
        }
        // Corners with a set number of segments. ImGui's own picks too few when the corner is about as wide as the
        // stroke, and the outline folds over itself.
        const float r = std::min(rounding * unit, std::min(b.x - a.x, b.y - a.y) * 0.5f);
        dl->PathClear();
        dl->PathArcTo(ImVec2(a.x + r, a.y + r), r, kPi, kPi * 1.5f, 6);
        dl->PathArcTo(ImVec2(b.x - r, a.y + r), r, kPi * 1.5f, kPi * 2.f, 6);
        dl->PathArcTo(ImVec2(b.x - r, b.y - r), r, 0.f, kPi * 0.5f, 6);
        dl->PathArcTo(ImVec2(a.x + r, b.y - r), r, kPi * 0.5f, kPi, 6);
        dl->PathStroke(col, ImDrawFlags_Closed, stroke);
    }

    void Dot(float cx, float cy, float r) const { Circle(cx, cy, r, true); }

    void Oval(float cx, float cy, float rx, float ry) const {
        dl->AddEllipseFilled(At(cx, cy), ImVec2(rx * unit, ry * unit), col);
    }

    // A stadium from one end centre to the other, r wide either side.
    void Capsule(float x1, float y1, float x2, float y2, float r) const {
        const float a = std::atan2(y2 - y1, x2 - x1);
        dl->PathClear();
        dl->PathArcTo(At(x2, y2), r * unit, a - kPi * 0.5f, a + kPi * 0.5f, 10);
        dl->PathArcTo(At(x1, y1), r * unit, a + kPi * 0.5f, a + kPi * 1.5f, 10);
        dl->PathStroke(col, ImDrawFlags_Closed, stroke);
    }

    // A closed ring of points from angle 0 round to 2 pi, for ellipses and the like.
    template <class F>
    void Loop(int count, F&& point) const {
        dl->PathClear();
        for (int i = 0; i < count; ++i) {
            const ImVec2 v = point(static_cast<float>(i) / static_cast<float>(count) * 2.f * kPi);
            dl->PathLineTo(At(v.x, v.y));
        }
        dl->PathStroke(col, ImDrawFlags_Closed, stroke);
    }
};

// A four-pointed sparkle, alone and as decoration on other icons. It is concave, so it is drawn as
// four triangles from the centre, since PathFillConvex leaves artefacts on concave paths.
void Sparkle(const Pen& p, float cx, float cy, float r) {
    const float w = r * 0.30f;
    const ImVec2 c = p.At(cx, cy);
    const ImVec2 up = p.At(cx, cy - r), down = p.At(cx, cy + r);
    const ImVec2 left = p.At(cx - r, cy), right = p.At(cx + r, cy);
    const ImVec2 lw = p.At(cx - w, cy), rw = p.At(cx + w, cy);
    const ImVec2 uw = p.At(cx, cy - w), dw = p.At(cx, cy + w);

    p.dl->AddTriangleFilled(up, lw, rw, p.col);
    p.dl->AddTriangleFilled(down, lw, rw, p.col);
    p.dl->AddTriangleFilled(left, uw, dw, p.col);
    p.dl->AddTriangleFilled(right, uw, dw, p.col);
    p.dl->AddCircleFilled(c, w * p.unit, p.col, 12);
}

// Three puffs on a flat base, moved down by dy.
void CloudOutline(const Pen& p, float dy) {
    p.dl->PathClear();
    p.dl->PathArcTo(p.At(6.5f, 15.f + dy), 3.5f * p.unit, kPi * 0.5f, kPi * 1.4f, 12);
    p.dl->PathArcTo(p.At(11.5f, 11.5f + dy), 5.f * p.unit, kPi * 1.1f, kPi * 1.85f, 16);
    p.dl->PathArcTo(p.At(17.f, 15.f + dy), 3.5f * p.unit, kPi * 1.6f, kPi * 2.5f, 12);
    p.dl->PathStroke(p.col, ImDrawFlags_Closed, p.stroke);
}

void Body(Icon icon, const Pen& p) {
    switch (icon) {
        // Nav
        case Icon::Home:
            p.Path({{3.5f, 10.f}, {12.f, 3.5f}, {20.5f, 10.f}});
            p.Path({{5.5f, 9.f}, {5.5f, 20.f}, {18.5f, 20.f}, {18.5f, 9.f}});
            p.Path({{9.75f, 20.f}, {9.75f, 14.f}, {14.25f, 14.f}, {14.25f, 20.f}});
            break;

        case Icon::Sparkles:
            Sparkle(p, 10.f, 10.f, 6.5f);
            Sparkle(p, 18.f, 17.5f, 3.6f);
            break;

        case Icon::Sliders:
            p.Line(3.5f, 7.f, 20.5f, 7.f);
            p.Line(3.5f, 12.f, 20.5f, 12.f);
            p.Line(3.5f, 17.f, 20.5f, 17.f);
            p.Circle(8.f, 7.f, 2.4f, true);
            p.Circle(16.f, 12.f, 2.4f, true);
            p.Circle(10.5f, 17.f, 2.4f, true);
            break;

        case Icon::Gallery:
            p.Rect(3.5f, 5.f, 17.f, 14.f, 2.5f);
            // A horizon and a sun, which reads at 14px where a mountain doesn't.
            p.Circle(9.f, 10.f, 1.7f, true);
            p.Path({{4.5f, 17.5f}, {9.5f, 12.5f}, {13.f, 16.f}, {16.f, 13.5f}, {19.5f, 17.f}});
            break;

        case Icon::Terminal:
            p.Rect(3.f, 4.5f, 18.f, 15.f, 2.5f);
            p.Path({{7.f, 10.f}, {10.f, 12.5f}, {7.f, 15.f}});
            p.Line(12.5f, 15.f, 17.f, 15.f);
            break;

        case Icon::Pulse:
            p.Path({{2.5f, 12.f},
                    {7.f, 12.f},
                    {9.5f, 5.5f},
                    {13.f, 18.5f},
                    {15.5f, 12.f},
                    {21.5f, 12.f}});
            break;

        // Chrome
        case Icon::Close:
            p.Line(6.5f, 6.5f, 17.5f, 17.5f);
            p.Line(17.5f, 6.5f, 6.5f, 17.5f);
            break;

        case Icon::Minus:
            p.Line(6.f, 12.f, 18.f, 12.f);
            break;

        case Icon::Search:
            p.Circle(10.5f, 10.5f, 6.f);
            p.Line(15.f, 15.f, 20.f, 20.f);
            break;

        case Icon::ChevronUp:
            p.Path({{6.5f, 14.5f}, {12.f, 9.f}, {17.5f, 14.5f}});
            break;

        case Icon::ChevronDown:
            p.Path({{6.5f, 9.5f}, {12.f, 15.f}, {17.5f, 9.5f}});
            break;

        case Icon::ChevronRight:
            p.Path({{9.5f, 6.5f}, {15.f, 12.f}, {9.5f, 17.5f}});
            break;

        // The exact mirror of the one above, so the pair reads as one control.
        case Icon::ChevronLeft:
            p.Path({{14.5f, 6.5f}, {9.f, 12.f}, {14.5f, 17.5f}});
            break;

        case Icon::Check:
            p.Path({{5.f, 12.5f}, {10.f, 17.f}, {19.f, 7.f}});
            break;

        // Status
        case Icon::Info:
            p.Circle(12.f, 12.f, 8.5f);
            p.Dot(12.f, 7.75f, 1.15f);
            p.Line(12.f, 11.f, 12.f, 16.5f);
            break;

        case Icon::CheckCircle:
            p.Circle(12.f, 12.f, 8.5f);
            p.Path({{8.f, 12.25f}, {11.f, 15.25f}, {16.f, 9.f}});
            break;

        case Icon::Warning:
            p.Path({{12.f, 3.5f}, {21.5f, 19.5f}, {2.5f, 19.5f}}, true);
            p.Line(12.f, 9.5f, 12.f, 14.f);
            p.Dot(12.f, 16.75f, 1.15f);
            break;

        case Icon::XCircle:
            p.Circle(12.f, 12.f, 8.5f);
            p.Line(9.f, 9.f, 15.f, 15.f);
            p.Line(15.f, 9.f, 9.f, 15.f);
            break;

        case Icon::Shield:
            p.Path({{12.f, 2.75f},
                    {19.5f, 6.f},
                    {19.5f, 12.f},
                    {12.f, 21.25f},
                    {4.5f, 12.f},
                    {4.5f, 6.f}},
                   true);
            p.Path({{8.75f, 12.f}, {11.f, 14.25f}, {15.25f, 9.5f}});
            break;

        case Icon::Lock:
            // Body and shackle together centred in the box, so it lines up with the text beside it.
            p.Rect(5.f, 9.f, 14.f, 10.f, 2.5f);
            p.Arc(12.f, 9.f, 4.f, 0.5f, 1.f);
            p.Dot(12.f, 13.5f, 1.3f);
            break;

        // Actions
        case Icon::User:
            p.Circle(12.f, 8.5f, 3.75f);
            p.Arc(12.f, 20.f, 6.5f, 0.5f, 1.f);
            break;

        case Icon::SignOut:
            p.Path({{13.f, 4.5f}, {5.f, 4.5f}, {5.f, 19.5f}, {13.f, 19.5f}});
            p.Line(10.f, 12.f, 20.5f, 12.f);
            p.Path({{16.5f, 8.f}, {20.5f, 12.f}, {16.5f, 16.f}});
            break;

        case Icon::Refresh:
            // Three quarters of a ring turning anticlockwise, with the break at the bottom left and the
            // head at nine o'clock pointing down into it. The head sits on the arc's endpoint along its
            // tangent, so turn both together or the head ends up beside the curve.
            p.Arc(12.f, 12.f, 7.5f, 0.5f, 1.25f);
            p.Poly({{1.6f, 11.6f}, {7.4f, 11.6f}, {4.5f, 15.8f}});
            break;

        case Icon::Save:
            p.Path({{5.f, 4.5f}, {16.f, 4.5f}, {19.5f, 8.f}, {19.5f, 19.5f}, {5.f, 19.5f}}, true);
            p.Line(8.5f, 4.5f, 8.5f, 9.5f);
            p.Line(8.5f, 9.5f, 15.f, 9.5f);
            p.Rect(8.f, 13.f, 8.f, 6.5f, 1.f);
            break;

        case Icon::Download:
            // An arrow into a tray that is open at the top. Closed, it reads as a box with a line in it.
            p.Path({{4.5f, 15.f}, {4.5f, 19.5f}, {19.5f, 19.5f}, {19.5f, 15.f}});
            p.Line(12.f, 3.5f, 12.f, 14.5f);
            p.Path({{7.5f, 10.f}, {12.f, 14.5f}, {16.5f, 10.f}});
            break;

        case Icon::Pencil:
            // Nib, barrel and the line it writes on. Without the line it looks like a cursor at 13px.
            p.Path({{4.f, 20.f}, {4.75f, 16.25f}, {16.f, 5.f}, {19.f, 8.f}, {7.75f, 19.25f}}, true);
            p.Line(14.f, 7.f, 17.f, 10.f);
            p.Line(12.f, 20.f, 20.f, 20.f);
            break;

        case Icon::Trash:
            p.Line(4.f, 6.5f, 20.f, 6.5f);
            p.Path({{9.f, 6.5f}, {9.f, 4.f}, {15.f, 4.f}, {15.f, 6.5f}});
            p.Path({{6.f, 6.5f}, {7.f, 20.f}, {17.f, 20.f}, {18.f, 6.5f}});
            p.Line(10.f, 10.f, 10.f, 16.5f);
            p.Line(14.f, 10.f, 14.f, 16.5f);
            break;

        case Icon::Bolt:
            p.Poly({{13.5f, 2.5f}, {5.f, 13.5f}, {10.5f, 13.5f}, {9.5f, 21.5f}, {19.f, 10.f},
                    {13.f, 10.f}});
            break;

        case Icon::Star: {
            // Ten alternating radii.
            ImVec2 pts[10];
            for (int i = 0; i < 10; ++i) {
                const float a = -kPi * 0.5f + static_cast<float>(i) * kPi / 5.f;
                const float r = (i % 2 == 0) ? 9.f : 3.9f;
                pts[i] = p.At(12.f + std::cos(a) * r, 12.f + std::sin(a) * r);
            }
            p.dl->PathClear();
            for (const ImVec2& v : pts) p.dl->PathLineTo(v);
            p.dl->PathFillConcave(p.col);
            break;
        }

        case Icon::Flame:
            p.Path({{12.f, 2.5f},
                    {17.5f, 8.5f},
                    {19.f, 14.f},
                    {16.f, 20.f},
                    {8.f, 20.f},
                    {5.f, 14.f},
                    {7.5f, 9.f},
                    {9.f, 12.f},
                    {10.f, 6.f}},
                   true);
            break;

        case Icon::Cog: {
            // Square teeth, so it reads as a gear and not the sun.
            p.Circle(12.f, 12.f, 3.f);
            p.Circle(12.f, 12.f, 6.5f);
            for (int i = 0; i < 8; ++i) {
                const float a = static_cast<float>(i) * kPi * 0.25f;
                const float c = std::cos(a), sn = std::sin(a);
                const float half = 1.6f;
                p.Poly({{12.f + c * 6.f - sn * half, 12.f + sn * 6.f + c * half},
                        {12.f + c * 9.4f - sn * half, 12.f + sn * 9.4f + c * half},
                        {12.f + c * 9.4f + sn * half, 12.f + sn * 9.4f - c * half},
                        {12.f + c * 6.f + sn * half, 12.f + sn * 6.f - c * half}});
            }
            break;
        }

        case Icon::Grid:
            p.Rect(3.5f, 3.5f, 7.f, 7.f, 1.5f);
            p.Rect(13.5f, 3.5f, 7.f, 7.f, 1.5f);
            p.Rect(3.5f, 13.5f, 7.f, 7.f, 1.5f);
            p.Rect(13.5f, 13.5f, 7.f, 7.f, 1.5f);
            break;

        case Icon::List:
            for (const float y : {6.f, 12.f, 18.f}) {
                p.Dot(4.5f, y, 1.2f);
                p.Line(9.f, y, 20.f, y);
            }
            break;

        case Icon::Menu:
            p.Line(4.f, 6.5f, 20.f, 6.5f);
            p.Line(4.f, 12.f, 20.f, 12.f);
            p.Line(4.f, 17.5f, 20.f, 17.5f);
            break;

        case Icon::Plus:
            p.Line(12.f, 5.f, 12.f, 19.f);
            p.Line(5.f, 12.f, 19.f, 12.f);
            break;

        case Icon::ArrowLeft:
            p.Line(19.f, 12.f, 5.5f, 12.f);
            p.Path({{11.f, 6.f}, {5.f, 12.f}, {11.f, 18.f}});
            break;

        case Icon::ArrowRight:
            p.Line(5.f, 12.f, 18.5f, 12.f);
            p.Path({{13.f, 6.f}, {19.f, 12.f}, {13.f, 18.f}});
            break;

        case Icon::ArrowUp:
            p.Line(12.f, 19.f, 12.f, 5.5f);
            p.Path({{6.f, 11.f}, {12.f, 5.f}, {18.f, 11.f}});
            break;

        case Icon::ArrowDown:
            p.Line(12.f, 5.f, 12.f, 18.5f);
            p.Path({{6.f, 13.f}, {12.f, 19.f}, {18.f, 13.f}});
            break;

        case Icon::Filter:
            p.Path({{3.5f, 5.f}, {20.5f, 5.f}, {14.f, 12.5f}, {14.f, 19.f}, {10.f, 17.f}, {10.f, 12.5f}}, true);
            break;

        case Icon::Sort:
            p.Line(8.f, 19.f, 8.f, 5.f);
            p.Path({{4.5f, 8.5f}, {8.f, 5.f}, {11.5f, 8.5f}});
            p.Line(16.f, 5.f, 16.f, 19.f);
            p.Path({{12.5f, 15.5f}, {16.f, 19.f}, {19.5f, 15.5f}});
            break;

        case Icon::Unlock:
            p.Rect(5.f, 9.f, 14.f, 10.f, 2.5f);
            p.Arc(12.f, 6.f, 4.f, 0.5f, 1.f);
            p.Line(8.f, 6.f, 8.f, 9.f);
            p.Dot(12.f, 13.5f, 1.3f);
            break;

        case Icon::Eye:
        case Icon::EyeOff:
            p.Path({{2.5f, 12.f}, {6.f, 7.5f}, {12.f, 5.5f}, {18.f, 7.5f}, {21.5f, 12.f}, {18.f, 16.5f},
                    {12.f, 18.5f}, {6.f, 16.5f}},
                   true);
            p.Circle(12.f, 12.f, 3.f);
            if (icon == Icon::EyeOff) p.Line(4.f, 4.f, 20.f, 20.f);
            break;

        case Icon::Bell:
            p.Path({{5.f, 17.f}, {6.5f, 15.f}, {6.5f, 10.5f}, {8.f, 7.f}, {12.f, 5.5f}, {16.f, 7.f},
                    {17.5f, 10.5f}, {17.5f, 15.f}, {19.f, 17.f}},
                   true);
            p.Arc(12.f, 18.5f, 2.f, 0.f, 0.5f);
            p.Line(12.f, 3.5f, 12.f, 5.5f);
            break;

        case Icon::Users:
            p.Circle(9.f, 8.5f, 3.25f);
            p.Arc(9.f, 20.f, 6.f, 0.5f, 1.f);
            p.Circle(16.5f, 9.f, 2.5f);
            p.Arc(16.5f, 19.5f, 5.f, 0.72f, 1.f);
            break;

        case Icon::Copy:
            p.Rect(8.f, 8.f, 12.f, 12.f, 2.f);
            p.Path({{16.f, 5.5f}, {16.f, 4.f}, {4.f, 4.f}, {4.f, 16.f}, {5.5f, 16.f}});
            break;

        case Icon::Play:
            p.Poly({{7.f, 4.5f}, {19.f, 12.f}, {7.f, 19.5f}});
            break;

        case Icon::Pause:
            p.Rect(6.5f, 5.f, 3.5f, 14.f, 1.f, true);
            p.Rect(14.f, 5.f, 3.5f, 14.f, 1.f, true);
            break;

        case Icon::Power:
            p.Arc(12.f, 13.f, 7.5f, 0.85f, 1.65f);
            p.Line(12.f, 3.5f, 12.f, 11.f);
            break;

        case Icon::Link:
            p.Capsule(5.5f, 18.5f, 11.f, 13.f, 3.f);
            p.Capsule(13.f, 11.f, 18.5f, 5.5f, 3.f);
            p.Line(9.5f, 14.5f, 14.5f, 9.5f);
            break;

        case Icon::Folder:
            p.Path({{3.5f, 6.f}, {9.f, 6.f}, {11.f, 8.f}, {20.5f, 8.f}, {20.5f, 19.f}, {3.5f, 19.f}}, true);
            break;

        case Icon::Heart:
            p.Loop(48, [](float t) {
                // The classic heart curve, squashed onto the grid.
                const float x = 16.f * std::pow(std::sin(t), 3.f);
                const float y = 13.f * std::cos(t) - 5.f * std::cos(2.f * t) - 2.f * std::cos(3.f * t) - std::cos(4.f * t);
                return ImVec2(12.f + x * 0.55f, 11.5f - y * 0.55f);
            });
            break;

        case Icon::Crosshair:
            p.Circle(12.f, 12.f, 7.5f);
            p.Line(12.f, 2.5f, 12.f, 7.f);
            p.Line(12.f, 17.f, 12.f, 21.5f);
            p.Line(2.5f, 12.f, 7.f, 12.f);
            p.Line(17.f, 12.f, 21.5f, 12.f);
            p.Dot(12.f, 12.f, 1.1f);
            break;

        case Icon::Package:
            p.Path({{12.f, 3.f}, {20.5f, 7.5f}, {20.5f, 16.5f}, {12.f, 21.f}, {3.5f, 16.5f}, {3.5f, 7.5f}}, true);
            p.Path({{3.5f, 7.5f}, {12.f, 12.f}, {20.5f, 7.5f}});
            p.Line(12.f, 12.f, 12.f, 21.f);
            p.Line(7.75f, 5.25f, 16.25f, 9.75f);
            break;

        case Icon::Map:
            p.Path({{3.5f, 6.f}, {9.f, 4.f}, {15.f, 6.f}, {20.5f, 4.f}, {20.5f, 18.f}, {15.f, 20.f}, {9.f, 18.f},
                    {3.5f, 20.f}},
                   true);
            p.Line(9.f, 4.f, 9.f, 18.f);
            p.Line(15.f, 6.f, 15.f, 20.f);
            break;

        case Icon::MapPin:
            p.Loop(40, [](float t) {
                // A drop, round at the top and pointed at the bottom.
                const float r = 6.5f;
                const float x = r * std::cos(t);
                float y = r * std::sin(t);
                if (y > 0.f) y *= 1.f + 0.9f * (1.f - std::abs(x) / r);
                return ImVec2(12.f + x, 9.5f + y);
            });
            p.Circle(12.f, 9.5f, 2.5f);
            break;

        case Icon::Globe:
            // The meridian is a lens, two arcs that meet in points at the poles. A rounded ellipse there reads as a
            // theta. Each arc has a radius of 12.3 and bows 3.4 out from the axis.
            p.Circle(12.f, 12.f, 8.5f);
            p.Loop(48, [](float t) {
                constexpr float radius = 12.3f, offset = 8.9f;
                const float half = std::asin(8.5f / radius);
                if (t < kPi) {
                    const float a = kPi - half + 2.f * half * (t / kPi);
                    return ImVec2(12.f + offset + radius * std::cos(a), 12.f + radius * std::sin(a));
                }
                const float a = -half + 2.f * half * ((t - kPi) / kPi);
                return ImVec2(12.f - offset + radius * std::cos(a), 12.f + radius * std::sin(a));
            });
            p.Line(3.5f, 12.f, 20.5f, 12.f);
            break;

        case Icon::Clock:
            p.Circle(12.f, 12.f, 8.5f);
            p.Path({{12.f, 7.f}, {12.f, 12.f}, {15.5f, 14.f}});
            break;

        case Icon::Sun:
            p.Circle(12.f, 12.f, 4.f);
            for (int i = 0; i < 8; ++i) {
                const float a = static_cast<float>(i) * kPi * 0.25f;
                p.Line(12.f + std::cos(a) * 6.75f, 12.f + std::sin(a) * 6.75f, 12.f + std::cos(a) * 9.25f,
                       12.f + std::sin(a) * 9.25f);
            }
            break;

        case Icon::Moon: {
            // A disc with a second one taken out of its upper right. The arcs meet where the two circles cross.
            const ImVec2 c(12.f, 12.f), o(15.5f, 8.5f);
            const float r = 8.5f, ro = 7.f;
            const float d = std::hypot(o.x - c.x, o.y - c.y);
            const float along = (d * d + r * r - ro * ro) / (2.f * d);
            const float half = std::sqrt(std::max(0.f, r * r - along * along));
            const float base = std::atan2(o.y - c.y, o.x - c.x);
            const float spread = std::atan2(half, along);
            const ImVec2 m1(c.x + std::cos(base + spread) * r, c.y + std::sin(base + spread) * r);
            const ImVec2 m2(c.x + std::cos(base - spread) * r, c.y + std::sin(base - spread) * r);
            const float i1 = std::atan2(m1.y - o.y, m1.x - o.x);
            float i2 = std::atan2(m2.y - o.y, m2.x - o.x);
            if (i2 > i1) i2 -= 2.f * kPi;
            p.dl->PathClear();
            p.dl->PathArcTo(p.At(c.x, c.y), r * p.unit, base + spread, base - spread + 2.f * kPi, 32);
            p.dl->PathArcTo(p.At(o.x, o.y), ro * p.unit, i2 + 2.f * kPi, i1, 24);
            p.dl->PathStroke(p.col, ImDrawFlags_Closed, p.stroke);
            break;
        }

        case Icon::Cloud:
            CloudOutline(p, 0.f);
            break;

        case Icon::Wind:
            p.Line(3.f, 9.f, 14.f, 9.f);
            p.Arc(14.f, 6.25f, 2.75f, 0.25f, 1.f);
            p.Line(3.f, 13.f, 18.f, 13.f);
            p.Arc(18.f, 15.75f, 2.75f, 0.75f, 1.5f);
            p.Line(3.f, 17.f, 9.f, 17.f);
            break;

        case Icon::Car:
            p.Path({{3.f, 16.f}, {3.f, 12.5f}, {5.5f, 11.5f}, {7.5f, 7.f}, {16.5f, 7.f}, {18.5f, 11.5f}, {21.f, 12.5f},
                    {21.f, 16.f}},
                   true);
            p.Line(5.5f, 11.5f, 18.5f, 11.5f);
            p.Circle(7.5f, 17.f, 2.f);
            p.Circle(16.5f, 17.f, 2.f);
            break;

        case Icon::Fuel:
            p.Rect(4.5f, 4.f, 9.f, 16.5f, 1.5f);
            p.Line(4.5f, 10.f, 13.5f, 10.f);
            p.Path({{13.5f, 8.f}, {17.f, 8.f}, {19.f, 10.f}, {19.f, 17.f}, {17.5f, 18.5f}, {16.f, 17.f}, {16.f, 13.f},
                    {13.5f, 13.f}});
            break;

        case Icon::Wrench: {
            // One outline round the head, down the handle and back, with the jaw cut out of the upper right.
            const ImVec2 head(15.5f, 8.5f);
            const auto at = [&](float t, float s) {
                return p.At(head.x + (t + s) * 0.7071f, head.y + (s - t) * 0.7071f);
            };
            constexpr float r = 5.75f, jaw = 2.2f, handle = 2.1f;
            const float open = std::asin(jaw / r), join = std::asin(handle / r);
            p.dl->PathClear();
            p.dl->PathLineTo(at(0.5f, jaw));
            p.dl->PathArcTo(p.At(head.x, head.y), r * p.unit, -kPi * 0.25f + open, kPi * 0.75f - join, 16);
            p.dl->PathArcTo(at(-14.f, 0.f), handle * p.unit, kPi * 0.25f, kPi * 1.25f, 10);
            p.dl->PathArcTo(p.At(head.x, head.y), r * p.unit, kPi * 0.75f + join, kPi * 1.75f - open, 16);
            p.dl->PathLineTo(at(0.5f, -jaw));
            p.dl->PathStroke(p.col, ImDrawFlags_Closed, p.stroke);
            break;
        }

        case Icon::Key:
            p.Circle(7.5f, 16.5f, 4.f);
            p.Line(10.5f, 13.5f, 19.5f, 4.5f);
            p.Line(16.5f, 7.5f, 19.f, 10.f);
            p.Line(14.f, 10.f, 16.f, 12.f);
            break;

        case Icon::Flag:
            p.Line(5.f, 21.f, 5.f, 3.5f);
            p.Path({{5.f, 4.f}, {19.f, 4.f}, {15.5f, 8.5f}, {19.f, 13.f}, {5.f, 13.f}});
            break;

        case Icon::Coin:
            p.Circle(12.f, 12.f, 8.5f);
            p.Circle(12.f, 12.f, 5.f);
            break;

        case Icon::Gift:
            p.Rect(4.f, 9.f, 16.f, 4.f, 1.f);
            p.Rect(5.5f, 13.f, 13.f, 7.5f, 1.f);
            p.Line(12.f, 9.f, 12.f, 20.5f);
            p.Path({{12.f, 9.f}, {9.f, 5.5f}, {6.75f, 6.25f}, {7.5f, 9.f}});
            p.Path({{12.f, 9.f}, {15.f, 5.5f}, {17.25f, 6.25f}, {16.5f, 9.f}});
            break;

        case Icon::Compass:
            p.Circle(12.f, 12.f, 8.5f);
            p.Poly({{15.75f, 8.25f}, {13.25f, 13.25f}, {8.25f, 15.75f}, {10.75f, 10.75f}});
            break;

        case Icon::Camera:
            p.Path({{3.5f, 8.f}, {7.5f, 8.f}, {9.f, 5.5f}, {15.f, 5.5f}, {16.5f, 8.f}, {20.5f, 8.f}, {20.5f, 19.f},
                    {3.5f, 19.f}},
                   true);
            p.Circle(12.f, 13.f, 3.75f);
            break;

        case Icon::Move:
            p.Line(12.f, 3.f, 12.f, 21.f);
            p.Line(3.f, 12.f, 21.f, 12.f);
            p.Path({{9.5f, 5.5f}, {12.f, 3.f}, {14.5f, 5.5f}});
            p.Path({{9.5f, 18.5f}, {12.f, 21.f}, {14.5f, 18.5f}});
            p.Path({{5.5f, 9.5f}, {3.f, 12.f}, {5.5f, 14.5f}});
            p.Path({{18.5f, 9.5f}, {21.f, 12.f}, {18.5f, 14.5f}});
            break;

        case Icon::Gauge:
            p.Arc(12.f, 15.f, 8.5f, 0.5f, 1.f);
            p.Line(3.5f, 15.f, 6.f, 15.f);
            p.Line(18.f, 15.f, 20.5f, 15.f);
            p.Line(12.f, 15.f, 16.f, 9.5f);
            p.Dot(12.f, 15.f, 1.5f);
            break;

        case Icon::Battery:
            p.Rect(3.f, 7.5f, 16.f, 9.f, 2.f);
            p.Rect(19.f, 10.f, 2.f, 4.f, 0.8f, true);
            p.Rect(5.f, 9.5f, 8.f, 5.f, 1.f, true);
            break;

        case Icon::Skull:
            p.Arc(12.f, 10.5f, 7.5f, 0.5f, 1.f);
            p.Path({{4.5f, 10.5f}, {4.5f, 14.f}, {8.f, 16.f}, {8.f, 20.f}, {16.f, 20.f}, {16.f, 16.f}, {19.5f, 14.f},
                    {19.5f, 10.5f}});
            p.Dot(9.f, 12.f, 1.8f);
            p.Dot(15.f, 12.f, 1.8f);
            break;

        case Icon::Bike:
            // The tank, seat and engine are one solid shape, which is what sets a motorbike apart at rail size.
            p.Circle(5.25f, 16.75f, 3.75f);
            p.Circle(18.75f, 16.75f, 3.75f);
            p.Path({{11.5f, 4.5f}, {14.75f, 4.5f}, {17.5f, 13.f}});
            p.Poly({{2.f, 7.f}, {8.5f, 8.5f}, {8.5f, 11.f}, {5.f, 10.25f}});
            p.Poly({{8.f, 8.5f}, {10.5f, 7.f}, {14.5f, 7.f}, {15.75f, 10.25f}, {13.5f, 12.f}, {8.f, 11.f}});
            p.Poly({{9.75f, 11.f}, {14.f, 11.5f}, {13.5f, 17.f}, {10.75f, 17.f}});
            p.Dot(18.f, 7.f, 1.6f);
            break;

        case Icon::Boat:
            p.Path({{3.f, 14.5f}, {21.f, 14.5f}, {18.f, 19.5f}, {6.f, 19.5f}}, true);
            p.Line(12.f, 3.5f, 12.f, 14.5f);
            p.Path({{12.f, 4.f}, {18.5f, 12.f}, {12.f, 12.f}});
            break;

        case Icon::Tent:
            p.Path({{4.f, 20.f}, {12.f, 6.f}, {20.f, 20.f}});
            p.Line(2.5f, 20.f, 21.5f, 20.f);
            p.Path({{10.f, 3.f}, {12.f, 6.f}, {14.f, 3.f}});
            p.Path({{9.f, 20.f}, {12.f, 14.f}, {15.f, 20.f}});
            break;

        case Icon::Cabin:
            p.Path({{2.5f, 11.f}, {12.f, 4.5f}, {21.5f, 11.f}}, true);
            p.Path({{4.5f, 11.f}, {4.5f, 20.f}, {19.5f, 20.f}, {19.5f, 11.f}});
            p.Path({{10.f, 20.f}, {10.f, 14.5f}, {14.f, 14.5f}, {14.f, 20.f}});
            p.Line(4.5f, 14.5f, 7.5f, 14.5f);
            p.Line(4.5f, 17.5f, 7.5f, 17.5f);
            p.Line(16.5f, 14.5f, 19.5f, 14.5f);
            p.Line(16.5f, 17.5f, 19.5f, 17.5f);
            break;

        case Icon::Bunker:
            p.Arc(12.f, 19.5f, 8.5f, 0.5f, 1.f);
            p.Line(2.f, 19.5f, 22.f, 19.5f);
            p.Path({{8.5f, 19.5f}, {8.5f, 13.5f}, {15.5f, 13.5f}, {15.5f, 19.5f}});
            p.Rect(10.5f, 15.5f, 3.f, 4.f, 0.3f, true);
            break;

        case Icon::Signpost:
            p.Path({{5.f, 5.f}, {17.f, 5.f}, {19.5f, 7.5f}, {17.f, 10.f}, {5.f, 10.f}}, true);
            p.Path({{19.f, 12.f}, {7.f, 12.f}, {4.5f, 14.5f}, {7.f, 17.f}, {19.f, 17.f}}, true);
            p.Line(12.f, 3.f, 12.f, 5.f);
            p.Line(12.f, 10.f, 12.f, 12.f);
            p.Line(12.f, 17.f, 12.f, 21.f);
            break;

        case Icon::Tree:
            p.Path({{12.f, 3.f}, {17.5f, 10.f}, {15.f, 10.f}, {19.5f, 16.5f}, {4.5f, 16.5f}, {9.f, 10.f},
                    {6.5f, 10.f}}, true);
            p.Line(12.f, 16.5f, 12.f, 21.f);
            break;

        case Icon::Hive:
            p.Path({{8.54f, 11.9f}, {11.66f, 13.7f}, {11.66f, 17.3f}, {8.54f, 19.1f}, {5.42f, 17.3f},
                    {5.42f, 13.7f}}, true);
            p.Path({{15.46f, 11.9f}, {18.58f, 13.7f}, {18.58f, 17.3f}, {15.46f, 19.1f}, {12.34f, 17.3f},
                    {12.34f, 13.7f}}, true);
            p.Path({{12.f, 5.9f}, {15.12f, 7.7f}, {15.12f, 11.3f}, {12.f, 13.1f}, {8.88f, 11.3f}, {8.88f, 7.7f}}, true);
            break;

        case Icon::Bug:
            // The head is a dome sitting on the shell.
            p.Capsule(12.f, 11.5f, 12.f, 15.5f, 4.5f);
            p.dl->PathClear();
            p.dl->PathLineTo(p.At(8.5f, 9.f));
            p.dl->PathArcTo(p.At(12.f, 9.f), 3.5f * p.unit, kPi * 1.f, kPi * 2.f, 16);
            p.dl->PathStroke(p.col, ImDrawFlags_Closed, p.stroke);
            p.Line(7.5f, 13.5f, 16.5f, 13.5f);
            p.Line(3.5f, 9.f, 7.5f, 11.f);
            p.Line(3.f, 14.5f, 7.5f, 14.5f);
            p.Line(3.5f, 20.f, 8.f, 18.f);
            p.Line(20.5f, 9.f, 16.5f, 11.f);
            p.Line(21.f, 14.5f, 16.5f, 14.5f);
            p.Line(20.5f, 20.f, 16.f, 18.f);
            p.Line(10.f, 5.5f, 8.5f, 3.5f);
            p.Line(14.f, 5.5f, 15.5f, 3.5f);
            break;

        case Icon::Paw:
            p.Dot(5.5f, 11.f, 2.f);
            p.Dot(9.5f, 6.5f, 2.f);
            p.Dot(14.5f, 6.5f, 2.f);
            p.Dot(18.5f, 11.f, 2.f);
            p.Dot(12.f, 16.f, 4.f);
            break;

        case Icon::Swords:
            // Filled blades, since two outlines crossing turn to mush at rail size.
            p.Poly({{3.5f, 3.5f}, {5.94f, 4.17f}, {14.99f, 13.22f}, {13.22f, 14.99f}, {4.17f, 5.94f}});
            p.Line(16.79f, 12.27f, 12.27f, 16.79f);
            p.Line(14.53f, 14.53f, 17.08f, 17.08f);
            p.Poly({{20.5f, 3.5f}, {19.83f, 5.94f}, {10.78f, 14.99f}, {9.01f, 13.22f}, {18.06f, 4.17f}});
            p.Line(11.73f, 16.79f, 7.21f, 12.27f);
            p.Line(9.47f, 14.53f, 6.92f, 17.08f);
            break;

        case Icon::Bullet:
            p.Path({{8.5f, 11.f}, {8.5f, 8.f}, {12.f, 3.5f}, {15.5f, 8.f}, {15.5f, 11.f}});
            p.Rect(8.5f, 11.f, 7.f, 9.5f, 0.8f);
            p.Line(7.5f, 17.f, 16.5f, 17.f);
            break;

        case Icon::Medkit:
            p.Rect(3.5f, 7.f, 17.f, 13.f, 2.f);
            p.Path({{9.f, 7.f}, {9.f, 4.5f}, {15.f, 4.5f}, {15.f, 7.f}});
            p.Line(12.f, 10.5f, 12.f, 16.5f);
            p.Line(9.f, 13.5f, 15.f, 13.5f);
            break;

        case Icon::Flask:
            p.Path({{9.5f, 3.5f}, {9.5f, 9.f}, {4.5f, 18.5f}, {5.5f, 20.5f}, {18.5f, 20.5f}, {19.5f, 18.5f},
                    {14.5f, 9.f}, {14.5f, 3.5f}});
            p.Line(8.f, 3.5f, 16.f, 3.5f);
            p.Line(7.f, 14.5f, 17.f, 14.5f);
            break;

        case Icon::Backpack:
            p.Rect(5.f, 6.5f, 14.f, 14.f, 4.f);
            p.Path({{9.5f, 6.5f}, {9.5f, 4.f}, {14.5f, 4.f}, {14.5f, 6.5f}});
            p.Path({{8.5f, 20.5f}, {8.5f, 15.f}, {15.5f, 15.f}, {15.5f, 20.5f}});
            p.Line(5.f, 12.f, 19.f, 12.f);
            break;

        case Icon::Hammer:
            // The head is a block with a claw off its back.
            p.Path({{12.03f, 4.2f}, {16.97f, 9.15f}, {14.15f, 11.97f}, {9.2f, 7.03f}}, true);
            p.Path({{16.41f, 9.71f}, {18.18f, 11.48f}, {18.18f, 14.31f}});
            p.Line(13.1f, 10.9f, 4.5f, 19.5f);
            break;

        case Icon::Paint:
            p.Capsule(19.5f, 4.5f, 15.f, 9.f, 1.5f);
            p.Path({{15.43f, 12.25f}, {13.45f, 14.23f}, {9.77f, 10.55f}, {11.75f, 8.57f}}, true);
            p.Poly({{10.97f, 16.14f}, {7.44f, 16.99f}, {7.01f, 16.56f}, {7.86f, 13.03f}, {9.77f, 10.83f},
                    {13.17f, 14.23f}});
            break;

        case Icon::Book:
            p.Path({{12.f, 6.5f}, {9.f, 5.f}, {3.5f, 5.f}, {3.5f, 18.f}, {9.f, 18.f}, {12.f, 19.5f}});
            p.Path({{12.f, 6.5f}, {15.f, 5.f}, {20.5f, 5.f}, {20.5f, 18.f}, {15.f, 18.f}, {12.f, 19.5f}});
            p.Line(12.f, 6.5f, 12.f, 19.5f);
            break;

        case Icon::Chat:
            // One outline round three corners and out to the tail.
            p.dl->PathClear();
            p.dl->PathArcTo(p.At(6.5f, 6.5f), 2.5f * p.unit, kPi * 1.f, kPi * 1.5f, 16);
            p.dl->PathArcTo(p.At(17.5f, 6.5f), 2.5f * p.unit, kPi * 1.5f, kPi * 2.f, 16);
            p.dl->PathArcTo(p.At(17.5f, 14.f), 2.5f * p.unit, kPi * 0.f, kPi * 0.5f, 16);
            p.dl->PathLineTo(p.At(10.f, 16.5f));
            p.dl->PathLineTo(p.At(5.5f, 20.f));
            p.dl->PathLineTo(p.At(5.5f, 16.2f));
            p.dl->PathArcTo(p.At(6.5f, 14.f), 2.5f * p.unit, kPi * 0.6f, kPi * 1.f, 16);
            p.dl->PathStroke(p.col, ImDrawFlags_Closed, p.stroke);
            p.Dot(8.5f, 10.5f, 1.1f);
            p.Dot(12.f, 10.5f, 1.1f);
            p.Dot(15.5f, 10.5f, 1.1f);
            break;

        case Icon::Trophy:
            p.dl->PathClear();
            p.dl->PathLineTo(p.At(7.f, 4.f));
            p.dl->PathLineTo(p.At(17.f, 4.f));
            p.dl->PathLineTo(p.At(17.f, 9.f));
            p.dl->PathArcTo(p.At(12.f, 9.f), 5.f * p.unit, kPi * 0.f, kPi * 1.f, 16);
            p.dl->PathStroke(p.col, ImDrawFlags_Closed, p.stroke);
            p.Path({{7.f, 5.5f}, {4.f, 5.5f}, {4.f, 8.f}, {7.5f, 11.f}});
            p.Path({{17.f, 5.5f}, {20.f, 5.5f}, {20.f, 8.f}, {16.5f, 11.f}});
            p.Line(12.f, 14.f, 12.f, 18.f);
            p.Line(8.f, 20.f, 16.f, 20.f);
            p.Line(9.f, 18.f, 15.f, 18.f);
            break;

        case Icon::Footsteps:
            p.Oval(7.25f, 12.f, 2.9f, 4.f);
            p.Oval(7.75f, 19.25f, 2.1f, 1.9f);
            p.Oval(16.75f, 6.75f, 2.9f, 4.f);
            p.Oval(16.25f, 14.f, 2.1f, 1.9f);
            break;

        case Icon::Handshake:
            // Two cuffs, the grip between them and the fingers under it.
            p.Poly({{1.5f, 6.5f}, {4.5f, 5.5f}, {6.f, 14.5f}, {3.f, 15.5f}});
            p.Poly({{19.5f, 5.5f}, {22.5f, 6.5f}, {21.f, 15.5f}, {18.f, 14.5f}});
            p.Path({{5.f, 7.5f}, {9.f, 7.f}, {12.f, 8.5f}, {15.f, 7.f}, {19.f, 7.5f}});
            p.Path({{12.f, 8.5f}, {9.f, 11.5f}, {11.f, 13.25f}, {13.5f, 11.5f}, {17.5f, 15.f}, {12.f, 19.5f}, {5.5f, 14.f}});
            break;

        case Icon::SkillTree:
            p.Poly({{12.f, 2.f}, {15.25f, 5.25f}, {12.f, 8.5f}, {8.75f, 5.25f}});
            p.Line(12.f, 8.f, 12.f, 16.f);
            p.Path({{5.f, 16.f}, {5.f, 12.f}, {19.f, 12.f}, {19.f, 16.f}});
            p.Circle(5.f, 18.5f, 2.25f);
            p.Circle(12.f, 18.5f, 2.25f);
            p.Circle(19.f, 18.5f, 2.25f);
            break;

        case Icon::Rank:
            p.Path({{5.f, 9.5f}, {12.f, 4.f}, {19.f, 9.5f}});
            p.Path({{5.f, 14.75f}, {12.f, 9.25f}, {19.f, 14.75f}});
            p.Path({{5.f, 20.f}, {12.f, 14.5f}, {19.f, 20.f}});
            break;

        case Icon::Medal:
            p.Path({{6.5f, 3.f}, {9.75f, 10.f}});
            p.Path({{17.5f, 3.f}, {14.25f, 10.f}});
            p.Line(6.5f, 3.f, 17.5f, 3.f);
            p.Circle(12.f, 15.25f, 5.5f);
            p.Dot(12.f, 15.25f, 2.f);
            break;

        case Icon::Infinity:
            p.Loop(64, [](float t) {
                const float s = std::sin(t), c = std::cos(t);
                const float d = 1.f + s * s;
                return ImVec2(12.f + 9.5f * c / d, 12.f + 13.5f * s * c / d);
            });
            break;

        case Icon::Chart:
            p.Path({{4.f, 3.5f}, {4.f, 20.f}, {21.f, 20.f}});
            p.Rect(7.f, 12.f, 3.f, 5.5f, 0.5f, true);
            p.Rect(12.f, 8.5f, 3.f, 9.f, 0.5f, true);
            p.Rect(17.f, 5.f, 3.f, 12.5f, 0.5f, true);
            break;

        case Icon::Hourglass:
            p.Line(5.f, 3.5f, 19.f, 3.5f);
            p.Line(5.f, 20.5f, 19.f, 20.5f);
            p.Path({{7.f, 3.5f}, {7.f, 7.f}, {12.f, 12.f}, {7.f, 17.f}, {7.f, 20.5f}});
            p.Path({{17.f, 3.5f}, {17.f, 7.f}, {12.f, 12.f}, {17.f, 17.f}, {17.f, 20.5f}});
            p.Poly({{12.f, 15.f}, {15.5f, 18.5f}, {15.5f, 20.f}, {8.5f, 20.f}, {8.5f, 18.5f}});
            break;

        case Icon::Calendar:
            p.Rect(3.5f, 5.f, 17.f, 15.5f, 2.f);
            p.Line(3.5f, 10.f, 20.5f, 10.f);
            p.Line(8.f, 2.5f, 8.f, 6.5f);
            p.Line(16.f, 2.5f, 16.f, 6.5f);
            p.Rect(13.f, 13.f, 4.5f, 4.5f, 0.5f, true);
            break;

        case Icon::Clipboard:
            p.Rect(5.f, 5.f, 14.f, 16.f, 2.f);
            p.Rect(8.5f, 2.75f, 7.f, 4.5f, 1.f, true);
            p.Line(8.5f, 11.5f, 15.5f, 11.5f);
            p.Line(8.5f, 16.f, 13.f, 16.f);
            break;

        case Icon::Envelope:
            p.Rect(3.f, 5.f, 18.f, 14.f, 2.f);
            p.Path({{4.f, 7.f}, {12.f, 13.5f}, {20.f, 7.f}});
            break;

        case Icon::Bookmark:
            p.Path({{6.f, 3.5f}, {18.f, 3.5f}, {18.f, 20.5f}, {12.f, 15.5f}, {6.f, 20.5f}}, true);
            break;

        case Icon::Pin:
            p.Line(7.5f, 3.5f, 16.5f, 3.5f);
            p.Path({{9.5f, 3.5f}, {9.5f, 9.f}, {6.f, 13.5f}, {18.f, 13.5f}, {14.5f, 9.f}, {14.5f, 3.5f}});
            p.Line(12.f, 13.5f, 12.f, 21.5f);
            break;

        case Icon::Cassette:
            p.Rect(2.5f, 4.5f, 19.f, 15.f, 2.f);
            p.Circle(7.75f, 10.5f, 2.35f);
            p.Circle(16.25f, 10.5f, 2.35f);
            p.Poly({{8.75f, 15.5f}, {15.25f, 15.5f}, {17.f, 19.f}, {7.f, 19.f}});
            break;

        case Icon::Microphone:
            p.Capsule(12.f, 6.f, 12.f, 10.5f, 3.25f);
            p.Arc(12.f, 10.5f, 7.f, 0.f, 0.5f);
            p.Line(12.f, 17.5f, 12.f, 21.f);
            p.Line(8.f, 21.f, 16.f, 21.f);
            break;

        case Icon::Radio:
            p.Rect(6.f, 8.f, 12.f, 13.f, 2.f);
            p.Line(8.5f, 2.f, 8.5f, 8.f);
            p.Rect(13.f, 5.5f, 3.f, 2.5f, 0.5f, true);
            p.Rect(9.f, 11.f, 6.f, 2.75f, 0.5f, true);
            p.Line(9.f, 17.f, 15.f, 17.f);
            break;

        case Icon::Beacon:
            p.Dot(12.f, 10.f, 2.25f);
            p.Line(12.f, 10.f, 12.f, 21.f);
            p.Arc(12.f, 10.f, 5.25f, -0.13f, 0.13f);
            p.Arc(12.f, 10.f, 5.25f, 0.37f, 0.63f);
            p.Arc(12.f, 10.f, 9.f, -0.13f, 0.13f);
            p.Arc(12.f, 10.f, 9.f, 0.37f, 0.63f);
            break;

        case Icon::Mute:
            p.Path({{3.f, 9.f}, {6.5f, 9.f}, {11.5f, 4.75f}, {11.5f, 19.25f}, {6.5f, 15.f}, {3.f, 15.f}}, true);
            p.Line(15.5f, 9.f, 21.5f, 15.f);
            p.Line(21.5f, 9.f, 15.5f, 15.f);
            break;

        case Icon::Jump:
            p.Dot(4.5f, 14.5f, 1.75f);
            p.Arc(11.25f, 13.5f, 6.75f, 0.52f, 1.f);
            p.Path({{14.5f, 10.75f}, {18.f, 14.5f}, {21.5f, 10.75f}});
            p.Line(3.f, 20.f, 21.f, 20.f);
            break;

        case Icon::Road:
            p.Path({{8.f, 3.5f}, {3.f, 20.5f}});
            p.Path({{16.f, 3.5f}, {21.f, 20.5f}});
            p.Line(12.f, 3.5f, 12.f, 6.5f);
            p.Line(12.f, 9.5f, 12.f, 13.f);
            p.Line(12.f, 16.f, 12.f, 20.5f);
            break;

        case Icon::Storm:
            CloudOutline(p, -4.f);
            p.Poly({{13.5f, 11.5f}, {13.f, 15.5f}, {16.f, 15.5f}, {10.5f, 22.5f}, {11.25f, 17.5f}, {8.5f, 17.5f}});
            p.Line(6.5f, 17.5f, 5.f, 20.5f);
            p.Line(18.5f, 17.5f, 17.f, 20.5f);
            break;

        case Icon::Campfire:
            p.Path({{12.f, 2.5f}, {16.75f, 7.5f}, {16.75f, 11.5f}, {14.25f, 14.5f}, {9.75f, 14.5f}, {7.25f, 11.5f}, {7.25f, 8.f},
                    {9.75f, 9.f}},
                   true);
            p.Line(3.5f, 17.f, 20.5f, 21.f);
            p.Line(20.5f, 17.f, 3.5f, 21.f);
            break;

        case Icon::Wolf:
            p.Path({{4.f, 3.f}, {9.f, 7.f}, {15.f, 7.f}, {20.f, 3.f}, {20.5f, 12.f}, {15.5f, 16.5f}, {14.f, 21.f}, {10.f, 21.f},
                    {8.5f, 16.5f}, {3.5f, 12.f}},
                   true);
            p.Poly({{7.f, 10.25f}, {10.5f, 12.25f}, {8.75f, 13.25f}});
            p.Poly({{17.f, 10.25f}, {15.25f, 13.25f}, {13.5f, 12.25f}});
            p.Poly({{10.f, 17.5f}, {14.f, 17.5f}, {12.f, 20.f}});
            break;

        case Icon::Horde:
            // Three behind and two in front.
            for (const ImVec2& at : {ImVec2(4.5f, 4.75f), ImVec2(12.f, 4.75f), ImVec2(19.5f, 4.75f), ImVec2(8.25f, 13.75f),
                                     ImVec2(15.75f, 13.75f)}) {
                p.Dot(at.x, at.y, 2.f);
                p.dl->PathClear();
                p.dl->PathArcTo(p.At(at.x, at.y + 6.f), 3.25f * p.unit, kPi, kPi * 2.f, 12);
                p.dl->PathFillConvex(p.col);
            }
            break;

        case Icon::Helicopter:
            p.Line(2.5f, 4.f, 17.5f, 4.f);
            p.Line(10.f, 4.f, 10.f, 8.f);
            p.Path({{7.f, 8.f}, {13.f, 8.f}, {15.f, 10.5f}, {21.5f, 10.5f}, {21.5f, 12.5f}, {15.f, 13.75f}, {13.f, 16.f},
                    {6.f, 16.f}, {3.f, 13.5f}},
                   true);
            p.Line(21.5f, 7.f, 21.5f, 12.f);
            p.Line(3.5f, 12.5f, 9.f, 12.5f);
            p.Line(9.f, 8.f, 9.f, 12.5f);
            p.Line(7.f, 16.f, 7.f, 20.f);
            p.Line(12.5f, 16.f, 12.5f, 20.f);
            p.Line(4.f, 20.f, 16.f, 20.f);
            break;

        case Icon::Crate:
            p.Rect(3.5f, 4.f, 17.f, 16.f, 1.f);
            p.Line(3.5f, 8.f, 20.5f, 8.f);
            p.Line(3.5f, 16.f, 20.5f, 16.f);
            p.Line(5.f, 8.5f, 19.f, 15.5f);
            p.Line(19.f, 8.5f, 5.f, 15.5f);
            break;

        case Icon::Toolbox:
            p.Rect(3.f, 8.5f, 18.f, 11.5f, 1.5f);
            p.Path({{8.f, 8.5f}, {8.f, 4.5f}, {16.f, 4.5f}, {16.f, 8.5f}});
            p.Line(3.f, 13.f, 21.f, 13.f);
            p.Rect(6.5f, 11.f, 3.f, 5.f, 0.5f, true);
            p.Rect(14.5f, 11.f, 3.f, 5.f, 0.5f, true);
            break;

        case Icon::Binoculars:
            // Solid barrels over open lenses, since six outlines side by side close up at rail size.
            p.Circle(6.5f, 16.f, 4.f);
            p.Circle(17.5f, 16.f, 4.f);
            p.Poly({{5.f, 3.5f}, {9.5f, 3.5f}, {10.9f, 13.75f}, {2.1f, 13.75f}});
            p.Poly({{14.5f, 3.5f}, {19.f, 3.5f}, {21.9f, 13.75f}, {13.1f, 13.75f}});
            p.Line(9.5f, 9.5f, 14.5f, 9.5f);
            break;

        case Icon::Flashlight: {
            // Along the beam and across it.
            const auto at = [](float t, float s) {
                return ImVec2(4.f + (t + s) * 0.7071f, 20.f + (s - t) * 0.7071f);
            };
            p.Path({at(0.f, -2.25f), at(8.5f, -2.25f), at(11.5f, -4.75f), at(15.f, -4.75f), at(15.f, 4.75f), at(11.5f, 4.75f),
                    at(8.5f, 2.25f), at(0.f, 2.25f)},
                   true);
            p.Path({at(11.5f, -4.5f), at(11.5f, 4.5f)});
            p.Path({at(18.f, 0.f), at(22.f, 0.f)});
            p.Path({at(18.f, -4.f), at(21.f, -5.25f)});
            p.Path({at(18.f, 4.f), at(21.f, 5.25f)});
            break;
        }

        case Icon::Pistol:
            p.Path({{2.5f, 5.5f}, {21.5f, 5.5f}, {21.5f, 10.5f}, {11.5f, 10.5f}, {9.5f, 19.5f}, {3.5f, 19.5f}, {5.5f, 10.5f},
                    {2.5f, 10.5f}},
                   true);
            p.Path({{10.75f, 14.5f}, {15.5f, 14.5f}, {15.5f, 10.5f}});
            break;

        case Icon::Silencer:
            p.Path({{2.f, 6.5f}, {12.f, 6.5f}, {12.f, 12.f}, {9.5f, 12.f}, {7.75f, 19.f}, {2.75f, 19.f}, {4.25f, 12.f},
                    {2.f, 12.f}},
                   true);
            p.Rect(12.5f, 7.f, 10.f, 4.5f, 1.f, true);
            break;

        case Icon::Rifle:
            // Filled like the crossed swords, since an outline this thin closes up at rail size.
            p.Poly({{1.5f, 9.f}, {6.5f, 8.5f}, {6.5f, 12.f}, {1.5f, 14.5f}});
            p.Rect(6.f, 8.f, 10.f, 4.f, 0.5f, true);
            p.Line(15.5f, 9.75f, 22.5f, 9.75f);
            p.Line(20.5f, 7.5f, 20.5f, 9.75f);
            p.Line(8.f, 5.5f, 13.f, 5.5f);
            p.Line(10.5f, 5.5f, 10.5f, 8.f);
            p.Poly({{6.5f, 11.5f}, {9.25f, 11.5f}, {8.f, 17.f}, {5.25f, 17.f}});
            p.Poly({{11.25f, 11.5f}, {14.5f, 11.5f}, {16.25f, 18.5f}, {13.f, 18.5f}});
            break;

        case Icon::Magazine:
            p.Path({{7.f, 8.5f}, {14.5f, 8.5f}, {15.f, 14.f}, {17.5f, 21.f}, {10.f, 21.f}, {7.5f, 15.f}}, true);
            p.Poly({{7.f, 2.f}, {12.5f, 2.f}, {15.75f, 3.75f}, {12.5f, 5.5f}, {7.f, 5.5f}});
            p.Line(7.5f, 14.f, 15.f, 14.f);
            break;

        case Icon::Molotov:
            p.Path({{10.f, 9.f}, {10.f, 11.5f}, {7.f, 14.f}, {7.f, 21.f}, {17.f, 21.f}, {17.f, 14.f}, {14.f, 11.5f},
                    {14.f, 9.f}},
                   true);
            p.Line(7.f, 17.f, 17.f, 17.f);
            p.Poly({{12.75f, 1.f}, {15.25f, 4.f}, {14.f, 6.5f}, {10.f, 6.5f}, {8.75f, 4.f}});
            break;

        case Icon::Trap:
            // Two jaws on a hinge at each side, with the teeth of one between the teeth of the other.
            p.Arc(12.f, 12.f, 8.5f, 0.54f, 0.96f);
            p.Arc(12.f, 12.f, 8.5f, 0.04f, 0.46f);
            p.Poly({{5.5f, 6.25f}, {9.5f, 4.f}, {7.5f, 11.25f}});
            p.Poly({{10.f, 4.f}, {14.f, 4.f}, {12.f, 11.25f}});
            p.Poly({{14.5f, 4.f}, {18.5f, 6.25f}, {16.5f, 11.25f}});
            p.Poly({{9.75f, 12.75f}, {11.75f, 20.f}, {7.75f, 19.25f}});
            p.Poly({{14.25f, 12.75f}, {16.25f, 19.25f}, {12.25f, 20.f}});
            p.Dot(3.f, 12.f, 1.75f);
            p.Dot(21.f, 12.f, 1.75f);
            break;

        case Icon::Syringe: {
            // Along the needle and across it.
            const auto at = [](float t, float s) {
                return ImVec2(2.5f + (t + s) * 0.7071f, 21.5f + (s - t) * 0.7071f);
            };
            p.Path({at(0.f, 0.f), at(7.f, 0.f)});
            p.Path({at(7.f, -3.f), at(18.f, -3.f), at(18.f, 3.f), at(7.f, 3.f)}, true);
            p.Path({at(18.f, 0.f), at(23.5f, 0.f)});
            p.Path({at(23.5f, -3.f), at(23.5f, 3.f)});
            p.Poly({at(7.f, -2.5f), at(13.f, -2.5f), at(13.f, 2.5f), at(7.f, 2.5f)});
            break;
        }

        case Icon::Engine:
            p.Path({{6.5f, 9.f}, {14.f, 9.f}, {17.f, 12.f}, {17.f, 19.f}, {9.5f, 19.f}, {6.5f, 16.5f}}, true);
            p.Line(7.5f, 5.f, 14.5f, 5.f);
            p.Line(11.f, 5.f, 11.f, 9.f);
            p.Line(2.5f, 9.5f, 2.5f, 16.f);
            p.Line(2.5f, 12.75f, 6.5f, 12.75f);
            p.Line(21.5f, 11.5f, 21.5f, 19.f);
            p.Line(17.f, 15.25f, 21.5f, 15.25f);
            break;

        case Icon::Exhaust:
            p.Path({{3.f, 3.f}, {3.f, 15.5f}, {6.f, 15.5f}});
            p.Rect(6.f, 11.5f, 11.f, 8.f, 1.5f);
            p.Line(10.f, 11.5f, 10.f, 19.5f);
            p.Line(17.f, 15.5f, 21.5f, 15.5f);
            p.Dot(20.f, 11.f, 1.5f);
            p.Dot(16.75f, 7.75f, 1.75f);
            p.Dot(20.25f, 4.75f, 2.1f);
            break;

        case Icon::FuelTank:
            p.dl->PathClear();
            p.dl->PathLineTo(p.At(2.f, 15.5f));
            p.dl->PathBezierCubicCurveTo(p.At(7.f, 14.f), p.At(9.f, 7.5f), p.At(15.f, 7.5f), 16);
            p.dl->PathBezierCubicCurveTo(p.At(19.f, 7.5f), p.At(21.5f, 10.f), p.At(21.5f, 13.f), 12);
            p.dl->PathBezierCubicCurveTo(p.At(21.5f, 16.5f), p.At(19.5f, 19.f), p.At(16.f, 19.f), 12);
            p.dl->PathBezierCubicCurveTo(p.At(11.f, 19.f), p.At(8.f, 16.5f), p.At(2.f, 15.5f), 16);
            p.dl->PathStroke(p.col, 0, p.stroke);
            p.Rect(12.5f, 3.75f, 5.f, 2.5f, 0.75f, true);
            p.Poly({{15.5f, 9.75f}, {17.75f, 13.25f}, {17.f, 15.75f}, {14.f, 15.75f}, {13.25f, 13.25f}});
            break;

        case Icon::Frame:
            p.Path({{16.75f, 6.f}, {7.5f, 8.f}, {10.f, 18.5f}, {16.f, 18.5f}, {18.5f, 10.5f}});
            p.Path({{15.75f, 2.5f}, {19.5f, 13.f}});
            p.Path({{8.5f, 12.f}, {4.75f, 17.f}});
            p.Path({{10.f, 18.5f}, {5.5f, 18.5f}});
            p.Dot(4.f, 18.5f, 2.25f);
            break;

        case Icon::Tyre:
            p.Circle(12.f, 12.f, 8.6f);
            p.Circle(12.f, 12.f, 7.5f);
            for (int i = 0; i < 5; ++i) {
                const float a = -kPi * 0.5f + static_cast<float>(i) * kPi * 0.4f;
                p.Line(12.f, 12.f, 12.f + std::cos(a) * 7.f, 12.f + std::sin(a) * 7.f);
            }
            p.Dot(12.f, 12.f, 2.f);
            break;

        case Icon::Suspension:
            p.Circle(12.f, 3.25f, 1.6f);
            p.Circle(12.f, 20.75f, 1.6f);
            p.Line(6.5f, 6.f, 17.5f, 6.f);
            p.Line(7.f, 11.f, 17.f, 8.75f);
            p.Line(7.f, 15.25f, 17.f, 13.f);
            p.Line(6.5f, 18.f, 17.5f, 18.f);
            break;

        case Icon::Nitrous:
            p.Rect(6.5f, 8.f, 11.f, 13.5f, 4.f);
            p.Line(12.f, 3.f, 12.f, 8.f);
            p.Line(8.5f, 3.f, 15.5f, 3.f);
            p.Poly({{13.25f, 10.5f}, {12.5f, 14.f}, {15.f, 14.f}, {11.f, 19.f}, {11.5f, 15.5f}, {9.f, 15.5f}});
            break;

        case Icon::Saddlebag:
            p.Path({{6.f, 8.f}, {6.f, 4.f}, {18.f, 4.f}, {18.f, 8.f}});
            for (const float x : {2.5f, 13.5f}) {
                p.Rect(x, 8.f, 8.f, 12.f, 2.f);
                p.Line(x, 12.f, x + 8.f, 12.f);
                p.Rect(x + 2.75f, 11.5f, 2.5f, 4.5f, 0.5f, true);
            }
            break;

        case Icon::Headlight:
            p.dl->PathClear();
            p.dl->PathArcTo(p.At(10.5f, 12.f), 7.5f * p.unit, kPi * 0.5f, kPi * 1.5f, 24);
            p.dl->PathStroke(p.col, ImDrawFlags_Closed, p.stroke);
            p.Line(14.5f, 6.f, 21.5f, 5.f);
            p.Line(14.5f, 12.f, 21.5f, 12.f);
            p.Line(14.5f, 18.f, 21.5f, 19.f);
            break;

        case Icon::Handlebars:
            p.Path({{2.f, 9.5f}, {6.f, 9.5f}, {8.5f, 4.5f}, {15.5f, 4.5f}, {18.f, 9.5f}, {22.f, 9.5f}});
            p.Rect(1.f, 7.75f, 5.f, 3.5f, 1.f, true);
            p.Rect(18.f, 7.75f, 5.f, 3.5f, 1.f, true);
            p.Line(12.f, 4.5f, 12.f, 9.f);
            p.Circle(12.f, 14.f, 5.f);
            p.Dot(12.f, 14.f, 1.75f);
            break;

        case Icon::Jerrycan:
            p.Path({{4.5f, 7.f}, {13.5f, 7.f}, {19.5f, 11.5f}, {19.5f, 21.f}, {4.5f, 21.f}}, true);
            p.Path({{6.f, 7.f}, {6.f, 3.f}, {12.f, 3.f}, {12.f, 7.f}});
            p.Path({{17.f, 8.5f}, {19.5f, 5.5f}});
            p.Line(8.f, 11.f, 16.f, 17.5f);
            p.Line(16.f, 11.f, 8.f, 17.5f);
            break;

        case Icon::SprayCan:
            p.Path({{5.f, 21.f}, {5.f, 12.f}, {7.5f, 9.f}, {12.5f, 9.f}, {15.f, 12.f}, {15.f, 21.f}}, true);
            p.Line(5.f, 13.5f, 15.f, 13.5f);
            p.Rect(8.f, 4.f, 4.f, 4.5f, 0.5f, true);
            p.Dot(15.5f, 5.5f, 1.2f);
            p.Dot(19.f, 3.5f, 1.2f);
            p.Dot(19.f, 7.5f, 1.2f);
            break;

        case Icon::Decal:
            p.Path({{4.f, 4.f}, {20.f, 4.f}, {20.f, 13.5f}, {13.5f, 20.f}, {4.f, 20.f}}, true);
            p.Path({{20.f, 13.5f}, {13.5f, 13.5f}, {13.5f, 20.f}});
            Sparkle(p, 9.75f, 9.75f, 4.f);
            break;

        case Icon::Keyboard:
            p.Rect(2.5f, 6.f, 19.f, 12.f, 2.f);
            for (const float x : {6.f, 9.5f, 13.f, 16.5f}) p.Dot(x, 9.5f, 0.9f);
            p.Line(8.f, 14.f, 16.f, 14.f);
            break;

        case Icon::Monitor:
            p.Rect(3.f, 4.f, 18.f, 12.5f, 2.f);
            p.Line(12.f, 16.5f, 12.f, 20.f);
            p.Line(8.f, 20.f, 16.f, 20.f);
            break;

        case Icon::Gamepad:
            p.Path({{7.f, 7.f}, {17.f, 7.f}, {20.5f, 9.f}, {21.5f, 15.5f}, {19.5f, 18.f}, {16.5f, 17.f}, {15.f, 15.f},
                    {9.f, 15.f}, {7.5f, 17.f}, {4.5f, 18.f}, {2.5f, 15.5f}, {3.5f, 9.f}},
                   true);
            p.Line(6.5f, 11.f, 9.5f, 11.f);
            p.Line(8.f, 9.5f, 8.f, 12.5f);
            p.Dot(15.5f, 10.f, 1.f);
            p.Dot(17.5f, 12.f, 1.f);
            break;

        case Icon::Mouse:
            p.Rect(6.5f, 3.f, 11.f, 18.f, 5.5f);
            p.Line(12.f, 6.5f, 12.f, 10.f);
            break;
        default:
            break;
    }
}

}  // namespace


namespace {

constexpr IconName kNames[] = {
    {"home", Icon::Home, "Navigation"},
    {"sparkles", Icon::Sparkles, "Navigation"},
    {"sliders", Icon::Sliders, "Navigation"},
    {"cog", Icon::Cog, "Navigation"},
    {"image", Icon::Gallery, "Navigation"},
    {"terminal", Icon::Terminal, "Navigation"},
    {"activity", Icon::Pulse, "Navigation"},
    {"grid", Icon::Grid, "Navigation"},
    {"list", Icon::List, "Navigation"},
    {"menu", Icon::Menu, "Navigation"},
    {"x", Icon::Close, "Chrome"},
    {"minus", Icon::Minus, "Chrome"},
    {"plus", Icon::Plus, "Chrome"},
    {"search", Icon::Search, "Chrome"},
    {"chevron-up", Icon::ChevronUp, "Chrome"},
    {"chevron-down", Icon::ChevronDown, "Chrome"},
    {"chevron-left", Icon::ChevronLeft, "Chrome"},
    {"chevron-right", Icon::ChevronRight, "Chrome"},
    {"arrow-left", Icon::ArrowLeft, "Chrome"},
    {"arrow-right", Icon::ArrowRight, "Chrome"},
    {"arrow-up", Icon::ArrowUp, "Chrome"},
    {"arrow-down", Icon::ArrowDown, "Chrome"},
    {"check", Icon::Check, "Chrome"},
    {"filter", Icon::Filter, "Chrome"},
    {"sort", Icon::Sort, "Chrome"},
    {"info", Icon::Info, "Status"},
    {"check-circle", Icon::CheckCircle, "Status"},
    {"warning", Icon::Warning, "Status"},
    {"x-circle", Icon::XCircle, "Status"},
    {"shield", Icon::Shield, "Status"},
    {"lock", Icon::Lock, "Status"},
    {"unlock", Icon::Unlock, "Status"},
    {"eye", Icon::Eye, "Status"},
    {"eye-off", Icon::EyeOff, "Status"},
    {"bell", Icon::Bell, "Status"},
    {"user", Icon::User, "Actions"},
    {"users", Icon::Users, "Actions"},
    {"log-out", Icon::SignOut, "Actions"},
    {"refresh", Icon::Refresh, "Actions"},
    {"save", Icon::Save, "Actions"},
    {"download", Icon::Download, "Actions"},
    {"pencil", Icon::Pencil, "Actions"},
    {"trash", Icon::Trash, "Actions"},
    {"copy", Icon::Copy, "Actions"},
    {"play", Icon::Play, "Actions"},
    {"pause", Icon::Pause, "Actions"},
    {"power", Icon::Power, "Actions"},
    {"link", Icon::Link, "Actions"},
    {"folder", Icon::Folder, "Actions"},
    {"bolt", Icon::Bolt, "Game"},
    {"star", Icon::Star, "Game"},
    {"flame", Icon::Flame, "Game"},
    {"heart", Icon::Heart, "Game"},
    {"crosshair", Icon::Crosshair, "Game"},
    {"package", Icon::Package, "Game"},
    {"map", Icon::Map, "Game"},
    {"map-pin", Icon::MapPin, "Game"},
    {"globe", Icon::Globe, "Game"},
    {"clock", Icon::Clock, "Game"},
    {"sun", Icon::Sun, "Game"},
    {"moon", Icon::Moon, "Game"},
    {"cloud", Icon::Cloud, "Game"},
    {"wind", Icon::Wind, "Game"},
    {"car", Icon::Car, "Game"},
    {"fuel", Icon::Fuel, "Game"},
    {"wrench", Icon::Wrench, "Game"},
    {"key", Icon::Key, "Game"},
    {"flag", Icon::Flag, "Game"},
    {"coin", Icon::Coin, "Game"},
    {"gift", Icon::Gift, "Game"},
    {"compass", Icon::Compass, "Game"},
    {"camera", Icon::Camera, "Game"},
    {"move", Icon::Move, "Game"},
    {"gauge", Icon::Gauge, "Game"},
    {"battery", Icon::Battery, "Game"},
    {"skull", Icon::Skull, "Game"},
    {"bike", Icon::Bike, "Game"},
    {"boat", Icon::Boat, "Game"},
    {"tent", Icon::Tent, "Game"},
    {"cabin", Icon::Cabin, "Game"},
    {"bunker", Icon::Bunker, "Game"},
    {"signpost", Icon::Signpost, "Game"},
    {"tree", Icon::Tree, "Game"},
    {"hive", Icon::Hive, "Game"},
    {"bug", Icon::Bug, "Game"},
    {"paw", Icon::Paw, "Game"},
    {"swords", Icon::Swords, "Game"},
    {"bullet", Icon::Bullet, "Game"},
    {"medkit", Icon::Medkit, "Game"},
    {"flask", Icon::Flask, "Game"},
    {"backpack", Icon::Backpack, "Game"},
    {"hammer", Icon::Hammer, "Game"},
    {"paint", Icon::Paint, "Game"},
    {"book", Icon::Book, "Game"},
    {"chat", Icon::Chat, "Game"},
    {"trophy", Icon::Trophy, "Game"},
    {"footsteps", Icon::Footsteps, "Game"},
    {"handshake", Icon::Handshake, "Game"},
    {"skill-tree", Icon::SkillTree, "Game"},
    {"rank", Icon::Rank, "Game"},
    {"medal", Icon::Medal, "Game"},
    {"infinity", Icon::Infinity, "Game"},
    {"chart", Icon::Chart, "Game"},
    {"hourglass", Icon::Hourglass, "Game"},
    {"calendar", Icon::Calendar, "Game"},
    {"clipboard", Icon::Clipboard, "Game"},
    {"envelope", Icon::Envelope, "Game"},
    {"bookmark", Icon::Bookmark, "Game"},
    {"pin", Icon::Pin, "Game"},
    {"cassette", Icon::Cassette, "Game"},
    {"microphone", Icon::Microphone, "Game"},
    {"radio", Icon::Radio, "Game"},
    {"beacon", Icon::Beacon, "Game"},
    {"mute", Icon::Mute, "Game"},
    {"jump", Icon::Jump, "Game"},
    {"road", Icon::Road, "Game"},
    {"storm", Icon::Storm, "Game"},
    {"campfire", Icon::Campfire, "Game"},
    {"wolf", Icon::Wolf, "Game"},
    {"horde", Icon::Horde, "Game"},
    {"helicopter", Icon::Helicopter, "Game"},
    {"crate", Icon::Crate, "Game"},
    {"toolbox", Icon::Toolbox, "Game"},
    {"binoculars", Icon::Binoculars, "Game"},
    {"flashlight", Icon::Flashlight, "Game"},
    {"pistol", Icon::Pistol, "Game"},
    {"silencer", Icon::Silencer, "Game"},
    {"rifle", Icon::Rifle, "Game"},
    {"magazine", Icon::Magazine, "Game"},
    {"molotov", Icon::Molotov, "Game"},
    {"trap", Icon::Trap, "Game"},
    {"syringe", Icon::Syringe, "Game"},
    {"engine", Icon::Engine, "Game"},
    {"exhaust", Icon::Exhaust, "Game"},
    {"fuel-tank", Icon::FuelTank, "Game"},
    {"frame", Icon::Frame, "Game"},
    {"tyre", Icon::Tyre, "Game"},
    {"suspension", Icon::Suspension, "Game"},
    {"nitrous", Icon::Nitrous, "Game"},
    {"saddlebag", Icon::Saddlebag, "Game"},
    {"headlight", Icon::Headlight, "Game"},
    {"handlebars", Icon::Handlebars, "Game"},
    {"jerrycan", Icon::Jerrycan, "Game"},
    {"spray-can", Icon::SprayCan, "Game"},
    {"decal", Icon::Decal, "Game"},
    {"keyboard", Icon::Keyboard, "Devices"},
    {"monitor", Icon::Monitor, "Devices"},
    {"gamepad", Icon::Gamepad, "Devices"},
    {"mouse", Icon::Mouse, "Devices"},
};
static_assert(std::size(kNames) == static_cast<size_t>(Icon::_Count) - 1, "every glyph needs a name");

// Other names people reach for, so a mod doesn't have to guess.
constexpr std::pair<std::string_view, Icon> kAliases[] = {
    {"zap", Icon::Bolt},        {"settings", Icon::Cog},     {"gear", Icon::Cog},        {"gallery", Icon::Gallery},
    {"pulse", Icon::Pulse},     {"box", Icon::Package},      {"close", Icon::Close},     {"edit", Icon::Pencil},
    {"delete", Icon::Trash},    {"target", Icon::Crosshair}, {"location", Icon::MapPin}, {"vehicle", Icon::Car},
    {"money", Icon::Coin},      {"time", Icon::Clock},       {"weather", Icon::Cloud},   {"sign-out", Icon::SignOut},
    {"alert", Icon::Warning},   {"triangle-alert", Icon::Warning}, {"rotate-ccw", Icon::Refresh},
    {"controller", Icon::Gamepad}, {"motorcycle", Icon::Bike}, {"hut", Icon::Cabin},
    {"nest", Icon::Hive},       {"ammo", Icon::Bullet},      {"brush", Icon::Paint},     {"message", Icon::Chat},
    {"suppressor", Icon::Silencer}, {"clip", Icon::Magazine}, {"tire", Icon::Tyre},      {"wheel", Icon::Tyre},
    {"nitro", Icon::Nitrous},   {"shock", Icon::Suspension}, {"sticker", Icon::Decal},   {"mail", Icon::Envelope},
    {"trust", Icon::Handshake}, {"walkie-talkie", Icon::Radio}, {"chopper", Icon::Helicopter}, {"injector", Icon::Syringe},
};

}  // namespace

std::span<const IconName> IconNames() { return kNames; }

Icon IconNamed(std::string_view name) {
    for (const IconName& each : kNames)
        if (each.name == name) return each.icon;
    for (const auto& [alias, icon] : kAliases)
        if (alias == name) return icon;
    return Icon::None;
}

void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 pos, float size, ImU32 col, float weight) {
    if (!dl || icon == Icon::None || size <= 0.f) return;

    Pen p;
    p.dl = dl;
    p.origin = pos;
    p.unit = size / kGrid;
    p.col = col;

    // Never below a pixel, or the stroke draws as a faint smear.
    p.stroke = std::max(1.f, size * 0.083f * weight);

    Body(icon, p);
}

void DrawIconCentred(ImDrawList* dl, Icon icon, ImVec2 centre, float size, ImU32 col,
                     float weight) {
    DrawIcon(dl, icon, ImVec2(centre.x - size * 0.5f, centre.y - size * 0.5f), size, col, weight);
}

void DrawIconRef(ImDrawList* dl, const IconRef& ref, ImVec2 centre, float size, ImU32 col,
                 float weight) {
    if (!dl || ref.Empty() || size <= 0.f) return;

    // The mod's art first, then the glyph.
    if (ref.game && xt::ui::icons::Has(ref.game)) {
        xt::ui::icons::Draw(ref.game, centre, size, col, 0.0f, dl);
        return;
    }

    // The drawn glyph as the last resort.
    if (ref.fallback != Icon::None) DrawIconCentred(dl, ref.fallback, centre, size, col, weight);
}

void DrawBrandMark(ImDrawList* dl, ImVec2 centre, float size, ImU32 from, ImU32 to) {
    if (!dl || size <= 0.f) return;

    // T ? M, for "That <Game> Mod". The game is the question mark, since it's the part that changes.
    const float u = size / kGrid;
    const auto at = [&](float x, float y) {
        return ImVec2(centre.x + (x - 12.f) * u, centre.y + (y - 12.f) * u);
    };
    // Every corner gets a dot, not just the ends. ImGui mitres its joins, and they spike on the M's sharp turns.
    const auto stroke = [&](std::initializer_list<ImVec2> pts, float width) {
        const float w = width * u;
        const ImVec2* prev = nullptr;
        for (const ImVec2& p : pts) {
            if (prev) dl->AddLine(at(prev->x, prev->y), at(p.x, p.y), from, w);
            dl->AddCircleFilled(at(p.x, p.y), w * 0.5f, from, 0);
            prev = &p;
        }
    };
    const int first = dl->VtxBuffer.Size;

    const float hook = 2.6f * u;
    dl->PathClear();
    dl->PathArcTo(at(13.9f, 6.9f), 4.1f * u, kPi, 2.f * kPi, 0);
    dl->PathBezierCubicCurveTo(at(18.f, 10.8f), at(11.f, 9.8f), at(11.f, 14.f), 0);
    dl->PathStroke(from, 0, hook);
    dl->AddCircleFilled(at(9.8f, 6.9f), hook * 0.5f, from, 0);
    dl->AddCircleFilled(at(11.f, 14.f), hook * 0.5f, from, 0);
    dl->AddCircleFilled(at(11.f, 20.5f), 2.f * u, from, 0);

    stroke({{2.5f, 2.5f}, {6.5f, 2.5f}}, 2.f);
    stroke({{4.5f, 2.5f}, {4.5f, 11.5f}}, 2.f);
    stroke({{16.5f, 21.5f}, {16.5f, 14.5f}, {19.f, 18.f}, {21.5f, 14.5f}, {21.5f, 21.5f}}, 2.f);

    GradientPaint(dl, first, at(12.f, 0.f), at(12.f, 24.f), from, to);
}

}  // namespace xt::novus
