#define IMGUI_DEFINE_MATH_OPERATORS
#include "xt/novus/stroke.h"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace xt::novus::stroke {
namespace {

constexpr float kHalfPi = 1.57079633f;
// Bends gentler than this are a curve, not a corner.
constexpr float kStraight = 0.9f;

float Dot(ImVec2 a, ImVec2 b) { return a.x * b.x + a.y * b.y; }
float Cross(ImVec2 a, ImVec2 b) { return a.x * b.y - a.y * b.x; }

ImVec2 Towards(ImVec2 a, ImVec2 b) {
    const ImVec2 d = b - a;
    return d / std::max(std::hypot(d.x, d.y), 1e-6f);
}

// Points on top of each other have no direction between them.
void DropRepeats(ImVector<ImVec2>& path, bool closed) {
    int kept = 0;
    for (const ImVec2 point : path)
        if (kept == 0 || ImLengthSqr(point - path[kept - 1]) > 0.02f) path[kept++] = point;
    while (closed && kept > 1 && ImLengthSqr(path[0] - path[kept - 1]) <= 0.02f) --kept;
    path.resize(kept);
}

// 1 where the path goes straight on, down to -1 where it turns back.
float Straightness(const ImVector<ImVec2>& path, int i) {
    const int count = path.Size;
    const ImVec2 at = path[i];
    return Dot(Towards(path[(i + count - 1) % count], at), Towards(at, path[(i + 1) % count]));
}

// Clears a curve's points from right beside a sharp corner. The inside of the line folds over itself there.
void ClearCorners(ImVector<ImVec2>& path, bool closed, float half) {
    const int count = path.Size;
    for (int i = closed ? 0 : 1; i < (closed ? count : count - 1); ++i) {
        const float dot = Straightness(path, i);
        if (dot > kStraight) continue;
        const float reach = half * std::sqrt((1.f - dot) / std::max(1.f + dot, 0.05f));
        for (const int step : {count - 1, 1})
            for (int k = (i + step) % count; k != i; k = (k + step) % count) {
                if (!closed && (k == 0 || k == count - 1)) break;
                if (ImLengthSqr(path[k] - path[i]) > reach * reach || Straightness(path, k) < kStraight) break;
                path[k] = path[i];
            }
    }
    DropRepeats(path, closed);
}

// Takes a length off the end of the path.
void Shorten(ImVector<ImVec2>& path, float by) {
    while (path.Size > 1) {
        const ImVec2 last = path.back();
        const ImVec2 before = path[path.Size - 2];
        const float length = std::sqrt(ImLengthSqr(last - before));
        if (length > by) {
            path.back() = last - Towards(before, last) * by;
            return;
        }
        by -= length;
        path.pop_back();
    }
}

// The end of a line that runs into a corner, measured from the corner. `back` goes away from it along the line.
struct Wedge {
    ImVec2 back, left;
    // The angles from the line to the corner's sides, and how far off their middles the line stops.
    float angle[2], stop[2];

    ImVec2 corner;

    Wedge(const End& e, ImVec2 from, ImVec2 out, float half) : back(out * -1.f), left(-out.y, out.x), corner(from) {
        const ImVec2 one = e.along.x != 0.f || e.along.y != 0.f ? e.along : back + left;
        const float side = Dot(one, left);
        const ImVec2 two = e.other.x != 0.f || e.other.y != 0.f ? e.other : back * Dot(one, back) - left * side;
        const int at = side >= 0.f ? 0 : 1;
        angle[at] = Angle(one);
        angle[1 - at] = Angle(two);
        stop[at] = half;
        stop[1 - at] = e.mirrored ? 0.f : half;
    }

    float Angle(ImVec2 d) const { return std::clamp(std::atan2(std::abs(Dot(d, left)), Dot(d, back)), 0.35f, 2.8f); }

    // How far back the line is, `across` from its middle, where it's `off` clear of a side.
    float Back(int side, float across, float off) const {
        return (stop[side] + off + across * std::cos(angle[side])) / std::sin(angle[side]);
    }

    // The spot that's `off` clear of both.
    ImVec2 Tip(float off) const {
        const float a = stop[0] + off, b = stop[1] + off;
        const float s0 = std::sin(angle[0]), c0 = std::cos(angle[0]), s1 = std::sin(angle[1]), c1 = std::cos(angle[1]);
        const float sum = s0 * c1 + c0 * s1;
        if (std::abs(sum) < 0.05f) return back * ((a + b) * 0.5f);
        ImVec2 tip((a * c1 + b * c0) / sum, (b * s0 - a * s1) / sum);
        // From outside the corner it's the round join that's in the way.
        const float length = std::hypot(tip.x, tip.y), most = std::max(a, b);
        if (sum < 0.f && length > most) tip *= most / length;
        return back * tip.x + left * tip.y;
    }
};

// The line as a strip. Each rung goes across it, solid in the middle and fading out over a pixel at both sides.
struct Strip {
    ImDrawList* dl;
    ImU32 col;
    float half;
    int rungs = 0;
    unsigned int first = 0, last = 0;

