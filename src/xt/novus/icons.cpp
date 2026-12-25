// The glyph bodies, the name table and the mark.

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "xt/novus/color.h"
#include "xt/novus/icons.h"
#include "xt/novus/mesh.h"
#include "xt/novus/stroke.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus {
namespace {

constexpr float kGrid = 24.f;
constexpr float kTurn = 6.28318531f;

using stroke::Cap;
using stroke::End;

// A corner of a path. `r` rounds it off.
struct Pt {
    float x, y, r = 0.f;
};

// A pen over a 24x24 grid mapped into the caller's box. Icon bodies are written in grid units, so
// none of them carry a scale factor. Angles are in turns, clockwise from three o'clock.
struct Pen {
    ImDrawList* dl;
    ImVec2 origin;
    float unit;     // pixels per grid unit
    ImU32 col;
    float stroke;   // pixels
    // Where the grid's x axis points, for a glyph drawn straight and then tilted about the middle.
    ImVec2 axis{1.f, 0.f};
    bool flipped = false;

    [[nodiscard]] ImVec2 At(float x, float y) const noexcept {
        const float dx = flipped ? 12.f - x : x - 12.f, dy = y - 12.f;
        return ImVec2(origin.x + (12.f + dx * axis.x - dy * axis.y) * unit,
                      origin.y + (12.f + dx * axis.y + dy * axis.x) * unit);
    }

    [[nodiscard]] Pen Tilted(float turns) const {
        Pen p = *this;
        p.axis = ImVec2(std::cos(turns * kTurn), std::sin(turns * kTurn));
        return p;
    }

    // The other half of a pair, left for right.
    [[nodiscard]] Pen Flipped() const {
        Pen p = *this;
        p.flipped = !flipped;
        return p;
    }

    // For touches inside the outline that only have room when the glyph is big, like on a 4K screen.
    [[nodiscard]] bool Fine(float from = 27.f) const { return unit * kGrid >= from; }
    [[nodiscard]] Pen Thin() const {
        Pen p = *this;
        p.stroke = std::max(1.f, stroke * 0.65f);
        return p;
    }

    [[nodiscard]] float Half() const { return stroke * 0.5f / unit; }

    void To(float x, float y) const { dl->PathLineTo(At(x, y)); }

    void Move(float x, float y) const {
        dl->PathClear();
        To(x, y);
    }

    void Curve(float x1, float y1, float x2, float y2, float x, float y) const {
        dl->PathBezierCubicCurveTo(At(x1, y1), At(x2, y2), At(x, y), std::min(6 + static_cast<int>(unit * 2.f), 16));
    }

    void ArcTo(float cx, float cy, float r, float from, float to) const { ArcTo(cx, cy, r, r, from, to); }

    void ArcTo(float cx, float cy, float rx, float ry, float from, float to) const {
        const int steps = stroke::Steps(std::max(rx, ry) * unit + stroke * 0.5f, (to - from) * kTurn);
        for (int i = 0; i <= steps; ++i) {
            const float a = (from + (to - from) * static_cast<float>(i) / static_cast<float>(steps)) * kTurn;
            To(cx + std::cos(a) * rx, cy + std::sin(a) * ry);
        }
    }

    void Stroke(End start = {}, End end = {}) const {
        for (End* each : {&start, &end}) {
            for (ImVec2* way : {&each->along, &each->other}) {
                const float x = flipped ? -way->x : way->x, y = way->y;
                *way = ImVec2(x * axis.x - y * axis.y, x * axis.y + y * axis.x);
            }
        }
        xt::novus::stroke::Line(dl, col, stroke, false, start, end);
    }
    void Close() const { xt::novus::stroke::Line(dl, col, stroke, true); }
    void Fill() const { xt::novus::stroke::Fill(dl, col); }

    // A corner tighter than half the line folds over on its inside, so `least` leaves those to the line's round join.
    void Trace(const Pt* pts, int count, bool closed, float least = 0.f) const {
        dl->PathClear();
        for (int i = 0; i < count; ++i) {
            const Pt& p = pts[i];
            if (p.r <= least || (!closed && (i == 0 || i == count - 1))) {
                To(p.x, p.y);
                continue;
            }
            const Pt& a = pts[(i + count - 1) % count];
            const Pt& b = pts[(i + 1) % count];
            const float la = std::hypot(a.x - p.x, a.y - p.y), lb = std::hypot(b.x - p.x, b.y - p.y);
            const ImVec2 u((a.x - p.x) / la, (a.y - p.y) / la), v((b.x - p.x) / lb, (b.y - p.y) / lb);
            const float turn = std::acos(std::clamp(-(u.x * v.x + u.y * v.y), -1.f, 1.f));
            // A corner never takes more than half of a line the next corner needs too.
            const float reach = std::min({p.r * std::tan(turn * 0.5f), la * (a.r > least ? 0.5f : 1.f), lb * (b.r > least ? 0.5f : 1.f)});
            const float r = reach / std::max(std::tan(turn * 0.5f), 1e-4f);
            const float pull = reach - r * 4.f / 3.f * std::tan(turn * 0.25f);
            To(p.x + u.x * reach, p.y + u.y * reach);
            dl->PathBezierCubicCurveTo(At(p.x + u.x * pull, p.y + u.y * pull), At(p.x + v.x * pull, p.y + v.y * pull),
                                       At(p.x + v.x * reach, p.y + v.y * reach),
                                       stroke::Steps(r * unit + stroke * 0.5f, turn));
        }
    }

    void Path(std::initializer_list<Pt> pts, End start = {}, End end = {}) const {
        Trace(pts.begin(), static_cast<int>(pts.size()), false, Half());
        Stroke(start, end);
    }
    void Shape(std::initializer_list<Pt> pts) const {
        Trace(pts.begin(), static_cast<int>(pts.size()), true, Half());
        Close();
    }
    void Solid(std::initializer_list<Pt> pts) const {
        Trace(pts.begin(), static_cast<int>(pts.size()), true);
        Fill();
    }

    void Line(float x1, float y1, float x2, float y2, End start = {}, End end = {}) const {
        Path({{x1, y1}, {x2, y2}}, start, end);
    }
    void Rect(float x, float y, float w, float h, float r) const {
        Shape({{x, y, r}, {x + w, y, r}, {x + w, y + h, r}, {x, y + h, r}});
    }
    void Block(float x, float y, float w, float h, float r) const {
        Solid({{x, y, r}, {x + w, y, r}, {x + w, y + h, r}, {x, y + h, r}});
    }
    void Arc(float cx, float cy, float r, float from, float to, End start = {}, End end = {}) const {
        dl->PathClear();
        ArcTo(cx, cy, r, from, to);
        Stroke(start, end);
    }
    void Circle(float cx, float cy, float r) const {
        dl->PathClear();
        ArcTo(cx, cy, r, 0.f, 1.f);
        Close();
    }
    void Dot(float cx, float cy, float r) const { dl->AddCircleFilled(At(cx, cy), r * unit, col, 0); }
    // `turns` leans it over.
    void Oval(float cx, float cy, float rx, float ry, float turns = 0.f) const {
        const float c = std::cos(turns * kTurn), s = std::sin(turns * kTurn);
        const int steps = stroke::Steps(std::max(rx, ry) * unit, kTurn);
        dl->PathClear();
        for (int i = 0; i < steps; ++i) {
            const float a = static_cast<float>(i) / static_cast<float>(steps) * kTurn;
            const float x = std::cos(a) * rx, y = std::sin(a) * ry;
            To(cx + x * c - y * s, cy + x * s + y * c);
        }
        Fill();
    }

    // One bar whole and the other in two, so the middle isn't drawn twice. `x` and `y` are where the first one ends.
    void Cross(float cx, float cy, float x, float y) const {
        Line(cx - x, cy - y, cx + x, cy + y);
        Line(cx + y, cy - x, cx, cy, Cap::Round, Cap::Join);
        Line(cx, cy, cx - y, cy + x, Cap::Join, Cap::Round);
    }

    // The two strokes of an arrow's head, with its tip at x, y. The shaft goes into it with Cap::Point.
    void Head(float x, float y, float dx, float dy, float size) const {
        Path({{x - (dx - dy) * size, y - (dy + dx) * size}, {x, y}, {x - (dx + dy) * size, y - (dy - dx) * size}});
    }
    void Arrow(float x1, float y1, float x2, float y2, float size) const {
        const float length = std::hypot(x2 - x1, y2 - y1);
        Head(x2, y2, (x2 - x1) / length, (y2 - y1) / length, size);
        Line(x1, y1, x2, y2, Cap::Round, Cap::Point);
    }
};

void Star(const Pen& p, float cx, float cy, float r) {
    // Its points are thinner than a pixel.
    if (r * p.unit < 3.f) {
        p.Dot(cx, cy, r * 0.7f);
        return;
    }
    Pt pts[10];
    for (int i = 0; i < 10; ++i) {
        const float a = (static_cast<float>(i) * 0.1f - 0.25f) * kTurn;
        const float to = i % 2 == 0 ? r : r * 0.46f;
        pts[i] = {cx + std::cos(a) * to, cy + std::sin(a) * to, i % 2 == 0 ? r * 0.08f : 0.f};
    }
    p.Trace(pts, 10, true);
    p.Fill();
}

// A four-pointed sparkle with hollow sides.
void Sparkle(const Pen& p, float cx, float cy, float r) {
    if (r * p.unit < 4.f) {
        p.Cross(cx, cy, r * 0.6f, 0.f);
        return;
    }
    const float w = r * 0.18f;
    p.Move(cx, cy - r);
    p.Curve(cx + w, cy - w * 2.f, cx + w * 2.f, cy - w, cx + r, cy);
    p.Curve(cx + w * 2.f, cy + w, cx + w, cy + w * 2.f, cx, cy + r);
    p.Curve(cx - w, cy + w * 2.f, cx - w * 2.f, cy + w, cx - r, cy);
    p.Curve(cx - w * 2.f, cy - w, cx - w, cy - w * 2.f, cx, cy - r);
    p.Fill();
}

// The bolt of the glyph by that name, `s` times its size.
void Zap(const Pen& p, float cx, float cy, float s) {
    const auto at = [&](float x, float y) { return Pt{cx + x * s, cy + y * s, 0.8f * s}; };
    p.Solid({at(1.75f, -10.f), at(-7.5f, 1.75f), at(-1.f, 1.75f), at(-1.75f, 10.f), at(7.5f, -1.75f), at(1.f, -1.75f)});
}

// A tongue of fire with a smaller one off its left side, centred on cx and standing on y.
void Fire(const Pen& p, float cx, float y, float s) {
    p.Move(cx + 0.75f * s, y - 18.5f * s);
    p.Curve(cx + 1.f * s, y - 14.25f * s, cx + 6.75f * s, y - 12.5f * s, cx + 6.75f * s, y - 6.75f * s);
    p.Curve(cx + 6.75f * s, y - 2.75f * s, cx + 3.75f * s, y, cx, y);
    p.Curve(cx - 3.75f * s, y, cx - 6.75f * s, y - 2.75f * s, cx - 6.75f * s, y - 6.75f * s);
    p.Curve(cx - 6.75f * s, y - 9.25f * s, cx - 5.5f * s, y - 11.f * s, cx - 4.5f * s, y - 12.25f * s);
    p.Curve(cx - 4.5f * s, y - 10.75f * s, cx - 3.6f * s, y - 9.6f * s, cx - 2.1f * s, y - 9.6f * s);
    p.Curve(cx + 0.7f * s, y - 9.6f * s, cx - 1.75f * s, y - 15.5f * s, cx + 0.75f * s, y - 18.5f * s);
    p.Close();
}

// Three puffs, moved down by dy. An open one leaves a gap in its base.
void Clouds(const Pen& p, float dy, bool open) {
    p.dl->PathClear();
    p.ArcTo(6.75f, 15.25f + dy, 4.f, open ? 0.3f : 0.25f, 0.7323f);
    p.ArcTo(11.75f, 10.5f + dy, 5.5f, 0.4775f, 1.0218f);
    p.ArcTo(17.25f, 15.25f + dy, 4.f, 0.748f, open ? 1.2f : 1.25f);
    if (open)
        p.Stroke();
    else
        p.Close();
}

void Ticks(const Pen& p) {
    const Pen thin = p.Thin();
    thin.Line(12.f, 5.25f, 12.f, 6.f);
    thin.Line(12.f, 18.f, 12.f, 18.75f);
    thin.Line(5.25f, 12.f, 6.f, 12.f);
    thin.Line(18.f, 12.f, 18.75f, 12.f);
}

void Body(Icon icon, const Pen& p) {
    const Cap round = Cap::Round, join = Cap::Join, cut = Cap::Cut;
    switch (icon) {
        // Nav
        case Icon::Home: {
            const End left(join, {9.25f, -8.f}), right(join, {9.25f, 8.f});
            p.Path({{2.75f, 11.5f}, {12.f, 3.5f, 1.25f}, {21.25f, 11.5f}});
            p.Path({{5.f, 9.55f}, {5.f, 20.5f, 2.f}, {19.f, 20.5f, 2.f}, {19.f, 9.55f}}, left, right);
            p.Path({{9.5f, 20.5f}, {9.5f, 14.f, 1.25f}, {14.5f, 14.f, 1.25f}, {14.5f, 20.5f}}, join, join);
            break;
        }

        case Icon::Sparkles:
            Sparkle(p, 9.75f, 12.75f, 8.5f);
            Sparkle(p, 18.75f, 5.25f, 3.75f);
            p.Dot(19.25f, 19.25f, 1.4f);
            break;

        case Icon::Sliders: {
            const ImVec2 knobs[] = {{15.5f, 6.f}, {8.5f, 12.f}, {14.f, 18.f}};
            for (const ImVec2& at : knobs) {
                p.Line(3.f, at.y, at.x - 2.5f, at.y, round, join);
                if (p.Fine(13.f))
                    p.Circle(at.x, at.y, 2.5f);
                else
                    p.Dot(at.x, at.y, 3.f);
                p.Line(at.x + 2.5f, at.y, 21.f, at.y, join, round);
            }
            break;
        }

        case Icon::Gallery: {
            const End side(join, {0.f, 1.f});
            p.Rect(3.f, 4.f, 18.f, 16.f, 2.5f);
            p.Dot(8.5f, 9.f, 1.75f);
            p.Path({{3.f, 17.5f}, {7.75f, 13.5f, 1.25f}, {11.25f, 16.5f, 1.25f}, {15.75f, 11.f, 1.25f}, {21.f, 16.5f}}, side, side);
            break;
        }

        case Icon::Terminal:
            p.Rect(3.f, 4.f, 18.f, 16.f, 2.5f);
            p.Path({{7.f, 9.f}, {10.25f, 12.f}, {7.f, 15.f}});
            p.Line(12.75f, 15.25f, 17.f, 15.25f);
            break;

        case Icon::Pulse:
            p.Path({{2.5f, 12.f}, {6.5f, 12.f, 0.5f}, {9.5f, 4.f, 0.4f}, {14.5f, 20.f, 0.4f}, {17.5f, 12.f, 0.5f}, {21.5f, 12.f}});
            break;

        // Chrome
        case Icon::Close:
            p.Cross(12.f, 12.f, 6.f, 6.f);
            break;

        case Icon::Minus:
            p.Line(5.f, 12.f, 19.f, 12.f);
            break;

        case Icon::Search:
            p.Circle(10.5f, 10.5f, 7.f);
            p.Line(15.45f, 15.45f, 21.f, 21.f, join, round);
            if (p.Fine()) p.Thin().Arc(10.5f, 10.5f, 3.75f, 0.53f, 0.72f);
            break;

        case Icon::ChevronUp:
            p.Path({{6.f, 15.f}, {12.f, 9.f}, {18.f, 15.f}});
            break;

        case Icon::ChevronDown:
            p.Path({{6.f, 9.f}, {12.f, 15.f}, {18.f, 9.f}});
            break;

        case Icon::ChevronRight:
            p.Path({{9.f, 6.f}, {15.f, 12.f}, {9.f, 18.f}});
            break;

        case Icon::ChevronLeft:
            p.Path({{15.f, 6.f}, {9.f, 12.f}, {15.f, 18.f}});
            break;

        case Icon::Check:
            p.Path({{4.f, 12.5f}, {9.f, 17.5f}, {20.f, 6.5f}});
            break;

        // Status
        case Icon::Info:
            p.Circle(12.f, 12.f, 9.f);
            p.Dot(12.f, 7.75f, 1.3f);
            p.Line(12.f, 11.75f, 12.f, 16.5f);
            break;

        case Icon::CheckCircle:
            p.Circle(12.f, 12.f, 9.f);
            p.Path({{7.75f, 12.25f}, {10.75f, 15.25f}, {16.25f, 9.75f}});
            break;

        case Icon::Warning:
            p.Shape({{12.f, 2.75f, 1.75f}, {22.25f, 20.25f, 1.75f}, {1.75f, 20.25f, 1.75f}});
            p.Line(12.f, 9.25f, 12.f, 13.25f);
            p.Dot(12.f, 16.75f, 1.3f);
            break;

        case Icon::XCircle:
            p.Circle(12.f, 12.f, 9.f);
            p.Cross(12.f, 12.f, 3.f, 3.f);
            break;

        case Icon::Shield:
            p.Move(12.f, 3.f);
            p.Curve(14.f, 4.75f, 17.f, 5.5f, 20.f, 5.5f);
            p.To(20.f, 12.f);
            p.Curve(20.f, 16.75f, 16.5f, 19.75f, 12.f, 21.25f);
            p.Curve(7.5f, 19.75f, 4.f, 16.75f, 4.f, 12.f);
            p.To(4.f, 5.5f);
            p.Curve(7.f, 5.5f, 10.f, 4.75f, 12.f, 3.f);
            p.Close();
            p.Path({{8.25f, 12.f}, {11.f, 14.75f}, {15.75f, 10.f}});
            break;

        case Icon::Lock:
        case Icon::Unlock:
            // Body and shackle together centred in the box, so it lines up with the text beside it.
            p.Rect(4.5f, 10.5f, 15.f, 10.f, 2.5f);
            p.Move(8.f, 10.5f);
            p.ArcTo(12.f, 7.5f, 4.f, 0.5f, icon == Icon::Lock ? 1.f : 0.93f);
            if (icon == Icon::Lock) p.To(16.f, 10.5f);
            p.Stroke(join, icon == Icon::Lock ? join : round);
            p.Line(12.f, 14.5f, 12.f, 16.5f);
            break;

        // Actions
        case Icon::User:
            p.Circle(12.f, 7.f, 3.75f);
            p.Move(4.5f, 20.75f);
            p.Curve(4.5f, 16.5f, 7.75f, 14.75f, 12.f, 14.75f);
            p.Curve(16.25f, 14.75f, 19.5f, 16.5f, 19.5f, 20.75f);
            p.Stroke();
            break;

        case Icon::SignOut:
            p.Path({{9.5f, 3.5f}, {3.5f, 3.5f, 2.f}, {3.5f, 20.5f, 2.f}, {9.5f, 20.5f}});
            p.Arrow(9.f, 12.f, 21.f, 12.f, 4.75f);
            break;

        case Icon::Refresh:
            // Most of a turn anticlockwise, running straight into the corner of the head.
            p.dl->PathClear();
            p.ArcTo(12.f, 12.f, 8.5f, 0.5f, -0.385f);
            p.To(3.5f, 8.5f);
            p.Stroke(round, Cap::Point);
            p.Path({{3.5f, 3.25f}, {3.5f, 8.5f}, {8.75f, 8.5f}});
            break;

        case Icon::Save:
            p.Shape({{3.5f, 3.5f, 2.f}, {16.f, 3.5f, 1.f}, {20.5f, 8.f, 1.f}, {20.5f, 20.5f, 2.f}, {3.5f, 20.5f, 2.f}});
            p.Path({{7.5f, 3.5f}, {7.5f, 8.f, 1.f}, {14.5f, 8.f, 1.f}, {14.5f, 3.5f}}, join, join);
            p.Path({{7.f, 20.5f}, {7.f, 13.5f, 1.f}, {17.f, 13.5f, 1.f}, {17.f, 20.5f}}, join, join);
            break;

        case Icon::Download:
            // An arrow into a tray that is open at the top. Closed, it reads as a box with a line in it.
            p.Path({{3.5f, 15.f}, {3.5f, 20.5f, 2.f}, {20.5f, 20.5f, 2.f}, {20.5f, 15.f}});
            p.Arrow(12.f, 3.f, 12.f, 15.5f, 4.75f);
            break;

        case Icon::Pencil:
            // The line it writes on stays. Without it the glyph looks like a cursor at 13px.
            p.Shape({{3.5f, 20.5f, 0.5f}, {4.75f, 15.5f, 0.5f}, {16.25f, 4.f, 1.75f}, {20.f, 7.75f, 1.75f}, {8.5f, 19.25f, 0.5f}});
            p.Line(13.75f, 6.5f, 17.5f, 10.25f, join, join);
            p.Line(13.5f, 20.5f, 20.5f, 20.5f);
            break;

        case Icon::Trash:
            p.Line(3.5f, 6.f, 20.5f, 6.f);
            p.Path({{8.5f, 6.f}, {8.5f, 3.f, 1.5f}, {15.5f, 3.f, 1.5f}, {15.5f, 6.f}}, join, join);
            p.Path({{5.5f, 6.f}, {6.5f, 21.f, 2.f}, {17.5f, 21.f, 2.f}, {18.5f, 6.f}}, End(join, {1.f, 0.f}), End(join, {1.f, 0.f}));
            p.Line(10.f, 10.5f, 10.f, 16.5f);
            p.Line(14.f, 10.5f, 14.f, 16.5f);
            break;

        case Icon::Bolt:
            Zap(p, 12.f, 12.f, 1.08f);
            break;

        case Icon::Star:
            Star(p, 12.f, 12.75f, 10.5f);
            break;

        case Icon::Flame:
            Fire(p, 12.f, 21.25f, 1.f);
            // The hotter core.
            p.Move(12.5f, 12.75f);
            p.Curve(12.75f, 14.5f, 14.5f, 15.f, 14.5f, 16.75f);
            p.Curve(14.5f, 18.f, 13.5f, 18.75f, 12.25f, 18.75f);
            p.Curve(10.75f, 18.75f, 9.75f, 18.f, 9.75f, 16.75f);
            p.Curve(9.75f, 15.f, 12.25f, 15.f, 12.5f, 12.75f);
            p.Fill();
            break;

        case Icon::Cog: {
            // The gaps in an outline this busy close up at text size, so there it's solid.
            if (!p.Fine(20.f)) {
                Pen thick = p;
                thick.stroke = p.stroke * 1.9f;
                thick.Circle(12.f, 12.f, 5.5f);
                for (int i = 0; i < 8; ++i) p.Tilted(static_cast<float>(i) * 0.125f).Block(19.25f, 10.35f, 2.75f, 3.3f, 0.3f);
                break;
            }
            Pt pts[32];
            for (int i = 0; i < 8; ++i) {
                const float tooth = static_cast<float>(i) * 0.125f;
                const float corners[4][2] = {{-0.034f, 6.6f}, {-0.023f, 9.6f}, {0.023f, 9.6f}, {0.034f, 6.6f}};
                for (int k = 0; k < 4; ++k) {
                    const float a = (tooth + corners[k][0]) * kTurn;
                    pts[i * 4 + k] = {12.f + std::cos(a) * corners[k][1], 12.f + std::sin(a) * corners[k][1], 0.4f};
                }
            }
            p.Trace(pts, 32, true, p.Half());
            p.Close();
            p.Circle(12.f, 12.f, 2.75f);
            break;
        }

        case Icon::Grid:
            for (const float x : {3.f, 14.f})
                for (const float y : {3.f, 14.f}) p.Rect(x, y, 7.f, 7.f, 1.5f);
            break;

        case Icon::List:
            for (const float y : {6.f, 12.f, 18.f}) {
                p.Dot(4.f, y, 1.4f);
                p.Line(9.f, y, 21.f, y);
            }
            break;

        case Icon::Menu:
            for (const float y : {6.f, 12.f, 18.f}) p.Line(3.5f, y, 20.5f, y);
            break;

        case Icon::Plus:
            p.Cross(12.f, 12.f, 7.f, 0.f);
            break;

        case Icon::ArrowLeft:
            p.Arrow(19.5f, 12.f, 4.5f, 12.f, 6.f);
            break;

        case Icon::ArrowRight:
            p.Arrow(4.5f, 12.f, 19.5f, 12.f, 6.f);
            break;

        case Icon::ArrowUp:
            p.Arrow(12.f, 19.5f, 12.f, 4.5f, 6.f);
            break;

        case Icon::ArrowDown:
            p.Arrow(12.f, 4.5f, 12.f, 19.5f, 6.f);
            break;

        case Icon::Filter:
            p.Shape({{2.75f, 4.f, 1.f}, {21.25f, 4.f, 1.f}, {14.25f, 12.25f, 0.5f}, {14.25f, 18.5f, 0.5f}, {9.75f, 20.75f, 0.5f},
                     {9.75f, 12.25f, 0.5f}});
            break;

        case Icon::Sort:
            p.Arrow(7.f, 20.f, 7.f, 4.f, 4.f);
            p.Arrow(17.f, 4.f, 17.f, 20.f, 4.f);
            break;

        case Icon::Eye:
            p.dl->PathClear();
            p.ArcTo(12.f, 15.69f, 10.19f, 0.5589f, 0.9411f);
            p.ArcTo(12.f, 8.31f, 10.19f, 0.0589f, 0.4411f);
            p.Close();
            p.Circle(12.f, 12.f, 3.f);
            break;

        case Icon::EyeOff:
            // Each half of the eye stops short of the line through it.
            p.Line(3.5f, 3.5f, 20.5f, 20.5f);
            for (const Pen& half : {p, p.Tilted(0.5f)}) {
                half.dl->PathClear();
                half.ArcTo(12.f, 15.69f, 10.19f, 0.7225f, 0.9411f);
                half.ArcTo(12.f, 8.31f, 10.19f, 0.0589f, 0.115f);
                half.Stroke();
            }
            break;

        case Icon::Bell:
            p.Move(4.f, 17.5f);
            p.Curve(5.5f, 15.75f, 6.f, 14.f, 6.f, 9.75f);
            p.ArcTo(12.f, 9.75f, 6.f, 0.5f, 1.f);
            p.Curve(18.f, 14.f, 18.5f, 15.75f, 20.f, 17.5f);
            p.Close();
            p.Line(12.f, 2.25f, 12.f, 3.75f, round, join);
            p.Arc(12.f, 18.25f, 3.25f, 0.13f, 0.37f);
            break;

        case Icon::Users:
            p.Circle(9.f, 7.f, 3.5f);
            p.Move(2.5f, 20.5f);
            p.Curve(2.5f, 16.5f, 5.25f, 14.75f, 9.f, 14.75f);
            p.Curve(12.75f, 14.75f, 15.5f, 16.5f, 15.5f, 20.5f);
            p.Stroke();
            p.Arc(15.5f, 7.f, 3.5f, -0.2f, 0.2f);
            p.Move(18.f, 15.f);
            p.Curve(20.25f, 15.75f, 21.5f, 17.5f, 21.5f, 20.5f);
            p.Stroke();
            break;

        case Icon::Copy:
            p.Rect(8.5f, 8.5f, 12.f, 12.f, 2.5f);
            p.Path({{15.5f, 5.f}, {15.5f, 3.5f, 1.5f}, {3.5f, 3.5f, 2.5f}, {3.5f, 15.5f, 1.5f}, {5.f, 15.5f}});
            break;

        case Icon::Play:
            p.Solid({{6.5f, 3.f, 1.5f}, {21.f, 12.f, 1.5f}, {6.5f, 21.f, 1.5f}});
            break;

        case Icon::Pause:
            p.Block(5.5f, 4.f, 4.5f, 16.f, 1.25f);
            p.Block(14.f, 4.f, 4.5f, 16.f, 1.25f);
            break;

        case Icon::Power:
            p.Arc(12.f, 12.75f, 8.25f, 0.87f, 1.63f);
            p.Line(12.f, 3.f, 12.f, 11.5f);
            break;

        case Icon::Link: {
            const Pen t = p.Tilted(-0.125f);
            for (const Pen& half : {t, t.Flipped()}) {
                half.Move(9.25f, 16.5f);
                half.ArcTo(6.f, 12.f, 4.5f, 0.25f, 0.75f);
                half.To(9.25f, 7.5f);
                half.Stroke();
            }
            t.Line(8.f, 12.f, 16.f, 12.f);
            break;
        }

        case Icon::Folder:
            p.Shape({{3.f, 4.5f, 2.f}, {9.f, 4.5f, 1.f}, {11.5f, 7.5f, 1.f}, {21.f, 7.5f, 2.f}, {21.f, 19.5f, 2.f}, {3.f, 19.5f, 2.f}});
            break;

        case Icon::Heart:
            p.dl->PathClear();
            p.ArcTo(7.75f, 8.75f, 4.75f, 0.375f, 0.9264f);
            p.ArcTo(16.25f, 8.75f, 4.75f, 0.5736f, 1.125f);
            p.To(12.f, 20.f);
            p.Close();
            if (p.Fine()) p.Thin().Arc(7.75f, 8.75f, 1.75f, 0.5f, 0.75f);
            break;

        case Icon::Crosshair:
            p.Circle(12.f, 12.f, 7.f);
            for (const float turn : {0.f, 0.25f, 0.5f, 0.75f}) {
                const Pen t = p.Tilted(turn);
                t.Line(2.f, 12.f, 5.f, 12.f, round, join);
                if (p.Fine(17.f)) t.Line(5.08f, 12.f, 8.f, 12.f, join, round);
            }
            p.Dot(12.f, 12.f, 1.25f);
            break;

        case Icon::Package: {
            const End rim(Cap::Point, {8.5f, -4.5f}), slope(join, {8.5f, -4.5f});
            p.Shape({{12.f, 2.75f}, {20.5f, 7.25f}, {20.5f, 16.75f}, {12.f, 21.25f}, {3.5f, 16.75f}, {3.5f, 7.25f}});
            p.Path({{3.5f, 7.25f}, {12.f, 11.75f}, {20.5f, 7.25f}}, End(Cap::Point, {0.f, 1.f}, {8.5f, -4.5f}),
                   End(Cap::Point, {0.f, 1.f}, {-8.5f, -4.5f}));
            p.Line(12.f, 11.75f, 12.f, 21.25f, rim, rim);
            p.Line(7.75f, 5.f, 16.25f, 9.5f, slope, slope);
            break;
        }

        case Icon::Map:
            p.Shape({{3.f, 6.25f}, {9.f, 3.5f}, {15.f, 6.25f}, {21.f, 3.5f}, {21.f, 17.75f}, {15.f, 20.5f}, {9.f, 17.75f}, {3.f, 20.5f}});
            p.Line(9.f, 3.5f, 9.f, 17.75f, End(Cap::Point, {6.f, 2.75f}), End(Cap::Point, {6.f, 2.75f}));
            p.Line(15.f, 6.25f, 15.f, 20.5f, End(Cap::Point, {6.f, -2.75f}), End(Cap::Point, {6.f, -2.75f}));
            break;

        case Icon::MapPin:
            p.dl->PathClear();
            p.ArcTo(12.f, 10.f, 7.5f, 0.5f, 1.f);
            p.Curve(19.5f, 14.5f, 15.5f, 18.5f, 12.f, 21.5f);
            p.Curve(8.5f, 18.5f, 4.5f, 14.5f, 4.5f, 10.f);
            p.Close();
            p.Circle(12.f, 10.f, 2.75f);
            break;

        case Icon::Globe: {
            // The meridian is a lens, two arcs that meet in points at the poles. A rounded ellipse there reads as a
            // theta.
            const End north(Cap::Point, {-1.f, 0.15f}, {0.f, 1.f}, true), south(Cap::Point, {-1.f, -0.15f}, {0.f, -1.f}, true);
            p.Circle(12.f, 12.f, 9.f);
            for (const Pen& half : {p, p.Flipped()}) {
                half.Arc(20.125f, 12.f, 12.125f, 0.367f, 0.633f, south, north);
                half.Line(3.f, 12.f, 8.f, 12.f, join, join);
            }
            p.Line(8.f, 12.f, 16.f, 12.f, join, join);
            break;
        }

        case Icon::Clock:
            p.Circle(12.f, 12.f, 9.f);
            p.Path({{12.f, 7.f}, {12.f, 12.f}, {15.5f, 14.f}});
            break;

        case Icon::Sun:
            p.Circle(12.f, 12.f, 4.f);
            for (int i = 0; i < 8; ++i) p.Tilted(static_cast<float>(i) * 0.125f).Line(19.f, 12.f, 21.25f, 12.f);
            break;

        case Icon::Moon:
            // A disc with a second one taken out of its upper right. The arcs meet where the two circles cross.
            p.dl->PathClear();
            p.ArcTo(12.f, 12.f, 9.f, 0.0113f, 0.7387f);
            p.ArcTo(16.2f, 7.8f, 6.8f, 0.624f, 0.126f);
            p.Close();
            Sparkle(p, 18.f, 6.f, 3.f);
            break;

        case Icon::Cloud:
            Clouds(p, 0.f, false);
            break;

        case Icon::Wind:
            p.Move(3.5f, 9.f);
            p.ArcTo(12.75f, 6.25f, 2.75f, 0.25f, -0.4f);
            p.Stroke();
            p.Move(2.5f, 13.f);
            p.ArcTo(18.f, 16.f, 3.f, -0.25f, 0.4f);
            p.Stroke();
            p.Line(5.f, 17.f, 10.5f, 17.f);
            break;

        case Icon::Car:
            // From the side, facing right.
            p.Path({{2.5f, 16.5f}, {2.5f, 12.25f, 1.75f}, {5.25f, 11.25f}, {7.5f, 6.5f, 1.5f}, {14.f, 6.5f, 1.5f},
                    {17.25f, 11.25f}, {21.5f, 12.5f, 1.75f}, {21.5f, 16.5f}});
            p.Line(9.5f, 17.f, 14.5f, 17.f, join, join);
            p.Line(5.25f, 11.25f, 17.25f, 11.25f, End(Cap::Point, {-2.75f, 1.f}, {2.25f, -4.75f}),
                   End(Cap::Point, {4.25f, 1.25f}, {-3.25f, -4.75f}));
            if (p.Fine(20.f)) p.Line(11.f, 6.5f, 11.f, 11.25f, join, join);
            p.Circle(7.f, 17.f, 2.5f);
            p.Circle(17.f, 17.f, 2.5f);
            break;

        case Icon::Fuel:
            p.Path({{4.f, 20.5f}, {4.f, 3.5f, 2.f}, {13.f, 3.5f, 2.f}, {13.f, 20.5f}}, join, join);
            p.Line(2.5f, 20.5f, 14.5f, 20.5f);
            p.Line(4.f, 9.5f, 13.f, 9.5f, join, join);
            p.Path({{13.f, 13.f}, {16.75f, 13.f, 1.5f}, {16.75f, 19.f, 1.9f}, {20.75f, 19.f, 1.9f}, {20.75f, 9.f, 1.f}, {17.f, 5.25f}},
                   join, round);
            break;

        case Icon::Wrench: {
            // One outline round the head, down the handle and back, with the jaw cut out of the far end.
            const Pen t = p.Tilted(-0.125f);
            t.Move(17.75f, 14.2f);
            t.ArcTo(17.f, 12.f, 5.75f, 0.0625f, 0.4405f);
            t.ArcTo(2.75f, 12.f, 2.1f, 0.25f, 0.75f);
            t.ArcTo(17.f, 12.f, 5.75f, 0.5595f, 0.9375f);
            t.To(17.75f, 9.8f);
            t.Close();
            break;
        }

        case Icon::Key: {
            const Pen t = p.Tilted(-0.125f);
            t.Circle(4.75f, 12.f, 4.5f);
            t.Path({{9.2f, 12.f}, {22.5f, 12.f, 0.5f}, {22.5f, 16.f}}, join, round);
            t.Line(18.f, 12.f, 18.f, 15.5f, join, round);
            break;
        }

        case Icon::Flag: {
            const End pole(join, {0.f, 1.f});
            p.Line(5.f, 21.5f, 5.f, 3.f);
            p.Move(5.f, 4.5f);
            p.Curve(9.f, 2.25f, 14.f, 7.f, 20.f, 4.5f);
            p.To(20.f, 14.25f);
            p.Curve(14.f, 16.75f, 9.f, 12.f, 5.f, 14.25f);
            p.Stroke(pole, pole);
            break;
        }

        case Icon::Coin:
            // One in front of another. A ring in a ring reads as a target.
            p.Circle(9.5f, 9.5f, 6.5f);
            p.Line(9.5f, 7.5f, 9.5f, 11.5f);
            p.Arc(14.5f, 14.5f, 6.5f, -0.115f, 0.365f);
            break;

        case Icon::Gift: {
            const End lid(join, {1.f, 0.f});
            p.Rect(3.f, 8.f, 18.f, 4.5f, 1.25f);
            p.Path({{4.75f, 12.5f}, {4.75f, 21.f, 1.5f}, {19.25f, 21.f, 1.5f}, {19.25f, 12.5f}}, join, join);
            p.Line(12.f, 8.f, 12.f, 12.5f, join, join);
            p.Line(12.f, 12.5f, 12.f, 21.f, join, join);
            for (const Pen& half : {p, p.Flipped()}) {
                half.Move(12.f, 8.f);
                half.Curve(11.f, 3.75f, 9.f, 2.5f, 7.75f, 2.75f);
                half.Curve(5.75f, 3.f, 5.5f, 6.f, 7.25f, 8.f);
                half.Stroke(End(Cap::Point, {-1.f, 0.f}, {0.f, -1.f}, true), lid);
            }
            break;
        }

        case Icon::Compass:
            p.Circle(12.f, 12.f, 9.f);
            p.Solid({{16.75f, 7.25f, 0.5f}, {13.75f, 13.75f, 0.5f}, {7.25f, 16.75f, 0.5f}, {10.25f, 10.25f, 0.5f}});
            if (p.Fine()) Ticks(p);
            break;

        case Icon::Camera:
            p.Shape({{2.75f, 7.f, 2.f}, {7.f, 7.f, 1.f}, {9.f, 4.f, 1.f}, {15.f, 4.f, 1.f}, {17.f, 7.f, 1.f}, {21.25f, 7.f, 2.f},
                     {21.25f, 19.75f, 2.f}, {2.75f, 19.75f, 2.f}});
            p.Circle(12.f, 13.f, 3.75f);
            if (p.Fine()) p.Dot(18.25f, 10.f, 0.8f);
            break;

        case Icon::Move:
            p.Line(2.5f, 12.f, 21.5f, 12.f, Cap::Point, Cap::Point);
            p.Line(12.f, 2.5f, 12.f, 12.f, Cap::Point, join);
            p.Line(12.f, 12.f, 12.f, 21.5f, join, Cap::Point);
            for (const float turn : {0.f, 0.25f, 0.5f, 0.75f}) p.Tilted(turn).Head(21.5f, 12.f, 1.f, 0.f, 2.75f);
            break;

        case Icon::Gauge:
            p.Arc(12.f, 13.f, 9.f, 0.375f, 1.125f);
            p.Move(16.75f, 8.25f);
            p.ArcTo(12.f, 13.f, 1.9f, 0.075f, 0.675f);
            p.Fill();
            if (p.Fine())
                for (const float turn : {0.5f, 0.625f, 0.75f, 1.f}) {
                    const float c = std::cos(turn * kTurn), s = std::sin(turn * kTurn);
                    p.Thin().Line(12.f + c * 6.f, 13.f + s * 6.f, 12.f + c * 6.5f, 13.f + s * 6.5f);
                }
            break;

        case Icon::Battery:
            p.Rect(2.5f, 6.5f, 16.5f, 11.f, 2.5f);
            p.Line(22.f, 10.5f, 22.f, 13.5f);
            p.Block(5.f, 9.f, 4.f, 6.f, 0.75f);
            p.Block(10.25f, 9.f, 4.f, 6.f, 0.75f);
            break;

        case Icon::Skull:
            p.dl->PathClear();
            p.ArcTo(12.f, 11.f, 8.5f, 0.435f, 1.065f);
            p.Curve(19.f, 15.75f, 17.f, 15.5f, 17.f, 17.f);
            p.To(17.f, 19.5f);
            p.Curve(17.f, 20.5f, 16.5f, 21.f, 15.5f, 21.f);
            p.To(8.5f, 21.f);
            p.Curve(7.5f, 21.f, 7.f, 20.5f, 7.f, 19.5f);
            p.To(7.f, 17.f);
            p.Curve(7.f, 15.5f, 5.f, 15.75f, 4.18f, 14.37f);
            p.Close();
            p.Dot(8.75f, 11.25f, 2.f);
            p.Dot(15.25f, 11.25f, 2.f);
            p.Line(12.f, 17.75f, 12.f, 21.f, round, join);
            if (p.Fine()) p.Solid({{12.f, 13.25f, 0.3f}, {13.1f, 15.25f, 0.3f}, {10.9f, 15.25f, 0.3f}});
            break;

        case Icon::Bike:
            // The tank, seat and engine are one solid shape, which is what sets a motorbike apart at rail size.
            p.Circle(5.25f, 17.25f, 3.75f);
            p.Circle(18.75f, 17.25f, 3.75f);
            p.Path({{12.f, 4.25f}, {14.75f, 4.25f}, {17.65f, 13.67f}}, round, End(join, {1.f, -0.31f}));
            p.Solid({{1.75f, 8.f, 0.6f}, {8.5f, 9.25f, 0.8f}, {10.25f, 7.f, 1.2f}, {14.f, 7.f, 0.5f}, {15.f, 10.75f, 1.f},
                     {13.25f, 12.75f, 0.5f}, {13.f, 18.25f, 1.f}, {10.75f, 18.25f, 0.8f}, {9.25f, 12.75f, 1.f}, {4.f, 10.75f, 0.8f}});
            p.Dot(18.5f, 7.25f, 1.6f);
            break;

        case Icon::Boat: {
            const End mast(join, {0.f, 1.f});
            p.Shape({{2.25f, 16.f}, {21.75f, 16.f}, {18.75f, 21.f, 2.f}, {5.25f, 21.f, 2.f}});
            p.Line(11.f, 2.75f, 11.f, 16.f, round, join);
            p.Path({{11.f, 4.f}, {19.25f, 12.5f}, {11.f, 12.5f}}, mast, mast);
            p.Path({{11.f, 6.5f}, {5.f, 12.5f}, {11.f, 12.5f}}, mast, mast);
            break;
        }

        case Icon::Tent: {
            // The poles cross at the top.
            const End ground(join, {1.f, 0.f}), pole(join, {-10.f, 17.5f});
            p.Line(13.75f, 3.f, 3.75f, 20.5f, round, ground);
            p.Line(10.25f, 3.f, 12.f, 6.06f, round, pole);
            p.Line(12.f, 6.06f, 20.25f, 20.5f, pole, ground);
            p.Line(2.f, 20.5f, 22.f, 20.5f);
            p.Path({{8.75f, 20.5f}, {12.f, 14.75f}, {15.25f, 20.5f}}, ground, ground);
            break;
        }

        case Icon::Cabin: {
            // The ends of its logs stick out at the corners, and it has a chimney.
            const End left(join, {9.75f, -7.25f}), right(join, {9.75f, 7.25f});
            p.Path({{2.25f, 11.f}, {12.f, 3.75f, 1.25f}, {21.75f, 11.f}});
            p.Line(17.5f, 3.25f, 17.5f, 7.85f, round, right);
            p.Line(2.75f, 20.75f, 21.25f, 20.75f);
            p.Line(5.75f, 8.4f, 5.75f, 20.75f, left, join);
            p.Line(18.25f, 8.4f, 18.25f, 20.75f, right, join);
            for (const Pen& half : {p, p.Flipped()})
                for (const float y : {14.25f, 17.5f}) half.Line(2.75f, y, 5.75f, y, round, join);
            p.Path({{9.75f, 20.75f}, {9.75f, 13.75f}, {14.25f, 13.75f}, {14.25f, 20.75f}}, join, join);
            break;
        }

        case Icon::Bunker:
            // A mound with a blast door in it and an air pipe out of the top.
            p.Line(1.75f, 20.5f, 22.25f, 20.5f);
            p.dl->PathClear();
            p.ArcTo(12.f, 20.5f, 8.75f, 11.5f, 0.5f, 1.f);
            p.Stroke(join, join);
            p.Path({{8.f, 20.5f}, {8.f, 13.75f, 1.5f}, {16.f, 13.75f, 1.5f}, {16.f, 20.5f}}, join, join);
            p.Dot(12.f, 17.f, 1.25f);
            p.Path({{15.75f, 10.2f}, {15.75f, 4.5f, 1.25f}, {19.25f, 4.5f}}, End(join, {1.f, 0.5f}), round);
            break;

        case Icon::Signpost:
            p.Shape({{4.25f, 4.5f}, {16.75f, 4.5f}, {20.25f, 7.25f}, {16.75f, 10.f}, {4.25f, 10.f}});
            p.Shape({{19.75f, 13.f}, {7.25f, 13.f}, {3.75f, 15.75f}, {7.25f, 18.5f}, {19.75f, 18.5f}});
            p.Line(12.f, 2.f, 12.f, 4.5f, round, join);
            p.Line(12.f, 10.f, 12.f, 13.f, join, join);
            p.Line(12.f, 18.5f, 12.f, 22.f, join, round);
            break;

        case Icon::Tree:
            p.Shape({{12.f, 2.25f}, {17.75f, 9.5f}, {15.25f, 9.5f}, {20.75f, 17.f}, {3.25f, 17.f}, {8.75f, 9.5f}, {6.25f, 9.5f}});
            p.Line(12.f, 17.f, 12.f, 21.75f, join, round);
            break;

        case Icon::Hive:
            // Three cells of comb sharing their walls, one of them full.
            p.Shape({{12.f, 3.f}, {16.33f, 5.5f}, {16.33f, 10.5f}, {20.66f, 13.f}, {20.66f, 18.f}, {16.33f, 20.5f}, {12.f, 18.f}, {7.67f, 20.5f},
                     {3.34f, 18.f}, {3.34f, 13.f}, {7.67f, 10.5f}, {7.67f, 5.5f}});
            p.Path({{7.67f, 10.5f}, {12.f, 13.f}, {16.33f, 10.5f}}, End(Cap::Point, {0.f, -1.f}, {-4.33f, 2.5f}),
                   End(Cap::Point, {0.f, -1.f}, {4.33f, 2.5f}));
            p.Line(12.f, 13.f, 12.f, 18.f, End(Cap::Point, {4.33f, -2.5f}), End(Cap::Point, {4.33f, 2.5f}));
            p.Solid({{12.f, 5.75f, 0.3f}, {13.95f, 6.87f, 0.3f}, {13.95f, 9.13f, 0.3f}, {12.f, 10.25f, 0.3f}, {10.05f, 9.13f, 0.3f},
                     {10.05f, 6.87f, 0.3f}});
            break;

        case Icon::Bug:
            p.dl->PathClear();
            p.ArcTo(12.f, 14.5f, 5.f, 6.25f, 0.f, 1.f);
            p.Close();
            if (p.Fine(17.f)) p.Line(12.f, 12.f, 12.f, 20.65f, round, join);
            p.dl->PathClear();
            p.ArcTo(12.f, 7.f, 3.f, 0.5f, 1.f);
            p.Fill();
            for (const Pen& half : {p, p.Flipped()}) {
                half.Path({{7.6f, 11.5f}, {4.5f, 10.f}, {3.5f, 7.f}}, End(join, {-1.f, 2.f}), round);
                half.Line(7.f, 15.f, 2.75f, 15.f, join, round);
                half.Path({{8.f, 18.25f}, {5.f, 19.25f}, {4.25f, 21.75f}}, End(join, {1.f, 1.6f}), round);
                half.Line(10.28f, 4.64f, 9.f, 2.5f, cut, round);
            }
            break;

        case Icon::Paw:
            for (const Pen& half : {p, p.Flipped()}) {
                half.Oval(4.5f, 11.25f, 1.9f, 2.6f, -0.06f);
                half.Oval(9.25f, 6.f, 2.f, 2.9f, -0.02f);
            }
            p.Move(12.f, 11.25f);
            p.Curve(14.75f, 11.25f, 17.75f, 15.f, 17.75f, 17.75f);
            p.Curve(17.75f, 20.f, 16.f, 21.f, 14.5f, 20.5f);
            p.Curve(13.f, 20.f, 11.f, 20.f, 9.5f, 20.5f);
            p.Curve(8.f, 21.f, 6.25f, 20.f, 6.25f, 17.75f);
            p.Curve(6.25f, 15.f, 9.25f, 11.25f, 12.f, 11.25f);
            p.Fill();
            break;

        case Icon::Swords: {
            // Filled blades, since two outlines crossing turn to mush at rail size. The one behind stops either side of
            // the one in front.
            const Pen t = p.Tilted(-0.125f), back = p.Flipped().Tilted(0.125f);
            t.Solid({{7.75f, 10.5f}, {21.5f, 10.5f, 0.5f}, {24.f, 12.f, 0.3f}, {21.5f, 13.5f, 0.5f}, {7.75f, 13.5f}});
            back.Solid({{14.5f, 10.5f}, {21.5f, 10.5f, 0.5f}, {24.f, 12.f, 0.3f}, {21.5f, 13.5f, 0.5f}, {14.5f, 13.5f}});
            back.Solid({{7.75f, 10.5f}, {9.5f, 10.5f}, {9.5f, 13.5f}, {7.75f, 13.5f}});
            for (const Pen& sword : {t, back}) {
                sword.Line(6.75f, 8.5f, 6.75f, 15.5f);
                sword.Line(6.75f, 12.f, 1.75f, 12.f, join, round);
            }
            break;
        }

        case Icon::Bullet:
            // A round in its case, with the rim apart below.
            p.Move(8.f, 11.f);
            p.Curve(8.f, 7.25f, 9.75f, 3.75f, 12.f, 1.75f);
            p.Curve(14.25f, 3.75f, 16.f, 7.25f, 16.f, 11.f);
            p.To(16.f, 18.f);
            p.To(8.f, 18.f);
            p.Close();
            p.Line(8.f, 11.f, 16.f, 11.f, join, join);
            p.Line(7.75f, 21.5f, 16.25f, 21.5f);
            break;

        case Icon::Medkit:
            p.Rect(2.75f, 7.f, 18.5f, 13.5f, 2.5f);
            p.Path({{8.f, 7.f}, {8.f, 3.5f, 1.5f}, {16.f, 3.5f, 1.5f}, {16.f, 7.f}}, join, join);
            p.Cross(12.f, 13.75f, 3.25f, 0.f);
            break;

        case Icon::Flask:
            p.Path({{9.25f, 3.f}, {9.25f, 9.f, 1.f}, {3.5f, 21.f, 2.25f}, {20.5f, 21.f, 2.25f}, {14.75f, 9.f, 1.f}, {14.75f, 3.f}}, join, join);
            p.Line(7.75f, 3.f, 16.25f, 3.f);
            p.Line(6.45f, 15.f, 17.55f, 15.f, End(join, {-5.75f, 12.f}), End(join, {5.75f, 12.f}));
            if (p.Fine()) {
                p.Dot(10.25f, 18.f, 0.8f);
                p.Dot(13.75f, 17.75f, 0.8f);
                p.Dot(12.5f, 11.5f, 0.8f);
            }
            break;

        case Icon::Backpack:
            p.Shape({{4.75f, 6.f, 5.f}, {19.25f, 6.f, 5.f}, {19.25f, 21.f, 2.f}, {4.75f, 21.f, 2.f}});
            p.Path({{9.f, 6.f}, {9.f, 2.75f, 1.5f}, {15.f, 2.75f, 1.5f}, {15.f, 6.f}}, join, join);
            p.Line(9.f, 10.f, 15.f, 10.f);
            p.Path({{8.25f, 21.f}, {8.25f, 14.25f, 1.25f}, {15.75f, 14.25f, 1.25f}, {15.75f, 21.f}}, join, join);
            break;

        case Icon::Hammer: {
            // The face to one side, the claw curving down on the other.
            const Pen t = p.Tilted(0.125f);
            t.Move(13.75f, 4.25f);
            t.To(15.f, 5.f);
            t.To(15.f, 3.75f);
            t.To(18.75f, 3.75f);
            t.To(18.75f, 10.25f);
            t.To(15.f, 10.25f);
            t.To(15.f, 9.f);
            t.To(13.75f, 9.75f);
            t.To(8.75f, 9.75f);
            t.Curve(7.25f, 8.5f, 5.f, 8.25f, 2.5f, 9.75f);
            t.Curve(3.5f, 6.25f, 5.75f, 4.25f, 8.75f, 4.25f);
            t.Fill();
            t.Block(9.75f, 11.f, 3.25f, 13.f, 1.4f);
            break;
        }

        case Icon::Paint: {
            const Pen t = p.Tilted(0.125f);
            t.Shape({{10.5f, 0.75f, 1.5f}, {13.5f, 0.75f, 1.5f}, {14.75f, 11.25f, 0.8f}, {9.25f, 11.25f, 0.8f}});
            t.Move(8.25f, 13.75f);
            t.To(15.75f, 13.75f);
            t.Curve(17.25f, 17.75f, 13.75f, 19.25f, 11.5f, 23.5f);
            t.Curve(10.75f, 20.25f, 6.75f, 18.25f, 8.25f, 13.75f);
            t.Fill();
            break;
        }

        case Icon::Book: {
            const End spine(join, {0.f, 1.f});
            for (const Pen& half : {p, p.Flipped()}) {
                half.Move(12.f, 6.75f);
                half.Curve(9.5f, 4.75f, 6.5f, 4.25f, 2.75f, 4.25f);
                half.To(2.75f, 18.25f);
                half.Curve(6.5f, 18.25f, 9.5f, 18.75f, 12.f, 20.75f);
                half.Stroke(spine, spine);
                if (p.Fine()) {
                    half.Thin().Line(6.f, 8.75f, 8.75f, 9.4f);
                    half.Thin().Line(6.f, 12.75f, 8.75f, 13.4f);
                }
            }
            p.Line(12.f, 6.25f, 12.f, 20.75f);
            break;
        }

        case Icon::Chat:
            p.Shape({{2.75f, 3.5f, 3.f}, {21.25f, 3.5f, 3.f}, {21.25f, 16.75f, 3.f}, {12.f, 16.75f, 0.5f}, {7.25f, 21.f, 0.6f},
                     {7.25f, 16.75f, 0.3f}, {2.75f, 16.75f, 3.f}});
            for (const float x : {7.75f, 12.f, 16.25f}) p.Dot(x, 10.25f, 1.3f);
            break;

        case Icon::Trophy:
            p.Move(7.f, 3.f);
            p.To(17.f, 3.f);
            p.ArcTo(12.f, 9.f, 5.f, 0.f, 0.5f);
            p.Close();
            for (const Pen& half : {p, p.Flipped()})
                half.Path({{7.f, 5.f}, {3.25f, 5.f}, {3.25f, 10.85f, 3.75f}, {7.35f, 10.85f}}, join, End(join, {1.85f, 4.65f}));
            p.Line(12.f, 14.f, 12.f, 20.75f, join, join);
            p.Line(7.f, 20.75f, 17.f, 20.75f);
            break;

        case Icon::Footsteps: {
            // Boot prints, a sole and a heel each.
            const auto print = [](const Pen& foot, float x, float y) {
                foot.Move(x - 1.9f, y + 3.5f);
                foot.Curve(x - 2.2f, y + 1.f, x - 3.3f, y - 0.5f, x - 2.9f, y - 2.75f);
                foot.Curve(x - 2.3f, y - 5.75f, x + 1.8f, y - 5.75f, x + 2.6f, y - 2.5f);
                foot.Curve(x + 3.1f, y - 0.25f, x + 2.1f, y + 1.5f, x + 2.f, y + 3.5f);
                foot.Fill();
                foot.Solid({{x - 1.9f, y + 5.25f, 0.4f}, {x + 2.f, y + 5.25f, 0.4f}, {x + 2.1f, y + 8.75f, 1.8f}, {x - 1.8f, y + 8.75f, 1.8f}});
            };
            print(p, 7.f, 13.f);
            print(p.Flipped(), 7.f, 7.25f);
            break;
        }

        case Icon::Handshake:
            // Two cuffs, the grip between them and the fingers under it.
            p.Solid({{1.25f, 6.25f, 0.5f}, {4.25f, 5.25f, 0.5f}, {5.75f, 14.25f, 0.5f}, {2.75f, 15.25f, 0.5f}});
            p.Solid({{19.75f, 5.25f, 0.5f}, {22.75f, 6.25f, 0.5f}, {21.25f, 15.25f, 0.5f}, {18.25f, 14.25f, 0.5f}});
            p.Path({{6.5f, 7.f}, {9.f, 6.75f, 1.f}, {12.f, 8.f, 1.f}, {15.f, 6.75f, 1.f}, {17.5f, 7.f}});
            p.Path({{12.f, 8.f}, {8.75f, 11.25f, 1.f}, {10.75f, 13.25f, 1.f}, {13.5f, 11.25f, 1.f}, {17.f, 14.75f, 1.f}, {12.f, 19.5f, 1.25f},
                    {7.5f, 15.f}}, End(Cap::Point, {-3.f, -1.25f}, {3.f, -1.25f}), round);
            break;

        case Icon::SkillTree:
            p.Solid({{12.f, 1.25f, 0.5f}, {15.75f, 5.f, 0.5f}, {13.f, 7.75f}, {13.f, 11.55f}, {11.f, 11.55f}, {11.f, 7.75f}, {8.25f, 5.f, 0.5f}});
            p.Path({{4.f, 16.5f}, {4.f, 12.5f, 1.5f}, {20.f, 12.5f, 1.5f}, {20.f, 16.5f}}, join, join);
            p.Line(12.f, 12.5f, 12.f, 16.5f, join, join);
            for (const float x : {4.f, 12.f, 20.f}) p.Circle(x, 18.75f, 2.25f);
            break;

        case Icon::Rank:
            // A star over two stripes, as on a sleeve.
            Star(p, 12.f, 5.75f, 4.25f);
            p.Path({{4.f, 17.f}, {12.f, 11.75f}, {20.f, 17.f}});
            p.Path({{4.f, 21.75f}, {12.f, 16.5f}, {20.f, 21.75f}});
            break;

        case Icon::Medal:
            p.Path({{8.9f, 10.1f}, {4.75f, 2.75f}, {19.25f, 2.75f}, {15.1f, 10.1f}}, End(join, {5.1f, -3.1f}), End(join, {5.1f, 3.1f}));
            p.Circle(12.f, 15.25f, 6.f);
            Star(p, 12.f, 15.4f, 3.25f);
            break;

        case Icon::Infinity: {
            // One pass over the middle is whole and the other stops either side of it.
            p.dl->PathClear();
            constexpr int count = 56;
            for (int i = 0; i <= count; ++i) {
                const float a = (static_cast<float>(i) / count - 0.25f) * kTurn;
                const float s = std::sin(a), c = std::cos(a), d = 1.f + s * s;
                p.To(12.f + 9.5f * c / d, 12.f + 14.5f * s * c / d);
            }
            const End over(join, {9.5f, 14.5f});
            p.Stroke(over, over);
            break;
        }

        case Icon::Chart:
            p.Path({{3.f, 3.f}, {3.f, 20.75f, 1.5f}, {21.f, 20.75f}});
            p.Block(6.75f, 12.f, 3.5f, 5.75f, 0.8f);
            p.Block(12.f, 8.f, 3.5f, 9.75f, 0.8f);
            p.Block(17.25f, 3.5f, 3.5f, 14.25f, 0.8f);
            break;

        case Icon::Hourglass:
            p.Line(4.5f, 3.f, 19.5f, 3.f);
            p.Line(4.5f, 21.f, 19.5f, 21.f);
            for (const Pen& half : {p, p.Flipped()})
                half.Path({{6.5f, 3.f}, {6.5f, 7.25f, 1.5f}, {11.f, 12.f, 1.f}, {6.5f, 16.75f, 1.5f}, {6.5f, 21.f}}, join, join);
            p.Solid({{12.f, 14.75f, 0.5f}, {15.25f, 18.f, 0.5f}, {15.25f, 19.f, 0.3f}, {8.75f, 19.f, 0.3f}, {8.75f, 18.f, 0.5f}});
            break;

        case Icon::Calendar:
            p.Rect(3.f, 4.75f, 18.f, 16.25f, 2.5f);
            p.Line(3.f, 9.75f, 21.f, 9.75f, join, join);
            for (const float x : {8.f, 16.f}) p.Line(x, 2.25f, x, 4.75f, round, join);
            // The days run into bars at text size, so there it's only today.
            if (p.Fine(17.f)) {
                for (const float x : {7.5f, 12.f, 16.5f})
                    for (const float y : {13.25f, 17.25f}) p.Dot(x, y, 1.15f);
            } else {
                p.Block(13.f, 13.f, 4.5f, 4.5f, 0.5f);
            }
            break;

        case Icon::Clipboard:
            p.Path({{8.75f, 4.5f}, {4.75f, 4.5f, 2.f}, {4.75f, 21.f, 2.f}, {19.25f, 21.f, 2.f}, {19.25f, 4.5f, 2.f}, {15.25f, 4.5f}}, join, join);
            p.Block(7.75f, 2.f, 8.5f, 5.f, 1.5f);
            for (const float y : {11.5f, 16.25f}) {
                p.Dot(8.75f, y, 1.2f);
                p.Line(12.f, y, 15.5f, y);
            }
            break;

        case Icon::Envelope: {
            const End side(join, {0.f, 1.f});
            p.Rect(2.5f, 4.5f, 19.f, 15.f, 2.5f);
            p.Path({{2.5f, 7.f}, {12.f, 13.5f, 1.5f}, {21.5f, 7.f}}, side, side);
            break;
        }

        case Icon::Bookmark:
            p.Shape({{5.75f, 3.f, 2.f}, {18.25f, 3.f, 2.f}, {18.25f, 21.f, 0.6f}, {12.f, 16.25f, 0.6f}, {5.75f, 21.f, 0.6f}});
            break;

        case Icon::Pin:
            p.Line(7.25f, 3.f, 16.75f, 3.f);
            p.Path({{9.25f, 3.f}, {9.25f, 9.f, 1.f}, {5.5f, 12.5f, 1.f}, {5.5f, 15.f, 0.6f}, {18.5f, 15.f, 0.6f}, {18.5f, 12.5f, 1.f},
                    {14.75f, 9.f, 1.f}, {14.75f, 3.f}}, join, join);
            p.Line(12.f, 15.f, 12.f, 22.f, join, round);
            break;

        case Icon::Cassette: {
            // The reels are holes in one solid window, as rings on their own look like eyes.
            p.Rect(2.f, 3.5f, 20.f, 17.f, 2.25f);
            // Solid shapes only go into each other where the overlap can't show.
            const float lap = p.col >> IM_COL32_A_SHIFT == 255 ? 0.2f : 0.03f;
            if (p.Fine(17.f)) {
                p.Thin().Line(6.f, 7.f, 18.f, 7.f);
                Pen window = p;
                window.stroke = 1.5f * p.unit;
                window.Rect(6.f, 9.75f, 12.f, 4.f, 2.f);
                Pen middle = p;
                middle.stroke = 4.f * p.unit;
                middle.Line(12.f, 10.5f, 12.f, 13.f, cut, cut);
                for (const Pen& half : {p, p.Flipped()}) {
                    half.dl->PathClear();
                    half.To(8.4f, 10.5f - lap);
                    half.To(10.f + lap, 10.5f - lap);
                    half.To(10.f + lap, 13.f + lap);
                    half.To(8.4f, 13.f + lap);
                    half.ArcTo(8.f, 11.75f, 1.25f, 0.2f, -0.2f);
                    half.Fill();
                }
            } else {
                for (const float x : {7.75f, 16.25f}) p.Dot(x, 10.5f, 2.25f);
                p.Line(9.75f, 10.5f, 14.25f, 10.5f, cut, cut);
            }
            p.Solid({{6.5f, 16.5f, 0.3f}, {17.5f, 16.5f, 0.3f}, {18.75f, 19.5f + lap}, {5.25f, 19.5f + lap}});
            break;
        }

        case Icon::Microphone:
            p.Rect(8.75f, 2.25f, 6.5f, 12.f, 3.25f);
            p.Move(4.75f, 10.75f);
            p.ArcTo(12.f, 10.75f, 7.25f, 0.5f, 0.f);
            p.Stroke();
            p.Line(12.f, 18.f, 12.f, 21.75f, join, join);
            p.Line(8.f, 21.75f, 16.f, 21.75f);
            break;

        case Icon::Radio:
            p.Rect(5.5f, 8.f, 13.f, 13.75f, 2.5f);
            p.Line(8.75f, 2.f, 8.75f, 8.f, round, join);
            p.Line(15.f, 5.f, 15.f, 8.f, round, join);
            p.Line(9.25f, 12.25f, 14.75f, 12.25f);
            p.Line(9.25f, 15.5f, 14.75f, 15.5f);
            p.Dot(12.f, 18.5f, 1.f);
            break;

        case Icon::Beacon:
            p.Dot(12.f, 8.f, 2.f);
            p.Path({{7.25f, 21.5f}, {12.f, 11.75f}, {16.75f, 21.5f}});
            p.Line(9.1f, 17.75f, 14.9f, 17.75f, End(join, {-4.75f, 9.75f}), End(join, {4.75f, 9.75f}));
            for (const Pen& half : {p, p.Flipped()}) {
                half.Arc(12.f, 8.f, 5.25f, -0.12f, 0.12f);
                half.Arc(12.f, 8.f, 9.25f, -0.12f, 0.12f);
            }
            break;

        case Icon::Mute:
            p.Shape({{2.5f, 8.75f, 1.f}, {6.5f, 8.75f, 0.5f}, {11.5f, 4.25f, 1.f}, {11.5f, 19.75f, 1.f}, {6.5f, 15.25f, 0.5f}, {2.5f, 15.25f, 1.f}});
            p.Cross(18.5f, 12.f, 2.9f, 2.9f);
            break;

        case Icon::Jump:
            // Someone off the ground with their arms up.
            p.Dot(12.f, 4.25f, 2.25f);
            p.Path({{5.5f, 5.5f}, {8.75f, 9.f}, {15.25f, 9.f}, {18.5f, 5.5f}});
            p.Line(12.f, 9.f, 12.f, 13.f, join, End(Cap::Point, {5.25f, 4.75f}));
            p.Path({{6.75f, 17.75f}, {12.f, 13.f}, {17.25f, 17.75f}});
            p.Line(5.f, 21.75f, 19.f, 21.75f);
            break;

        case Icon::Road:
            for (const Pen& half : {p, p.Flipped()}) half.Line(8.25f, 3.f, 3.f, 21.f);
            p.Line(12.f, 3.5f, 12.f, 5.f);
            p.Line(12.f, 9.5f, 12.f, 12.5f);
            p.Line(12.f, 17.f, 12.f, 21.f);
            break;

        case Icon::Storm:
            Clouds(p, -3.25f, true);
            Zap(p, 12.5f, 17.f, 0.55f);
            break;

        case Icon::Campfire: {
            const End log(join, {17.f, 5.f});
            Fire(p, 12.f, 15.5f, 0.75f);
            p.Line(3.5f, 17.f, 20.5f, 22.f);
            p.Line(20.5f, 17.f, 12.f, 19.5f, round, log);
            p.Line(12.f, 19.5f, 3.5f, 22.f, log, round);
            break;
        }

        case Icon::Wolf:
            p.Shape({{3.75f, 2.25f}, {8.75f, 7.25f}, {15.25f, 7.25f}, {20.25f, 2.25f}, {21.f, 12.f}, {16.75f, 15.75f}, {14.5f, 21.25f, 1.25f},
                     {9.5f, 21.25f, 1.25f}, {7.25f, 15.75f}, {3.f, 12.f}});
            for (const Pen& half : {p, p.Flipped()}) half.Solid({{6.75f, 10.25f, 0.3f}, {10.5f, 12.5f, 0.3f}, {8.25f, 13.5f, 0.6f}});
            p.Solid({{10.f, 17.25f, 0.5f}, {14.f, 17.25f, 0.5f}, {12.f, 19.5f, 0.5f}});
            break;

        case Icon::Horde:
            // The dead walking, arms out.
            for (const Pt at : {Pt{3.f, 0.f}, Pt{10.25f, 1.75f}, Pt{17.5f, 0.f}}) {
                p.Dot(at.x + 0.5f, at.y + 3.75f, 2.1f);
                p.Path({{at.x + 4.25f, at.y + 8.f}, {at.x, at.y + 8.f}, {at.x, at.y + 14.f}}, round, End(Cap::Point, {2.f, 6.75f}));
                p.Path({{at.x + 2.f, at.y + 20.75f}, {at.x, at.y + 14.f}, {at.x - 2.f, at.y + 20.75f}});
            }
            break;

        case Icon::Helicopter:
            p.Move(8.5f, 8.f);
            p.To(12.5f, 8.f);
            p.Curve(15.f, 8.f, 16.f, 10.f, 16.f, 12.f);
            p.Curve(16.f, 15.f, 14.5f, 16.75f, 12.f, 16.75f);
            p.To(6.f, 16.75f);
            p.Curve(4.f, 16.75f, 2.5f, 15.75f, 2.5f, 14.f);
            p.Curve(2.5f, 10.5f, 5.f, 8.f, 8.5f, 8.f);
            p.Close();
            p.Path({{2.75f, 12.75f}, {9.5f, 12.75f, 0.8f}, {9.5f, 8.f}}, End(join, {-1.f, 4.f}), join);
            p.Line(2.5f, 3.5f, 17.5f, 3.5f);
            p.Line(10.f, 3.5f, 10.f, 8.f, join, join);
            p.Line(15.9f, 11.f, 21.5f, 11.f, join, join);
            p.Line(21.5f, 7.5f, 21.5f, 13.5f);
            p.Line(4.f, 21.25f, 15.f, 21.25f);
            p.Line(7.f, 16.75f, 7.f, 21.25f, join, join);
            p.Line(12.f, 16.75f, 12.f, 21.25f, join, join);
            break;

        case Icon::Crate: {
            const End rail(join, {1.f, 0.f}), brace(join, {13.f, 9.f});
            p.Rect(3.f, 3.f, 18.f, 18.f, 1.5f);
            p.Line(3.f, 7.5f, 21.f, 7.5f, join, join);
            p.Line(3.f, 16.5f, 21.f, 16.5f, join, join);
            p.Line(5.5f, 7.5f, 18.5f, 16.5f, rail, rail);
            p.Line(18.5f, 7.5f, 12.f, 12.f, rail, brace);
            p.Line(12.f, 12.f, 5.5f, 16.5f, brace, rail);
            break;
        }

        case Icon::Toolbox:
            p.Rect(2.5f, 8.f, 19.f, 12.5f, 2.f);
            p.Path({{8.f, 8.f}, {8.f, 3.75f, 1.5f}, {16.f, 3.75f, 1.5f}, {16.f, 8.f}}, join, join);
            p.Line(2.5f, 13.5f, 6.f, 13.5f, join, cut);
            p.Line(9.f, 13.5f, 15.f, 13.5f, cut, cut);
            p.Line(18.f, 13.5f, 21.5f, 13.5f, cut, join);
            for (const float x : {6.f, 15.f}) p.Block(x, 11.25f, 3.f, 5.f, 0.6f);
            break;

        case Icon::Binoculars: {
            for (const Pen& half : {p, p.Flipped()}) {
                half.Move(4.75f, 6.f);
                half.To(4.75f, 3.5f);
                half.To(9.25f, 3.5f);
                half.To(10.f, 16.75f);
                half.ArcTo(6.f, 16.75f, 4.f, 0.f, 0.5f);
                half.Close();
                half.Move(2.4f, 14.75f);
                half.Curve(4.5f, 13.25f, 7.75f, 13.25f, 9.89f, 14.75f);
                half.Stroke(End(join, {-2.75f, 13.25f}), End(join, {0.75f, 13.25f}));
            }
            p.Line(9.6f, 9.f, 14.4f, 9.f, join, join);
            break;
        }

        case Icon::Flashlight: {
            const Pen t = p.Tilted(-0.125f);
            t.Shape({{0.25f, 9.75f, 1.f}, {9.25f, 9.75f, 0.5f}, {12.25f, 7.f, 0.6f}, {15.5f, 7.f, 0.8f}, {15.5f, 17.f, 0.8f}, {12.25f, 17.f, 0.6f},
                     {9.25f, 14.25f, 0.5f}, {0.25f, 14.25f, 1.f}});
            t.Line(9.25f, 9.75f, 9.25f, 14.25f, End(Cap::Point, {-1.f, 0.f}, {3.f, -2.75f}), End(Cap::Point, {-1.f, 0.f}, {3.f, 2.75f}));
            t.Line(18.75f, 12.f, 21.75f, 12.f);
            t.Line(18.5f, 7.75f, 20.75f, 6.25f);
            t.Line(18.5f, 16.25f, 20.75f, 17.75f);
            break;
        }

        case Icon::Pistol:
            // Filled, so it sits with the long guns.
            if (p.Fine(20.f)) {
                p.Block(2.f, 4.5f, 20.f, 4.f, 0.6f);
                p.Solid({{3.f, 9.5f}, {20.f, 9.5f}, {20.f, 11.75f, 0.5f}, {11.5f, 11.75f}, {9.75f, 20.5f, 1.f}, {3.5f, 20.5f, 1.f},
                     {5.25f, 12.25f}, {3.f, 10.75f}});
            } else {
                p.Solid({{2.f, 4.5f, 0.6f}, {22.f, 4.5f, 0.6f}, {22.f, 11.f, 0.6f}, {11.65f, 11.f}, {9.75f, 20.5f, 1.f}, {3.5f, 20.5f, 1.f},
                     {5.25f, 12.25f}, {2.f, 10.5f, 0.6f}});
            }
            p.Path({{9.85f, 16.f}, {16.f, 16.f, 1.75f}, {16.f, 11.75f}}, End(join, {-1.75f, 8.75f}), cut);
            break;

        case Icon::Silencer:
            // A pistol with a can on its muzzle that's fatter than its slide.
            p.Solid({{1.f, 7.f, 0.8f}, {13.5f, 7.f}, {13.5f, 11.f, 0.4f}, {7.75f, 11.f, 0.5f}, {6.25f, 19.5f, 0.8f}, {1.25f, 19.5f, 0.8f},
                     {2.75f, 11.5f, 0.8f}, {1.f, 10.25f, 0.5f}});
            p.Path({{6.1f, 14.75f}, {11.25f, 14.75f, 1.5f}, {11.25f, 11.f}}, End(join, {-1.5f, 8.5f}), cut);
            if (p.Fine(20.f)) {
                p.Block(14.5f, 5.5f, 5.25f, 7.f, 0.8f);
                p.Block(20.75f, 5.5f, 2.5f, 7.f, 0.8f);
            } else {
                p.Block(14.75f, 5.5f, 8.5f, 7.f, 0.8f);
            }
            break;

        case Icon::Rifle:
            // Filled like the crossed swords, since an outline this thin closes up at rail size.
            p.Solid({{0.75f, 9.f, 0.6f}, {6.5f, 8.25f}, {8.25f, 8.25f}, {8.25f, 5.f, 0.6f}, {13.f, 5.f, 0.6f}, {13.f, 8.25f},
                     {18.f, 8.25f, 0.4f}, {18.f, 12.5f, 0.4f}, {14.5f, 12.5f},
                     {16.5f, 19.f, 0.6f}, {13.f, 20.f, 0.6f}, {11.f, 12.5f}, {9.75f, 12.5f}, {8.25f, 18.f, 0.6f}, {5.f, 18.f, 0.6f},
                     {6.5f, 12.5f}, {0.75f, 15.25f, 0.6f}});
            p.Line(18.f, 10.25f, 23.f, 10.25f, cut, round);
            p.Line(20.75f, 7.5f, 20.75f, 10.25f, round, join);
            break;

        case Icon::Magazine: {
            // A round on top of a curved box.
            p.Move(5.5f, 1.25f);
            p.To(12.f, 1.25f);
            p.Curve(14.25f, 1.25f, 16.5f, 2.f, 17.5f, 3.25f);
            p.Curve(16.5f, 4.5f, 14.25f, 5.25f, 12.f, 5.25f);
            p.To(5.5f, 5.25f);
            p.Fill();
            const auto piece = [&](float from, float to, float wider) {
                p.dl->PathClear();
                p.ArcTo(37.f, 6.5f, 32.f + wider, 0.5f - from, 0.5f - to);
                p.ArcTo(37.f, 6.5f, 22.f - wider, 0.5f - to, 0.5f - from);
                p.Fill();
            };
            piece(0.f, 0.069f, 0.f);
            piece(0.0755f, 0.09f, 0.6f);
            break;
        }

        case Icon::Molotov:
            p.Shape({{9.75f, 10.f}, {9.75f, 12.f}, {6.5f, 14.5f, 1.5f}, {6.5f, 21.75f, 1.5f}, {17.5f, 21.75f, 1.5f}, {17.5f, 14.5f, 1.5f},
                     {14.25f, 12.f}, {14.25f, 10.f}});
            p.Line(6.5f, 17.5f, 17.5f, 17.5f, join, join);
            p.Move(13.f, 0.75f);
            p.Curve(13.25f, 2.5f, 15.5f, 3.25f, 15.5f, 5.25f);
            p.Curve(15.5f, 7.f, 14.f, 7.75f, 12.f, 7.75f);
            p.Curve(10.f, 7.75f, 8.5f, 7.f, 8.5f, 5.25f);
            p.Curve(8.5f, 3.25f, 12.25f, 3.5f, 13.f, 0.75f);
            p.Fill();
            break;

        case Icon::Trap:
            // Two jaws on a hinge at each side, with the teeth of one between the teeth of the other.
            p.Arc(12.f, 12.f, 9.f, 0.55f, 0.95f);
            p.Arc(12.f, 12.f, 9.f, 0.05f, 0.45f);
            p.Solid({{5.2f, 7.6f}, {9.f, 4.5f}, {7.25f, 12.25f, 0.3f}});
            p.Solid({{9.75f, 4.2f}, {14.25f, 4.2f}, {12.f, 12.25f, 0.3f}});
            p.Solid({{15.f, 4.5f}, {18.8f, 7.6f}, {16.75f, 12.25f, 0.3f}});
            p.Solid({{7.5f, 18.75f}, {11.5f, 20.1f}, {9.6f, 11.75f, 0.3f}});
            p.Solid({{12.5f, 20.1f}, {16.5f, 18.75f}, {14.4f, 11.75f, 0.3f}});
            p.Dot(2.75f, 12.f, 1.75f);
            p.Dot(21.25f, 12.f, 1.75f);
            break;

        case Icon::Syringe: {
            const Pen t = p.Tilted(-0.125f);
            t.Line(-1.25f, 12.f, 5.5f, 12.f, round, join);
            t.Rect(5.5f, 8.75f, 11.f, 6.5f, 1.25f);
            t.Line(16.5f, 12.f, 22.f, 12.f, join, join);
            t.Line(22.f, 8.75f, 22.f, 15.25f);
            // How full it is.
            if (p.Fine(20.f)) t.Block(7.25f, 10.5f, 5.5f, 3.f, 0.5f);
            break;
        }

        case Icon::Engine:
            p.Shape({{6.5f, 9.f, 1.f}, {14.f, 9.f, 0.8f}, {17.25f, 12.f, 0.8f}, {17.25f, 19.25f, 1.f}, {9.5f, 19.25f, 0.8f}, {6.5f, 16.5f, 0.8f}});
            p.Line(7.5f, 4.75f, 14.f, 4.75f);
            p.Line(10.75f, 4.75f, 10.75f, 9.f, join, join);
            p.Line(2.5f, 9.5f, 2.5f, 16.f);
            p.Line(2.5f, 12.75f, 6.5f, 12.75f, join, join);
            p.Line(21.5f, 12.f, 21.5f, 19.f);
            p.Line(17.25f, 15.5f, 21.5f, 15.5f, join, join);
            break;

        case Icon::Exhaust:
            p.Path({{2.75f, 3.5f}, {2.75f, 16.f, 1.75f}, {6.25f, 16.f}}, round, join);
            p.Rect(6.25f, 11.5f, 10.5f, 9.f, 2.f);
            p.Line(10.f, 11.5f, 10.f, 20.5f, join, join);
            p.Line(16.75f, 16.f, 21.5f, 16.f, join, round);
            p.Dot(20.5f, 11.75f, 1.4f);
            p.Dot(16.75f, 7.75f, 1.8f);
            p.Dot(20.25f, 4.f, 2.25f);
            break;

        case Icon::FuelTank:
            // The cap sits to one side, so it doesn't read as a bottle.
            p.Rect(2.25f, 8.f, 19.5f, 12.5f, 3.f);
            p.Line(7.f, 4.f, 7.f, 8.f, join, join);
            p.Line(4.75f, 4.f, 9.25f, 4.f);
            p.Move(13.25f, 10.5f);
            p.Curve(13.75f, 12.f, 15.5f, 12.75f, 15.5f, 14.9f);
            p.Curve(15.5f, 16.4f, 14.5f, 17.4f, 13.25f, 17.4f);
            p.Curve(12.f, 17.4f, 11.f, 16.4f, 11.f, 14.9f);
            p.Curve(11.f, 12.75f, 12.75f, 12.f, 13.25f, 10.5f);
            p.Fill();
            break;

        case Icon::Frame: {
            // A motorbike with nothing on it, the bare frame in bold over two thin wheels.
            const Pen thin = p.Thin();
            thin.Arc(4.5f, 17.25f, 3.25f, 0.1f, 0.9f);
            thin.Arc(19.5f, 17.25f, 3.25f, 0.79f, 1.6f);
            p.Line(14.25f, 4.f, 19.5f, 17.25f);
            p.Path({{1.75f, 7.25f}, {7.25f, 9.f}, {15.44f, 7.f}}, round, End(join, {5.25f, 13.25f}));
            p.Path({{7.25f, 9.f}, {9.75f, 17.25f}, {14.f, 17.25f}, {15.44f, 7.f}}, End(Cap::Point, {-5.5f, -1.75f}, {8.19f, -2.f}),
                   End(Cap::Point, {-8.19f, 2.f}, {5.25f, 13.25f}));
            p.Line(4.5f, 17.25f, 9.75f, 17.25f, round, End(Cap::Point, {-2.5f, -8.25f}, {1.f, 0.f}));
            break;
        }

        case Icon::Tyre: {
            Pen thick = p;
            thick.stroke = p.stroke * 1.75f;
            thick.Circle(12.f, 12.f, 8.25f);
            // The spokes and the hub in one, out to the rim's edge, and into it where the overlap can't show.
            const float rim = p.col >> IM_COL32_A_SHIFT == 255 ? 18.7f : 18.47f;
            p.dl->PathClear();
            for (int i = 0; i < 5; ++i) {
                const Pen spoke = p.Tilted(static_cast<float>(i) * 0.2f - 0.25f);
                spoke.To(rim, 11.f);
                spoke.To(rim, 13.f);
                p.Tilted(static_cast<float>(i) * 0.2f - 0.15f).To(14.1f, 12.f);
            }
            p.Fill();
            break;
        }

        case Icon::Suspension:
            p.Circle(12.f, 3.25f, 1.75f);
            p.Circle(12.f, 20.75f, 1.75f);
            p.Line(6.5f, 7.f, 17.5f, 7.f);
            p.Line(6.75f, 11.5f, 17.25f, 9.5f);
            p.Line(6.75f, 14.5f, 17.25f, 12.5f);
            p.Line(6.5f, 17.f, 17.5f, 17.f);
            break;

        case Icon::Nitrous:
            p.Rect(6.5f, 7.75f, 11.f, 14.f, 4.25f);
            p.Line(12.f, 3.25f, 12.f, 7.75f, join, join);
            p.Line(8.5f, 3.25f, 15.5f, 3.25f);
            Zap(p, 12.f, 14.75f, 0.45f);
            break;

        case Icon::Saddlebag:
            p.Path({{6.f, 8.5f}, {6.f, 4.f, 2.5f}, {18.f, 4.f, 2.5f}, {18.f, 8.5f}}, join, join);
            for (const Pen& half : {p, p.Flipped()}) {
                half.Rect(2.25f, 8.5f, 7.75f, 12.25f, 2.f);
                half.Line(2.25f, 13.f, 10.f, 13.f, join, join);
                half.Line(6.125f, 13.f, 6.125f, 16.5f, join, round);
            }
            break;

        case Icon::Headlight:
            p.dl->PathClear();
            p.ArcTo(10.5f, 12.f, 8.f, 0.25f, 0.75f);
            p.Curve(13.f, 8.5f, 13.f, 15.5f, 10.5f, 20.f);
            p.Close();
            p.Line(16.f, 6.f, 21.5f, 6.f);
            p.Line(16.f, 12.f, 21.5f, 12.f);
            p.Line(16.f, 18.f, 21.5f, 18.f);
            break;

        case Icon::Handlebars:
            // Seen from in front, on top of the forks.
            p.Path({{6.5f, 5.f}, {8.5f, 5.f, 1.25f}, {10.f, 8.5f, 1.25f}, {14.f, 8.5f, 1.25f}, {15.5f, 5.f, 1.25f}, {17.5f, 5.f}}, cut, cut);
            p.Line(12.f, 8.5f, 12.f, 13.f, join, join);
            p.Line(6.5f, 13.f, 17.5f, 13.f);
            for (const Pen& half : {p, p.Flipped()}) {
                half.Block(1.f, 3.f, 5.5f, 4.f, 1.25f);
                half.Line(8.5f, 13.f, 8.5f, 21.5f, join, round);
            }
            break;

        case Icon::Jerrycan:
            p.Shape({{4.f, 7.25f, 1.5f}, {14.f, 7.25f, 1.f}, {20.f, 11.5f, 1.f}, {20.f, 21.5f, 2.f}, {4.f, 21.5f, 2.f}});
            p.Path({{6.f, 7.25f}, {6.f, 3.25f, 1.25f}, {12.5f, 3.25f, 1.25f}, {12.5f, 7.25f}}, join, join);
            p.Line(17.25f, 5.f, 20.75f, 7.5f);
            p.Cross(12.f, 14.75f, 3.25f, 3.25f);
            break;

        case Icon::SprayCan:
            p.Shape({{3.5f, 10.5f, 3.5f}, {14.5f, 10.5f, 3.5f}, {14.5f, 21.5f, 1.5f}, {3.5f, 21.5f, 1.5f}});
            p.Line(3.5f, 15.f, 14.5f, 15.f, join, join);
            p.Block(6.5f, 4.f, 5.f, 4.25f, 1.f);
            p.Dot(14.5f, 5.75f, 1.f);
            for (const float y : {3.75f, 7.75f}) p.Dot(17.75f, y, 1.f);
            for (const float y : {2.f, 5.75f, 9.5f}) p.Dot(21.f, y, 1.f);
            break;

        case Icon::Decal:
            p.Shape({{3.f, 3.f, 2.5f}, {21.f, 3.f, 2.5f}, {21.f, 13.5f, 0.8f}, {13.5f, 21.f, 0.8f}, {3.f, 21.f, 2.5f}});
            p.Path({{21.f, 13.5f}, {13.5f, 13.5f, 2.f}, {13.5f, 21.f}}, End(Cap::Point, {0.f, -1.f}, {-1.f, 1.f}),
                   End(Cap::Point, {-1.f, 0.f}, {1.f, -1.f}));
            Star(p, 9.5f, 9.75f, 4.f);
            break;

        case Icon::Ring:
            // The band stops either side of the stone.
            p.Arc(12.f, 15.f, 6.5f, -0.13f, 0.63f);
            p.Solid({{8.75f, 1.25f, 0.5f}, {15.25f, 1.25f, 0.5f}, {17.75f, 4.5f, 0.5f}, {12.f, 10.25f, 0.5f}, {6.25f, 4.5f, 0.5f}});
            break;

        case Icon::Amulet:
            p.Shape({{12.f, 10.75f, 0.6f}, {17.25f, 16.25f, 0.6f}, {12.f, 22.f, 0.6f}, {6.75f, 16.25f, 0.6f}});
            if (p.Fine(18.f)) p.Dot(12.f, 16.3f, 1.4f);
            for (const Pen& half : {p, p.Flipped()}) {
                half.Move(3.5f, 2.25f);
                half.Curve(3.5f, 7.5f, 5.5f, 11.f, 9.375f, 13.5f);
                half.Stroke(round, End(join, {-5.25f, 5.5f}));
            }
            break;

        case Icon::Helmet:
            p.Move(4.f, 17.25f);
            p.ArcTo(12.f, 10.5f, 8.f, 0.5f, 1.f);
            p.To(20.f, 17.25f);
            p.To(12.f, 21.75f);
            p.Close();
            if (p.Fine(18.f)) p.Line(12.f, 2.5f, 12.f, 6.75f, join, round);
            p.Solid({{6.75f, 9.f, 0.4f}, {12.f, 10.75f}, {17.25f, 9.f, 0.4f}, {17.f, 12.f, 0.6f}, {13.25f, 13.75f}, {13.25f, 18.25f, 0.4f},
                     {10.75f, 18.25f, 0.4f}, {10.75f, 13.75f}, {7.f, 12.f, 0.6f}});
            break;

        case Icon::Mask:
            p.Move(12.f, 8.f);
            p.Curve(15.f, 6.f, 19.f, 5.5f, 21.75f, 6.5f);
            p.Curve(22.f, 12.5f, 20.f, 18.f, 16.f, 18.f);
            p.Curve(14.f, 18.f, 13.25f, 15.25f, 12.f, 15.25f);
            p.Curve(10.75f, 15.25f, 10.f, 18.f, 8.f, 18.f);
            p.Curve(4.f, 18.f, 2.f, 12.5f, 2.25f, 6.5f);
            p.Curve(5.f, 5.5f, 9.f, 6.f, 12.f, 8.f);
            p.Close();
            for (const Pen& half : {p, p.Flipped()}) half.Oval(7.25f, 11.5f, 2.1f, 1.5f, 0.05f);
            break;

        case Icon::Monolith: {
            // A standing stone split from its top.
            const End ground(join, {1.f, 0.f}), split(Cap::Point, {-3.f, -4.5f}, {3.25f, -2.f});
            p.Line(2.5f, 21.f, 21.5f, 21.f);
            p.Path({{6.25f, 21.f}, {5.f, 9.75f}, {9.5f, 1.75f}, {12.5f, 6.25f}, {15.75f, 4.25f}, {19.f, 10.75f}, {17.75f, 21.f}}, ground, ground);
            if (p.Fine(18.f))
                p.Path({{12.5f, 6.25f}, {10.f, 11.f}, {13.75f, 13.25f}, {11.75f, 17.25f}}, split, round);
            else
                p.Path({{12.5f, 6.25f}, {10.5f, 11.f}, {13.f, 15.5f}}, split, round);
            break;
        }

        case Icon::Chest:
            p.Shape({{3.f, 4.5f, 5.f}, {21.f, 4.5f, 5.f}, {21.f, 20.f, 1.5f}, {3.f, 20.f, 1.5f}});
            p.Line(3.f, 11.f, 10.f, 11.f, join, cut);
            p.Line(14.f, 11.f, 21.f, 11.f, cut, join);
            p.Block(10.f, 9.25f, 4.f, 5.5f, 1.f);
            break;

        case Icon::Door:
            // The leaf swung open towards you, with the frame behind it.
            p.Shape({{5.25f, 4.75f, 0.8f}, {13.75f, 2.25f, 0.8f}, {13.75f, 21.75f, 0.8f}, {5.25f, 19.25f, 0.8f}});
            p.Path({{13.75f, 4.75f}, {18.75f, 4.75f, 1.5f}, {18.75f, 19.25f}}, join, join);
            p.Line(13.75f, 19.25f, 21.75f, 19.25f, join, round);
            p.Line(2.25f, 19.25f, 5.25f, 19.25f, round, join);
            p.Dot(10.25f, 12.f, 1.3f);
            break;

        case Icon::Prism: {
            const End girdle(join, {1.f, 0.f});
            p.Shape({{7.f, 3.25f, 0.8f}, {17.f, 3.25f, 0.8f}, {21.75f, 9.25f}, {12.f, 21.25f, 0.8f}, {2.25f, 9.25f}});
            p.Line(2.25f, 9.25f, 21.75f, 9.25f, End(Cap::Point, {4.75f, -6.f}, {9.75f, 12.f}), End(Cap::Point, {-4.75f, -6.f}, {-9.75f, 12.f}));
            if (p.Fine(18.f)) p.Path({{8.f, 9.25f}, {12.f, 16.f}, {16.f, 9.25f}}, girdle, girdle);
            break;
        }

        case Icon::Shard:
            p.Shape({{14.75f, 1.75f}, {21.f, 8.75f}, {15.5f, 22.f}, {9.f, 10.75f}});
            p.Path({{9.f, 10.75f}, {14.5f, 12.f}, {21.f, 8.75f}}, End(Cap::Point, {5.75f, -9.f}, {6.5f, 11.25f}),
                   End(Cap::Point, {-6.25f, -7.f}, {-5.5f, 13.25f}));
            p.Solid({{5.5f, 12.5f}, {9.f, 17.f}, {6.75f, 22.f}, {3.f, 17.f}});
            p.Solid({{5.f, 3.75f}, {7.75f, 6.75f}, {3.75f, 9.f}});
            break;

        case Icon::Relic:
            p.Line(8.f, 2.75f, 16.f, 2.75f);
            p.Move(9.75f, 2.75f);
            p.To(9.75f, 6.75f);
            p.Curve(6.5f, 5.75f, 3.25f, 7.75f, 3.25f, 11.5f);
            p.Curve(3.25f, 15.5f, 8.f, 18.75f, 12.f, 21.75f);
            p.Curve(16.f, 18.75f, 20.75f, 15.5f, 20.75f, 11.5f);
            p.Curve(20.75f, 7.75f, 17.5f, 5.75f, 14.25f, 6.75f);
            p.To(14.25f, 2.75f);
            p.Stroke(join, join);
            p.Solid({{6.25f, 11.75f, 0.5f}, {17.75f, 11.75f, 0.5f}, {16.f, 15.f, 0.8f}, {12.f, 18.25f, 0.5f}, {8.f, 15.f, 0.8f}});
            break;

        case Icon::Dna: {
            // One strand is whole and the other stops either side of it where they cross.
            const auto across = [](float y) { return 5.75f * std::cos((y - 2.f) / 20.f * kTurn); };
            const auto strand = [&](const Pen& s, float from, float to, End start, End end) {
                s.dl->PathClear();
                constexpr int count = 24;
                for (int i = 0; i <= count; ++i) {
                    const float y = from + (to - from) * static_cast<float>(i) / count;
                    s.To(12.f + across(y), y);
                }
                s.Stroke(start, end);
            };
            const End up(join, {1.81f, 1.f}), down(join, {-1.81f, 1.f});
            strand(p, 2.f, 22.f, round, round);
            const Pen under = p.Flipped();
            strand(under, 2.f, 7.f, round, up);
            strand(under, 7.f, 17.f, up, down);
            strand(under, 17.f, 22.f, down, round);
            if (p.Fine()) {
                const auto rung = [&](float y, float lean) {
                    p.Line(12.f - across(y), y, 12.f + across(y), y, End(join, {lean, 1.f}), End(join, {-lean, 1.f}));
                };
                rung(3.75f, 1.15f);
                rung(10.25f, 1.15f);
                rung(13.75f, -1.15f);
                rung(20.25f, -1.15f);
            } else {
                p.Line(6.25f, 12.f, 17.75f, 12.f, join, join);
            }
            break;
        }

        case Icon::Scroll:
            p.Path({{18.5f, 16.5f}, {18.5f, 2.75f, 2.5f}, {2.75f, 2.75f, 2.5f}, {2.75f, 8.5f, 0.8f}, {7.75f, 8.5f}}, join, join);
            p.Path({{7.75f, 2.75f}, {7.75f, 21.25f, 2.5f}, {21.25f, 21.25f, 2.5f}, {21.25f, 16.5f, 0.8f}, {12.5f, 16.5f, 0.8f}, {12.5f, 21.25f}}, join, join);
            p.Line(11.75f, 7.f, 14.5f, 7.f);
            p.Line(11.75f, 11.5f, 14.5f, 11.5f);
            break;

        case Icon::Ghost:
            p.Shape({{4.25f, 2.5f, 7.75f}, {19.75f, 2.5f, 7.75f}, {19.75f, 21.5f}, {15.875f, 18.f, 1.5f}, {12.f, 21.5f, 1.5f}, {8.125f, 18.f, 1.5f},
                     {4.25f, 21.5f}});
            for (const float x : {9.f, 15.f}) p.Dot(x, 10.5f, 1.6f);
            break;

        case Icon::Wings:
            // Filled feathers, since outlined wings look like leaves at rail size.
            for (const Pen& half : {p, p.Flipped()}) {
                half.Move(10.75f, 11.5f);
                half.Curve(9.75f, 7.f, 6.5f, 4.25f, 1.25f, 4.f);
                half.Curve(1.75f, 8.25f, 5.f, 10.75f, 10.75f, 11.5f);
                half.Fill();
                half.Move(10.75f, 13.25f);
                half.Curve(7.5f, 13.f, 4.75f, 12.f, 2.75f, 10.25f);
                half.Curve(3.25f, 14.f, 6.5f, 16.25f, 10.75f, 16.5f);
                half.Fill();
                half.Move(10.75f, 18.f);
                half.Curve(8.75f, 18.f, 6.75f, 17.5f, 5.25f, 16.5f);
                half.Curve(6.f, 19.25f, 8.25f, 20.75f, 10.75f, 20.75f);
                half.Fill();
            }
            break;

        case Icon::Saucer: {
            const End rim(join, {1.f, -0.27f});
            p.dl->PathClear();
            p.ArcTo(12.f, 14.75f, 10.f, 4.5f, 0.f, 1.f);
            p.Close();
            p.Move(6.5f, 10.99f);
            p.Curve(6.5f, 6.f, 8.75f, 3.5f, 12.f, 3.5f);
            p.Curve(15.25f, 3.5f, 17.5f, 6.f, 17.5f, 10.99f);
            p.Stroke(rim, End(join, {1.f, 0.27f}));
            for (const float x : {7.f, 12.f, 17.f}) p.Dot(x, 14.75f, 1.25f);
            break;
        }

        case Icon::Alien:
            p.Move(12.f, 2.f);
            p.Curve(17.25f, 2.f, 20.5f, 5.25f, 20.5f, 9.75f);
            p.Curve(20.5f, 15.f, 15.5f, 22.f, 12.f, 22.f);
            p.Curve(8.5f, 22.f, 3.5f, 15.f, 3.5f, 9.75f);
            p.Curve(3.5f, 5.25f, 6.75f, 2.f, 12.f, 2.f);
            p.Close();
            for (const Pen& half : {p, p.Flipped()}) half.Oval(8.f, 11.75f, 2.9f, 1.8f, 0.11f);
            if (p.Fine()) p.Thin().Line(11.f, 18.f, 13.f, 18.f);
            break;

        case Icon::Raygun:
            p.Rect(1.75f, 5.f, 8.5f, 8.f, 3.f);
            p.Solid({{2.5f, 0.5f, 0.4f}, {8.5f, 4.f}, {4.25f, 4.f}});
            p.Path({{3.75f, 13.f}, {2.25f, 21.f, 1.25f}, {7.25f, 21.f, 1.25f}, {8.5f, 13.f}}, End(join, {1.f, 0.f}), End(join, {1.f, 0.f}));
            // Rings that get smaller along the barrel, down to a ball.
            if (p.Fine(18.f)) {
                p.Line(10.25f, 9.f, 13.75f, 9.f, join, join);
                p.Line(13.75f, 5.25f, 13.75f, 12.75f);
                p.Line(13.75f, 9.f, 17.5f, 9.f, join, join);
                p.Line(17.5f, 6.75f, 17.5f, 11.25f);
                p.Line(17.5f, 9.f, 19.75f, 9.f, join, cut);
            } else {
                p.Line(10.25f, 9.f, 14.75f, 9.f, join, join);
                p.Line(14.75f, 5.5f, 14.75f, 12.5f);
                p.Line(14.75f, 9.f, 19.75f, 9.f, join, cut);
            }
            p.Dot(21.25f, 9.f, 1.6f);
            break;

        case Icon::Cow:
            p.Rect(4.75f, 14.5f, 14.5f, 7.25f, 3.f);
            p.Path({{6.25f, 14.92f}, {6.25f, 7.f, 2.f}, {17.75f, 7.f, 2.f}, {17.75f, 14.92f}}, End(join, {1.f, -0.6f}), End(join, {1.f, 0.6f}));
            for (const Pen& half : {p, p.Flipped()}) {
                half.Oval(2.75f, 9.75f, 2.25f, 1.5f, 0.05f);
                half.Path({{8.75f, 7.f}, {8.25f, 5.f, 1.f}, {5.5f, 4.25f, 1.5f}, {5.5f, 1.75f}}, End(join, {1.f, 0.f}), round);
                half.Dot(9.5f, 11.f, 1.25f);
                half.Dot(9.25f, 18.125f, 1.25f);
            }
            break;

        case Icon::Brain: {
            p.Move(12.f, 5.25f);
            p.Curve(11.f, 1.75f, 6.75f, 1.75f, 6.4f, 5.75f);
            p.Curve(2.75f, 6.25f, 1.f, 10.25f, 3.6f, 12.5f);
            p.Curve(1.75f, 15.5f, 3.5f, 18.5f, 6.6f, 18.25f);
            p.Curve(7.25f, 22.f, 11.f, 22.f, 12.f, 19.f);
            p.Curve(13.f, 22.f, 16.75f, 22.f, 17.4f, 18.25f);
            p.Curve(20.5f, 18.5f, 22.25f, 15.5f, 20.4f, 12.5f);
            p.Curve(23.f, 10.25f, 21.25f, 6.25f, 17.6f, 5.75f);
            p.Curve(17.25f, 1.75f, 13.f, 1.75f, 12.f, 5.25f);
            p.Close();
            p.Line(12.f, 5.25f, 12.f, 19.f, End(Cap::Point, {1.f, -3.5f}), End(Cap::Point, {1.f, 3.f}));
            for (const Pen& half : {p, p.Flipped()}) {
                half.Move(3.6f, 12.5f);
                half.Curve(5.5f, 13.75f, 8.f, 12.75f, 8.25f, 10.25f);
                half.Stroke(End(Cap::Point, {-2.6f, -2.25f}, {-1.85f, 3.f}), round);
            }
            break;
        }

        case Icon::Jetpack:
            for (const Pen& half : {p, p.Flipped()}) {
                half.Rect(3.25f, 2.25f, 6.25f, 11.5f, 3.f);
                half.Move(6.375f, 23.25f);
                half.Curve(4.75f, 21.75f, 4.f, 20.25f, 4.f, 18.5f);
                half.Curve(4.f, 17.f, 5.f, 16.25f, 6.375f, 16.25f);
                half.Curve(7.75f, 16.25f, 8.75f, 17.f, 8.75f, 18.5f);
                half.Curve(8.75f, 20.25f, 8.f, 21.75f, 6.375f, 23.25f);
                half.Fill();
            }
            p.Line(9.5f, 6.f, 14.5f, 6.f, join, join);
            p.Line(9.5f, 10.f, 14.5f, 10.f, join, join);
            break;

        case Icon::Probe:
            p.Circle(12.f, 11.f, 5.5f);
            p.Dot(12.f, 11.f, 2.f);
            p.Line(12.f, 16.5f, 12.f, 21.f, join, round);
            for (const Pen& half : {p, p.Flipped()}) {
                half.Line(8.11f, 7.11f, 5.5f, 4.5f, join, cut);
                half.Dot(4.25f, 3.25f, 1.75f);
                half.Path({{7.81f, 14.58f}, {4.25f, 17.5f}, {6.25f, 22.25f}}, End(join, {1.f, 1.17f}), round);
            }
            break;

        case Icon::Psychic:
            p.Move(4.f, 21.75f);
            p.To(4.f, 16.5f);
            p.Curve(2.5f, 14.75f, 1.75f, 12.5f, 1.75f, 10.f);
            p.Curve(1.75f, 5.75f, 4.25f, 3.f, 7.75f, 3.f);
            p.Curve(11.25f, 3.f, 13.f, 5.5f, 13.f, 9.f);
            p.To(14.5f, 12.75f);
            p.To(13.f, 13.25f);
            p.To(13.f, 17.75f);
            p.To(9.75f, 17.75f);
            p.To(9.75f, 21.75f);
            p.Stroke();
            p.Dot(7.25f, 8.75f, 2.f);
            p.Arc(7.25f, 8.75f, 10.5f, -0.1f, 0.03f);
            p.Arc(7.25f, 8.75f, 14.75f, -0.09f, 0.03f);
            break;

        case Icon::Abduct:
            p.Move(1.75f, 5.5f);
            p.Curve(3.f, 4.25f, 5.25f, 3.75f, 7.5f, 3.6f);
            p.Curve(8.f, 0.25f, 16.f, 0.25f, 16.5f, 3.6f);
            p.Curve(18.75f, 3.75f, 21.f, 4.25f, 22.25f, 5.5f);
            p.Curve(19.5f, 7.75f, 4.5f, 7.75f, 1.75f, 5.5f);
            p.Fill();
            for (const Pen& half : {p, p.Flipped()}) half.Line(6.5f, 10.f, 2.75f, 21.75f);
            p.Dot(12.f, 11.25f, 1.75f);
            p.Path({{8.75f, 12.75f}, {12.f, 15.25f}, {15.25f, 12.75f}});
            p.Line(12.f, 15.25f, 12.f, 18.f, End(Cap::Point, {3.25f, -2.5f}), End(Cap::Point, {2.f, 3.75f}));
            p.Path({{10.f, 21.75f}, {12.f, 18.f}, {14.f, 21.75f}});
            break;

        case Icon::Hologram: {
            // Someone in the light of a projector, cut by a scan line.
            const auto slice = [&](float from, float to) {
                const float a = std::asin((from - 16.f) / 5.5f) / kTurn, b = std::asin((to - 16.f) / 5.5f) / kTurn;
                p.dl->PathClear();
                p.ArcTo(12.f, 16.f, 6.f, 5.5f, a, b);
                p.ArcTo(12.f, 16.f, 6.f, 5.5f, 0.5f - b, 0.5f - a);
                p.Fill();
            };
            p.Dot(12.f, 5.5f, 3.75f);
            if (p.Fine(20.f)) {
                slice(10.5f, 13.f);
                slice(14.25f, 16.75f);
            } else {
                slice(10.5f, 16.75f);
            }
            for (const Pen& half : {p, p.Flipped()}) half.Thin().Line(1.25f, 4.f, 4.f, 18.f);
            p.Oval(12.f, 20.75f, 7.5f, 1.75f);
            break;
        }

        case Icon::Turret:
            p.Line(1.75f, 20.25f, 20.f, 20.25f);
            p.Move(3.f, 20.25f);
            p.ArcTo(9.5f, 14.5f, 6.5f, 0.5f, 1.f);
            p.To(16.f, 20.25f);
            p.Stroke(join, join);
            p.Line(13.76f, 9.61f, 20.36f, 5.8f, End(join, {4.89f, 4.26f}), round);
            p.Line(15.88f, 13.29f, 22.49f, 9.49f, End(join, {1.21f, 6.38f}), round);
            p.Dot(9.5f, 14.5f, 1.75f);
            break;

        case Icon::Smg:
            p.Solid({{6.f, 6.5f, 0.6f}, {18.5f, 6.5f, 0.6f}, {18.5f, 11.5f, 0.6f}, {16.5f, 11.5f}, {17.5f, 21.75f, 0.6f},
                     {13.75f, 21.75f, 0.6f}, {12.75f, 11.5f},
                     {10.75f, 11.5f}, {9.5f, 17.75f, 0.8f}, {5.75f, 17.75f, 0.8f}, {7.25f, 11.5f}, {6.f, 11.5f, 0.6f}});
            p.Line(18.5f, 9.f, 21.75f, 9.f, cut, round);
            p.Line(17.f, 4.f, 17.f, 6.5f, round, cut);
            p.Path({{6.f, 7.75f}, {2.f, 7.75f, 0.8f}, {2.f, 14.f}}, cut, round);
            break;

        case Icon::Shotgun:
            p.Solid({{0.75f, 11.25f, 0.6f}, {5.75f, 7.5f}, {11.f, 7.5f, 0.4f}, {11.f, 13.f, 0.4f}, {7.f, 13.f}, {5.25f, 14.25f},
                     {0.75f, 17.5f, 0.6f}});
            p.Line(11.f, 8.5f, 23.25f, 8.5f, cut, cut);
            p.Block(12.25f, 10.75f, 6.5f, 4.25f, 0.8f);
            p.Line(18.75f, 11.75f, 21.75f, 11.75f, cut, cut);
            break;

        case Icon::Sniper:
            p.Solid({{0.5f, 12.f, 0.6f}, {5.f, 10.25f}, {14.f, 10.25f, 0.4f}, {14.f, 13.5f, 0.4f}, {9.f, 13.5f}, {6.5f, 15.f}, {0.75f, 18.f, 0.6f}});
            p.Line(14.f, 11.5f, 21.f, 11.5f, cut, cut);
            p.Block(21.f, 9.75f, 2.5f, 3.5f, 0.5f);
            p.Solid({{3.5f, 4.5f, 0.5f}, {5.75f, 5.f}, {11.f, 5.f}, {13.f, 4.f, 0.5f}, {15.f, 4.f, 0.5f}, {15.f, 8.5f, 0.5f},
                     {13.f, 8.5f, 0.5f}, {11.f, 7.5f}, {10.f, 7.5f}, {10.f, 10.25f},
                     {7.5f, 10.25f}, {7.5f, 7.5f}, {5.75f, 7.5f}, {3.5f, 8.f, 0.5f}});
            p.Solid({{16.25f, 12.5f}, {18.75f, 12.5f}, {21.5f, 19.75f, 0.6f}, {19.25f, 19.75f, 0.6f}, {17.5f, 15.f}, {15.75f, 19.75f, 0.6f},
                     {13.5f, 19.75f, 0.6f}});
            break;

        case Icon::Launcher:
            // The drum stands out above and below the barrel.
            p.Solid({{0.5f, 9.f, 0.6f}, {4.f, 7.f}, {7.f, 7.f}, {7.f, 8.f}, {15.75f, 8.f}, {15.75f, 7.f}, {20.75f, 7.f}, {20.75f, 5.75f, 0.5f},
                     {23.5f, 5.75f, 0.5f}, {23.5f, 13.25f, 0.5f}, {20.75f, 13.25f, 0.5f}, {20.75f, 12.f}, {15.75f, 12.f},
                     {15.75f, 11.f}, {7.f, 11.f}, {7.f, 15.f}, {7.75f, 17.25f},
                     {6.75f, 22.f, 0.8f}, {3.f, 22.f, 0.8f}, {4.25f, 13.f}, {0.5f, 15.25f, 0.6f}});
            p.Block(8.f, 2.5f, 6.75f, 4.5f, 1.f);
            p.Block(8.f, 12.f, 6.75f, 4.5f, 1.f);
            p.Line(18.25f, 12.f, 18.25f, 18.25f, cut, round);
            break;

        case Icon::Revolver: {
            const bool fine = p.Fine();
            p.Move(2.25f, 3.f);
            p.To(4.25f, 2.75f);
            p.To(5.75f, 4.5f);
            p.To(22.75f, 4.5f);
            p.To(22.75f, 7.75f);
            p.To(19.5f, 7.75f);
            p.To(19.5f, 10.f);
            p.To(15.75f, 10.f);
            if (fine) {
                p.To(15.75f, 6.25f);
                p.To(8.f, 6.25f);
            } else {
                p.To(15.f, 10.f);
                p.To(15.f, 12.75f);
            }
            p.To(8.f, 12.75f);
            p.Curve(7.f, 15.5f, 7.5f, 18.f, 8.75f, 21.f);
            p.To(3.f, 21.f);
            p.Curve(1.5f, 17.f, 2.f, 13.f, 4.f, 10.f);
            p.To(4.f, 6.f);
            p.Fill();
            if (fine) p.Block(9.f, 7.25f, 5.75f, 5.5f, 0.8f);
            p.Path({{7.6f, 17.f}, {12.5f, 17.f, 1.75f}, {12.5f, 12.75f}}, cut, cut);
            break;
        }

        case Icon::Taser:
            if (p.Fine()) {
                p.Solid({{1.f, 4.f, 1.f}, {10.75f, 4.f}, {10.75f, 11.5f}, {9.25f, 11.5f}, {8.25f, 20.5f, 1.f}, {2.25f, 20.5f, 1.f},
                     {3.25f, 11.5f}, {1.f, 10.5f, 0.8f}});
                p.Block(11.75f, 4.f, 3.f, 7.5f, 0.6f);
            } else {
                p.Solid({{1.f, 4.f, 1.f}, {14.75f, 4.f, 0.6f}, {14.75f, 11.5f, 0.6f}, {9.25f, 11.5f}, {8.25f, 20.5f, 1.f}, {2.25f, 20.5f, 1.f},
                     {3.25f, 11.5f}, {1.f, 10.5f, 0.8f}});
            }
            p.Path({{7.8f, 15.75f}, {13.f, 15.75f, 1.5f}, {13.f, 11.5f}}, End(join, {-1.f, 9.f}), cut);
            Zap(p, 19.75f, 7.75f, 0.55f);
            break;

        case Icon::Grenade: {
            // Lumps with grooves between them, cut from an oval.
            const auto lump = [&](const Pen& half, float from, float to) {
                half.Move(12.65f, 15.f + from);
                half.ArcTo(12.f, 15.f, 6.75f, 7.f, std::asin(from / 7.f) / kTurn, std::asin(to / 7.f) / kTurn);
                half.To(12.65f, 15.f + to);
                half.To(12.65f, 15.f + from);
                half.Fill();
            };
            for (const Pen& half : {p, p.Flipped()}) {
                if (p.Fine(20.f)) {
                    lump(half, -6.965f, -2.9f);
                    lump(half, -1.75f, 1.75f);
                    lump(half, 2.9f, 6.965f);
                } else {
                    lump(half, -6.965f, -0.65f);
                    lump(half, 0.65f, 6.965f);
                }
            }
            p.Block(9.25f, 2.f, 5.5f, 4.75f, 0.6f);
            p.Path({{14.75f, 3.f}, {17.5f, 3.f, 1.5f}, {21.25f, 8.f}, {21.25f, 14.f}}, cut, round);
            p.Circle(5.f, 4.25f, 2.f);
            break;
        }

        case Icon::Flashbang:
            p.Rect(6.5f, 8.f, 7.5f, 13.5f, 1.25f);
            p.Block(7.5f, 2.25f, 5.5f, 3.75f, 0.6f);
            for (const float y : {11.5f, 14.75f, 18.f}) p.Dot(10.25f, y, 1.2f);
            p.Path({{13.f, 3.25f}, {15.5f, 3.25f, 1.25f}, {18.f, 7.f}, {18.f, 15.f}}, cut, round);
            p.Circle(4.f, 4.f, 1.75f);
            break;

        case Icon::Ninebang:
            p.Rect(3.f, 7.5f, 13.f, 14.f, 1.5f);
            p.Block(6.25f, 1.75f, 6.5f, 3.75f, 0.6f);
            if (p.Fine(22.f)) {
                for (const float y : {11.f, 14.5f, 18.f})
                    for (const float x : {6.25f, 9.5f, 12.75f}) p.Dot(x, y, 1.15f);
            } else {
                for (const float y : {12.17f, 16.83f}) p.Line(3.f, y, 16.f, y, join, join);
            }
            p.Path({{12.75f, 2.75f}, {16.5f, 2.75f, 1.25f}, {20.f, 7.f}, {20.f, 15.5f}}, cut, round);
            break;

        case Icon::Gas:
            p.Rect(2.f, 11.75f, 8.5f, 9.75f, 1.5f);
            p.Line(2.f, 16.25f, 10.5f, 16.25f, join, join);
            p.Block(3.75f, 7.f, 5.f, 3.25f, 0.6f);
            p.dl->PathClear();
            p.ArcTo(13.25f, 7.25f, 2.5f, 0.25f, 0.72f);
            p.ArcTo(16.25f, 4.5f, 3.75f, 0.48f, 0.98f);
            p.ArcTo(20.25f, 6.75f, 3.f, 0.76f, 1.25f);
            p.Fill();
            break;

        case Icon::PepperSpray:
            p.Rect(3.f, 10.f, 7.5f, 11.75f, 1.5f);
            p.Line(3.f, 14.5f, 10.5f, 14.5f, join, join);
            p.Solid({{3.f, 2.f, 0.8f}, {6.f, 2.f, 0.8f}, {7.5f, 4.f}, {11.5f, 4.f, 0.5f}, {11.5f, 7.5f, 0.5f}, {3.f, 7.5f, 0.5f}});
            p.Line(14.75f, 5.75f, 21.75f, 5.75f);
            p.Line(14.75f, 2.75f, 20.75f, 1.75f);
            p.Line(14.75f, 8.75f, 20.75f, 9.75f);
            break;

        case Icon::BatteringRam:
            p.Solid({{0.75f, 11.f, 0.8f}, {14.75f, 11.f}, {14.75f, 7.5f, 0.6f}, {18.75f, 7.5f, 0.6f}, {18.75f, 20.f, 0.6f},
                     {14.75f, 20.f, 0.6f}, {14.75f, 16.5f}, {0.75f, 16.5f, 0.8f}});
            p.Path({{3.25f, 11.f}, {3.25f, 6.25f, 1.5f}, {10.5f, 6.25f, 1.5f}, {10.5f, 11.f}}, cut, cut);
            // The hit.
            p.Line(21.25f, 13.75f, 22.75f, 13.75f);
            p.Line(20.75f, 7.f, 22.25f, 4.75f);
            p.Line(20.75f, 20.5f, 22.25f, 22.75f);
            break;

        case Icon::BallisticShield:
            // Filled round its window, so it isn't the outlined shield.
            p.Solid({{4.5f, 5.5f, 0.8f}, {7.75f, 1.f, 0.8f}, {16.25f, 1.f, 0.8f}, {19.5f, 5.5f, 0.8f}, {19.5f, 6.f}, {7.5f, 6.f}, {7.5f, 10.f},
                     {19.5f, 10.f}, {19.5f, 23.f, 1.f}, {4.5f, 23.f, 1.f}});
            p.Block(16.5f, 5.85f, 3.f, 4.3f, 0.f);
            break;

        case Icon::BreachingCharge:
            p.Block(1.75f, 12.f, 5.f, 9.5f, 0.8f);
            p.Block(8.f, 12.f, 8.f, 9.5f, 0.f);
            p.Block(17.25f, 12.f, 5.f, 9.5f, 0.8f);
            p.Move(12.f, 12.f);
            p.Curve(12.f, 6.5f, 12.5f, 5.f, 14.25f, 5.f);
            p.Stroke(cut, round);
            Sparkle(p, 19.5f, 5.f, 4.f);
            break;

        case Icon::DoorWedge:
            p.Path({{9.f, 21.f}, {3.f, 21.f, 1.f}, {3.f, 2.5f, 1.25f}, {15.5f, 2.5f, 1.25f}, {15.5f, 15.75f}}, cut, cut);
            p.Dot(11.5f, 11.5f, 1.4f);
            p.Solid({{23.25f, 14.f, 0.5f}, {23.25f, 22.f, 0.5f}, {10.25f, 22.f, 0.2f}});
            break;

        case Icon::Lockpick: {
            const Pen t = p.Tilted(-0.125f);
            t.Block(0.f, 13.f, 8.5f, 4.5f, 1.25f);
            t.Path({{8.5f, 15.25f}, {23.f, 15.25f, 1.75f}, {24.25f, 11.f}}, cut, round);
            t.Path({{1.f, 9.f}, {18.5f, 9.f, 0.5f}, {18.5f, 4.75f}});
            break;
        }

        case Icon::BodyArmor:
            p.Move(5.f, 2.5f);
            p.To(8.75f, 2.5f);
            p.Curve(8.75f, 7.f, 15.25f, 7.f, 15.25f, 2.5f);
            p.To(19.f, 2.5f);
            p.To(19.f, 7.5f);
            p.To(21.f, 10.5f);
            p.To(21.f, 21.5f);
            p.To(3.f, 21.5f);
            p.To(3.f, 10.5f);
            p.To(5.f, 7.5f);
            p.Close();
            p.Line(3.f, 14.f, 21.f, 14.f, join, join);
            for (const float x : {9.f, 15.f}) p.Line(x, 14.f, x, 21.5f, join, join);
            break;

        case Icon::TacticalHelmet:
            // Cut high over the ear, with a headset under it and a mount for night vision in front.
            p.Move(1.5f, 15.5f);
            p.To(1.5f, 11.f);
            p.ArcTo(10.75f, 11.f, 9.25f, 0.5f, 1.f);
            p.To(20.f, 13.f);
            p.To(14.75f, 13.f);
            p.To(13.25f, 10.5f);
            p.To(7.5f, 10.5f);
            p.To(6.f, 15.5f);
            p.Fill();
            p.Circle(10.25f, 14.75f, 2.25f);
            p.Path({{11.25f, 17.f}, {13.5f, 21.5f, 1.f}, {17.75f, 21.5f, 1.f}, {17.75f, 13.f}}, End(join, {1.f, 0.f}), cut);
            p.Solid({{19.5f, 3.5f, 0.4f}, {23.25f, 5.5f, 0.4f}, {23.25f, 9.5f, 0.4f}, {21.25f, 9.5f, 0.4f}});
            break;

        case Icon::Knife: {
            const Pen t = p.Tilted(-0.125f);
            t.Move(9.f, 9.5f);
            t.To(20.f, 9.5f);
            t.To(26.5f, 12.5f);
            t.Curve(24.5f, 14.f, 22.5f, 14.75f, 20.f, 14.75f);
            t.To(9.f, 14.75f);
            t.Fill();
            t.Line(7.f, 8.f, 7.f, 16.f);
            t.Block(-3.f, 10.f, 8.f, 4.f, 1.25f);
            break;
        }

        case Icon::Ammo:
            for (const float x : {4.5f, 12.f, 19.5f}) {
                p.Move(x - 2.5f, 8.5f);
                p.Curve(x - 2.5f, 5.5f, x - 1.5f, 3.f, x, 2.f);
                p.Curve(x + 1.5f, 3.f, x + 2.5f, 5.5f, x + 2.5f, 8.5f);
                p.Fill();
                p.Block(x - 2.5f, 9.75f, 5.f, 8.75f, 0.f);
                p.Block(x - 2.5f, 19.75f, 5.f, 2.f, 0.4f);
            }
            break;

        case Icon::Keyboard:
            p.Rect(2.f, 5.5f, 20.f, 13.f, 2.5f);
            for (const float x : {6.f, 10.f, 14.f, 18.f}) p.Dot(x, 9.75f, 1.1f);
            p.Line(9.75f, 14.25f, 14.25f, 14.25f);
            if (p.Fine(17.f))
                for (const float x : {6.f, 18.f}) p.Dot(x, 14.25f, 1.1f);
            break;

        case Icon::Monitor:
            p.Rect(2.5f, 3.5f, 19.f, 13.f, 2.5f);
            p.Line(12.f, 16.5f, 12.f, 20.75f, join, join);
            p.Line(7.5f, 20.75f, 16.5f, 20.75f);
            break;

        case Icon::Gamepad:
            p.Move(7.5f, 6.f);
            p.To(16.5f, 6.f);
            p.Curve(19.75f, 6.f, 20.75f, 8.5f, 21.5f, 13.f);
            p.Curve(22.25f, 17.25f, 21.25f, 18.75f, 19.5f, 18.75f);
            p.Curve(17.25f, 18.75f, 17.f, 15.75f, 15.f, 15.75f);
            p.To(9.f, 15.75f);
            p.Curve(7.f, 15.75f, 6.75f, 18.75f, 4.5f, 18.75f);
            p.Curve(2.75f, 18.75f, 1.75f, 17.25f, 2.5f, 13.f);
            p.Curve(3.25f, 8.5f, 4.25f, 6.f, 7.5f, 6.f);
            p.Close();
            p.Cross(8.25f, 11.f, 1.9f, 0.f);
            p.Dot(14.75f, 12.25f, 1.2f);
            p.Dot(17.25f, 9.75f, 1.2f);
            break;

        case Icon::Mouse:
            p.Rect(5.5f, 2.5f, 13.f, 19.f, 6.5f);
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
    {"ring", Icon::Ring, "Game"},
    {"amulet", Icon::Amulet, "Game"},
    {"helmet", Icon::Helmet, "Game"},
    {"mask", Icon::Mask, "Game"},
    {"monolith", Icon::Monolith, "Game"},
    {"chest", Icon::Chest, "Game"},
    {"door", Icon::Door, "Game"},
    {"prism", Icon::Prism, "Game"},
    {"shard", Icon::Shard, "Game"},
    {"relic", Icon::Relic, "Game"},
    {"dna", Icon::Dna, "Game"},
    {"scroll", Icon::Scroll, "Game"},
    {"ghost", Icon::Ghost, "Game"},
    {"wings", Icon::Wings, "Game"},
    {"saucer", Icon::Saucer, "Game"},
    {"alien", Icon::Alien, "Game"},
    {"raygun", Icon::Raygun, "Game"},
    {"cow", Icon::Cow, "Game"},
    {"brain", Icon::Brain, "Game"},
    {"jetpack", Icon::Jetpack, "Game"},
    {"probe", Icon::Probe, "Game"},
    {"psychic", Icon::Psychic, "Game"},
    {"abduct", Icon::Abduct, "Game"},
    {"hologram", Icon::Hologram, "Game"},
    {"turret", Icon::Turret, "Game"},
    {"smg", Icon::Smg, "Game"},
    {"shotgun", Icon::Shotgun, "Game"},
    {"sniper", Icon::Sniper, "Game"},
    {"launcher", Icon::Launcher, "Game"},
    {"revolver", Icon::Revolver, "Game"},
    {"taser", Icon::Taser, "Game"},
    {"grenade", Icon::Grenade, "Game"},
    {"flashbang", Icon::Flashbang, "Game"},
    {"ninebang", Icon::Ninebang, "Game"},
    {"gas", Icon::Gas, "Game"},
    {"pepperspray", Icon::PepperSpray, "Game"},
    {"battering-ram", Icon::BatteringRam, "Game"},
    {"ballistic-shield", Icon::BallisticShield, "Game"},
    {"breaching-charge", Icon::BreachingCharge, "Game"},
    {"door-wedge", Icon::DoorWedge, "Game"},
    {"lockpick", Icon::Lockpick, "Game"},
    {"body-armor", Icon::BodyArmor, "Game"},
    {"tactical-helmet", Icon::TacticalHelmet, "Game"},
    {"knife", Icon::Knife, "Game"},
    {"ammo", Icon::Ammo, "Game"},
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
    {"nest", Icon::Hive},       {"brush", Icon::Paint},      {"message", Icon::Chat},    {"pepper-spray", Icon::PepperSpray},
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

    mesh::Key key(dl, mesh::kGlyph);
    key << static_cast<int>(icon) << pos << size << col << p.stroke;
    if (const mesh::Kept kept(dl, key); !kept) Body(icon, p);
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
    dl->PathArcTo(at(13.9f, 6.9f), 4.1f * u, kTurn * 0.5f, kTurn, 0);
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