    void Rung(ImVec2 centre, ImVec2 left, ImVec2 right, bool faded = false) {
        const float fringe = dl->_FringeScale * 0.5f;
        const float in = std::max(half - fringe, 0.f), out = half + fringe;
        Rung({centre + left * out, centre + left * in, centre + right * in, centre + right * out}, faded);
    }

    void Rung(const std::array<ImVec2, 4>& points, bool faded) {
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        const ImU32 clear = col & ~IM_COL32_A_MASK;
        const unsigned int at = dl->_VtxCurrentIdx;
        if (rungs++ == 0) first = at;
        for (int i = 0; i < 4; ++i) dl->PrimWriteVtx(points[i], uv, faded || i == 0 || i == 3 ? clear : col);
        if (rungs > 1) Bridge(last, at);
        last = at;
    }

    void Bridge(unsigned int a, unsigned int b) const {
        for (unsigned int i = 0; i < 3; ++i)
            for (const unsigned int index : {a + i, a + i + 1, b + i + 1, a + i, b + i + 1, b + i})
                dl->PrimWriteIdx(static_cast<ImDrawIdx>(index));
    }

    // From the last rung to where the line runs into a corner. Goes out from the tip, as either side can be further on.
    void Notch(const Wedge& wedge, unsigned int base, bool start, float lap) const {
        const float fringe = dl->_FringeScale * 0.5f;
        const float in = std::max(half - fringe, 0.f), wide = half + fringe, near = fringe - lap, far = -fringe - lap;
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        const ImU32 clear = col & ~IM_COL32_A_MASK;
        const unsigned int tip = dl->_VtxCurrentIdx;
        const auto face = [&](std::initializer_list<unsigned int> corners) {
            for (const unsigned int index : corners) dl->PrimWriteIdx(static_cast<ImDrawIdx>(index));
        };
        dl->PrimWriteVtx(wedge.corner + wedge.Tip(near), uv, col);
        dl->PrimWriteVtx(wedge.corner + wedge.Tip(far), uv, clear);
        face({base + 1, base + 2, tip});
        for (const int side : {0, 1}) {
            const auto spot = [&](float across, float back) {
                return wedge.corner + wedge.back * back + wedge.left * (side == 0 ? across : -across);
            };
            const float back = wedge.Back(side, in, near);
            const unsigned int at = dl->_VtxCurrentIdx;
            dl->PrimWriteVtx(spot(in, back), uv, col);
            dl->PrimWriteVtx(spot(wide, back), uv, clear);
            dl->PrimWriteVtx(spot(wide, std::min(wedge.Back(side, wide, far), back)), uv, clear);
            // A rung's left goes the other way at the start of a line.
            const bool other = (side == 0) == start;
            const unsigned int solid = base + (other ? 2 : 1), soft = base + (other ? 3 : 0);
            face({solid, tip, at, soft, solid, at, soft, at, at + 1, at + 1, at, at + 2, at, tip, tip + 1, at, tip + 1, at + 2});
        }
    }

    // Half a disc, from its tip to its middle at the start of a line and back out at the end.
    void RoundEnd(ImVec2 centre, ImVec2 out, bool start) {
        const int steps = Steps(half, kHalfPi);
        const ImVec2 side(start ? out.y : -out.y, start ? -out.x : out.x);
        for (int i = 0; i <= steps; ++i) {
            const float a = kHalfPi * static_cast<float>(start ? i : steps - i) / static_cast<float>(steps);
            Rung(centre, out * std::cos(a) + side * std::sin(a), out * std::cos(a) - side * std::sin(a));
        }
    }

    void Corner(ImVec2 before, ImVec2 at, ImVec2 after) {
        const ImVec2 d0 = Towards(before, at), d1 = Towards(at, after);
        const ImVec2 n0(-d0.y, d0.x), n1(-d1.y, d1.x);
        const float dot = std::clamp(Dot(d0, d1), -1.f, 1.f);
        ImVec2 mitre = (n0 + n1) / std::max(1.f + dot, 0.05f);
        if (dot > kStraight) {
            Rung(at, mitre, mitre * -1.f);
            return;
        }
        // The inside of the corner can't reach further back than the lines that make it.
        const float shorter = std::sqrt(std::min(ImLengthSqr(at - before), ImLengthSqr(after - at)));
        const float reach = std::abs(Dot(mitre, d0)) * half;
        if (reach > shorter) mitre = mitre * (shorter / reach);

        const float turn = std::acos(dot);
        const int steps = Steps(half, turn);
        const bool right = Cross(d0, d1) > 0.f;
        for (int i = 0; i <= steps; ++i) {
            const float a = (right ? turn : -turn) * static_cast<float>(i) / static_cast<float>(steps);
            const float c = std::cos(a), s = std::sin(a);
            const ImVec2 normal(n0.x * c - n0.y * s, n0.x * s + n0.y * c);
            Rung(at, right ? mitre : normal, right ? normal * -1.f : mitre * -1.f);
        }
    }
};

// Fills an outline with hollow sides, clockwise. ImGui's own picks its triangles before it pulls the corners in for the
// soft edge, so thin ones can turn over and show as specks.
void Hollow(ImDrawList* dl, ImU32 col) {
    ImVector<ImVec2>& path = dl->_Path;
    const int count = path.Size;
    const ImU32 clear = col & ~IM_COL32_A_MASK;
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve((count - 2) * 3 + count * 6, count * 2);
    const unsigned int first = dl->_VtxCurrentIdx;
    const ImDrawIdx* const start = dl->_IdxWritePtr;
    const auto index = [&](unsigned int i) { dl->PrimWriteIdx(static_cast<ImDrawIdx>(i)); };

    ImVector<ImVec2> inner;
    ImVector<int> left;
    for (int i = 0; i < count; ++i) {
        const ImVec2 d0 = Towards(path[(i + count - 1) % count], path[i]), d1 = Towards(path[i], path[(i + 1) % count]);
        const ImVec2 out = ImVec2(d0.y + d1.y, -d0.x - d1.x) / std::max(1.f + Dot(d0, d1), 0.25f) * (dl->_FringeScale * 0.5f);
        inner.push_back(path[i] - out);
        left.push_back(i);
        dl->PrimWriteVtx(inner[i], uv, col);
        dl->PrimWriteVtx(path[i] + out, uv, clear);
        const unsigned int at = first + static_cast<unsigned int>(i) * 2, next = first + static_cast<unsigned int>((i + 1) % count) * 2;
        for (const unsigned int each : {at, at + 1, next + 1, at, next + 1, next}) index(each);
    }

    // Cuts off one corner at a time that has none of the others inside it, the fattest first, as slivers don't fill cleanly.
    // Where the soft edge has turned a thin tip inside out there may be none, and then the thinnest is left out.
    while (left.Size >= 3) {
        int ear = 0, thinnest = 0;
        float best = 0.f, least = FLT_MAX;
        for (int i = 0; i < left.Size; ++i) {
            const int before = left[(i + left.Size - 1) % left.Size], after = left[(i + 1) % left.Size];
            const ImVec2 a = inner[before], b = inner[left[i]], c = inner[after];
            const float area = Cross(b - a, c - b);
            const float shape =
                area / std::max(std::max(ImLengthSqr(b - a), ImLengthSqr(c - b)), std::max(ImLengthSqr(a - c), 1e-6f));
            if (std::abs(area) < least) {
                least = std::abs(area);
                thinnest = i;
            }
            if (shape <= best) continue;
            bool empty = true;
            for (int k = 0; k < left.Size && empty; ++k) {
                const int other = left[k];
                if (other == before || other == left[i] || other == after) continue;
                const ImVec2 p = inner[other];
                empty = Cross(b - a, p - a) < 0.f || Cross(c - b, p - b) < 0.f || Cross(a - c, p - c) < 0.f;
            }
            if (!empty) continue;
            ear = i;
            best = shape;
        }
        if (best > 0.f)
            for (const int i : {left[(ear + left.Size - 1) % left.Size], left[ear], left[(ear + 1) % left.Size]})
                index(first + static_cast<unsigned int>(i) * 2);
        else
            ear = thinnest;
        left.erase(left.begin() + ear);
    }
    dl->PrimUnreserve((count - 2) * 3 + count * 6 - static_cast<int>(dl->_IdxWritePtr - start), 0);
    path.resize(0);
}

}  // namespace

int Steps(float radius, float angle) {
    return std::max(2, static_cast<int>(std::ceil(std::abs(angle) * 0.9f * std::sqrt(radius))));
}

void Line(ImDrawList* dl, ImU32 col, float width, bool closed, End start, End end) {
    ImVector<ImVec2>& path = dl->_Path;
    const float half = width * 0.5f;
    if ((col & IM_COL32_A_MASK) == 0) {
        path.resize(0);
        return;
    }
    DropRepeats(path, closed);
    // A flat end fades in over the pixel the line it joins fades out in. Two half covered pixels don't add up to a whole
    // one, so it goes a little further in, by as much as makes them even with the rest of the line at this alpha.
    const float alpha = static_cast<float>(col >> IM_COL32_A_SHIFT) / 255.f;
    const float even = 2.f * (1.f - std::sqrt(1.f - alpha)) / alpha - 1.f;
    const float fringe = dl->_FringeScale * 0.5f, lap = dl->_FringeScale * std::min(even, 0.6f);
    const auto trim = [&](const End& e) {
        if (path.Size < 2) return;
        if (e.cap == Cap::Cut) Shorten(path, fringe - lap);
        if (e.cap == Cap::Point) {
            const Wedge wedge(e, path.back(), Towards(path[path.Size - 2], path.back()), half);
            const float off = fringe - lap;
            Shorten(path, std::max({wedge.Back(0, half - fringe, off), wedge.Back(1, half - fringe, off), Dot(wedge.Tip(off), wedge.back), 0.f}));
        }
        if (e.cap != Cap::Join) return;
        const ImVec2 d = Towards(path[path.Size - 2], path.back());
        const float size = std::sqrt(ImLengthSqr(e.along));
        const float across = size > 0.f ? std::max(std::abs(Cross(d, e.along)) / size, 0.3f) : 1.f;
        Shorten(path, (half + fringe - lap) / across);
        // The long side of a slanted end reaches back past a curve's last points.
        const float slant = half * std::sqrt(1.f - across * across) / across;
        while (path.Size > 2 && ImLengthSqr(path.back() - path[path.Size - 2]) < slant * slant) path.erase(path.end() - 2);
    };
    const ImVec2 from = path.empty() ? ImVec2() : path[0], to = path.empty() ? ImVec2() : path.back();
    if (!closed) {
        trim(end);
        std::reverse(path.begin(), path.end());
        trim(start);
        std::reverse(path.begin(), path.end());
    }
    ClearCorners(path, closed, half);
    const int count = path.Size;
    if (count < (closed ? 3 : 2)) {
        path.resize(0);
        return;
    }

    const int most = count * (Steps(half, kHalfPi * 2.f) + 1) + 2 * (Steps(half, kHalfPi) + 4);
    dl->PrimReserve(most * 18, most * 4);
    const ImDrawVert* const vertices = dl->_VtxWritePtr;
    const ImDrawIdx* const indices = dl->_IdxWritePtr;
    Strip strip{dl, col, half};
    const auto cap = [&](ImVec2 at, ImVec2 out, const End& e, ImVec2 corner, bool isStart) {
        if (e.cap == Cap::Round) {
            strip.RoundEnd(at, out, isStart);
            return;
        }
        ImVec2 side(isStart ? out.y : -out.y, isStart ? -out.x : out.x);
        if (e.cap == Cap::Point) {
            const unsigned int base = dl->_VtxCurrentIdx;
            strip.Rung(at, side, side * -1.f);
            strip.Notch(Wedge(e, corner, Towards(at, corner), half), base, isStart, lap);
            return;
        }
        const float into = Dot(e.along, side), size = std::sqrt(ImLengthSqr(e.along));
        const bool leans = std::abs(into) > size * 0.3f;
        const ImVec2 tip = at + out * (fringe * 2.f * (leans ? size / std::abs(into) : 1.f));
        if (leans) side += out * (Dot(e.along, out) / into);
        if (isStart) strip.Rung(tip, side, side * -1.f, true);
        strip.Rung(at, side, side * -1.f);
        if (!isStart) strip.Rung(tip, side, side * -1.f, true);
    };
    if (!closed) cap(path[0], Towards(path[1], path[0]), start, from, true);
    for (int i = closed ? 0 : 1; i < (closed ? count : count - 1); ++i)
        strip.Corner(path[(i + count - 1) % count], path[i], path[(i + 1) % count]);
    if (closed)
        strip.Bridge(strip.last, strip.first);
    else
        cap(path[count - 1], Towards(path[count - 2], path[count - 1]), end, to, false);
    dl->PrimUnreserve(most * 18 - static_cast<int>(dl->_IdxWritePtr - indices), most * 4 - static_cast<int>(dl->_VtxWritePtr - vertices));
    path.resize(0);
}

void Fill(ImDrawList* dl, ImU32 col) {
    ImVector<ImVec2>& path = dl->_Path;
    DropRepeats(path, true);
    const int count = path.Size;
    if (count < 3) {
        path.resize(0);
        return;
    }
    float area = 0;
    for (int i = 0; i < count; ++i) area += Cross(path[i], path[(i + 1) % count]);
    // ImGui puts the soft edge on the wrong side of one that goes round the other way.
    if (area < 0) std::reverse(path.begin(), path.end());
    bool convex = true;
    for (int i = 0; i < count && convex; ++i) {
        const ImVec2 at = path[(i + 1) % count];
        convex = Cross(at - path[i], path[(i + 2) % count] - at) > -0.01f;
    }
    if (convex)
        dl->PathFillConvex(col);
    else
        Hollow(dl, col);
}

}  // namespace xt::novus::stroke
