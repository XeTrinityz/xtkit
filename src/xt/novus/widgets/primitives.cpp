// Shared drawing primitives: text at a type-scale size and weight, gradients,
// the glass card surface, shadows, glow, tooltips, and the small indicators.

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "xt/novus/support.h"
#include "xt/novus/anim.h"
#include "xt/novus/color.h"
#include "xt/novus/mesh.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus {

// Text is translated at the few places all widget text funnels through (TextLine,
// WrappedLines, TextOnRow, Overline, Tooltip, ChipItem, EmptyState), so call sites
// don't have to. Ids are still taken from the raw string, so a language switch
// changes glyphs and nothing else. See core/i18n.h.
using core::Tr;

namespace {

render::Weight ToFontWeight(TextWeight w) {
    switch (w) {
        case TextWeight::Semibold: return render::Weight::SemiBold;
        case TextWeight::Medium: return render::Weight::Medium;
        default: return render::Weight::Regular;
    }
}

// The ambient face. A counter is enough with only two faces.
int g_displayDepth = 0;

render::Face CurrentFace() {
    return g_displayDepth > 0 ? render::Face::Display : render::Face::Body;
}

// How far to double-strike when the requested weight has no font file.
// Without it a single TTF gives no weight hierarchy at all. The offsets thicken a
// stem without closing up counters at body size. Real weight files skip this.
float SyntheticOffset(TextWeight w, float size) {
    switch (w) {
        case TextWeight::Semibold: return size * 0.048f;
        case TextWeight::Medium: return size * 0.024f;
        default: return 0.f;
    }
}

// The pixel size to ask ImGui for so that one em is `size` pixels. ImGui sizes a
// font by its ascent-descent box, which is larger. See render::Fonts::EmScale.
float ImPx(float size) {
    return size * render::Fonts::Scale() * render::Fonts::EmScale(CurrentFace());
}

// Half the growth from the em correction. Callers lay text out as if it is exactly
// `size` tall, so shifting up by this grows the run about its own centre and their
// arithmetic stays right.
float ImPxLead(float size) { return (ImPx(size) - size * render::Fonts::Scale()) * 0.5f; }

}  // namespace

// Text
void PushTextFace(TextFace face) {
    if (face == TextFace::Display) ++g_displayDepth;
}

void PopTextFace() {
    if (g_displayDepth > 0) --g_displayDepth;
}

void DrawString(ImDrawList* dl, float size, ImVec2 pos, ImU32 col, const char* text,
                const char* end, TextWeight weight) {
    if (!dl || !text || size <= 0.f) return;

    // Always an explicit font and size. Otherwise a widget that forgets to push a
    // font draws its heading at body size.
    const render::Weight fw = ToFontWeight(weight);
    const render::Face fam = CurrentFace();
    ImFont* font = render::Fonts::At(size, fw, fam);
    const float px = ImPx(size);
    pos.y -= ImPxLead(size);

    dl->AddText(font, px, pos, col, text, end);

    if (weight != TextWeight::Regular && !render::Fonts::HasWeight(fw, fam)) {
        const float d = SyntheticOffset(weight, px);
        if (d > 0.05f) dl->AddText(font, px, ImVec2(pos.x + d, pos.y), col, text, end);
    }
}

float FontPixels(float size) { return ImPx(size); }

namespace {

// The baked ink box of the first glyph of `utf8`, as Y offsets from the position
// ImGui is handed. Null when no merged font has the glyph.
const ImFontGlyph* InkGlyph(float size, const char* utf8, TextWeight weight) {
    if (size <= 0.f || !utf8 || !*utf8) return nullptr;

    ImFont* font = render::Fonts::At(size, ToFontWeight(weight), CurrentFace());
    if (!font) return nullptr;

    ImFontBaked* baked = font->GetFontBaked(ImPx(size));
    if (!baked) return nullptr;

    unsigned int codepoint = 0;
    if (ImTextCharFromUtf8(&codepoint, utf8, nullptr) == 0 || codepoint == 0) return nullptr;

    // NoFallback so a miss is reported instead of measuring U+FFFD. Every caller
    // has its own fallback.
    const ImFontGlyph* g = baked->FindGlyphNoFallback(static_cast<ImWchar>(codepoint));
    return (g && g->Y1 > g->Y0) ? g : nullptr;
}

}  // namespace

float GlyphInkHeight(float size, const char* utf8, TextWeight weight) {
    const ImFontGlyph* g = InkGlyph(size, utf8, weight);
    return g ? (g->Y1 - g->Y0) : 0.f;
}

float TextTopForCentre(float size, float cy, TextWeight weight, const char* reference) {
    // Centres the em box. Text centred that way sits low, since there is more
    // room below the baseline than above the caps.
    const float fallback = cy - size * 0.5f;

    // 'H' by default so the offset doesn't change with the label and a row of
    // buttons shares a baseline. Pass another reference only when the run is a
    // single mark, like an emoji, whose own ink should be centred.
    const ImFontGlyph* g = InkGlyph(size, reference, weight);
    if (!g) return fallback;

    // DrawString hands ImGui `pos.y - ImPxLead(size)`, so for the ink to straddle cy:
    //   (pos.y - lead + Y0 + pos.y - lead + Y1) / 2 == cy
    return cy + ImPxLead(size) - (g->Y0 + g->Y1) * 0.5f;
}

std::string TrLabel(const char* label) {
    if (!label) return {};
    const char* end = LabelEnd(label);
    return core::I18n::TrCopy(
        std::string_view(label, end ? static_cast<size_t>(end - label) : std::strlen(label)));
}

const char* LabelEnd(const char* label) {
    if (!label) return nullptr;
    // Only "##" starts an id suffix. A single '#' is fine in a label ("Player #2").
    for (const char* p = label; *p; ++p) {
        if (p[0] == '#' && p[1] == '#') return p;
    }
    return nullptr;
}

ImVec2 MeasureText(float size, const char* text, const char* end, TextWeight weight) {
    if (!text || size <= 0.f) return ImVec2(0, 0);
    // Same face and weight as the draw, so the measure always matches it.
    ImFont* font = render::Fonts::At(size, ToFontWeight(weight), CurrentFace());
    if (!font) return ImGui::CalcTextSize(text, end);
    return font->CalcTextSizeA(ImPx(size), FLT_MAX, 0.f, text, end);
}

// Slack on the fit test. A box sized to its text adds padding and later subtracts
// it back, and that float round trip can land a hair under the measured width.
// Without slack a button sized for "None" draws "No...". Half a pixel of overhang
// can't be seen.
constexpr float kClipSlack = 0.5f;

float DrawStringClipped(ImDrawList* dl, float size, ImVec2 pos, ImU32 col, const char* text,
                        float maxWidth, TextWeight weight) {
    if (!dl || !text || !*text || size <= 0.f) return 0.f;

    const float full = MeasureText(size, text, nullptr, weight).x;
    if (full <= maxWidth + kClipSlack || maxWidth <= 0.f) {
        DrawString(dl, size, pos, col, text, nullptr, weight);
        return full;
    }

    static constexpr char kEllipsis[] = "\xE2\x80\xA6";   // U+2026
    const float ellipsisW = MeasureText(size, kEllipsis, nullptr, weight).x;
    const float budget = maxWidth - ellipsisW;
    if (budget <= 0.f) return 0.f;

    // Binary search for the cut. Walking back one character at a time is quadratic,
    // and every Text, Muted and Faint runs through here each frame.
    // Probes snap off UTF-8 continuation bytes so a codepoint is never split.
    const size_t len = std::strlen(text);
    const auto isContinuation = [text](size_t at) {
        return (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80;
    };

    size_t fits = 0;        // widest cut known to fit
    float fitsWidth = 0.f;
    size_t over = len;      // narrowest cut known not to fit
    while (fits + 1 < over) {
        size_t mid = fits + (over - fits) / 2;
        while (mid > fits && isContinuation(mid)) --mid;
        if (mid <= fits) {
            // Landed inside the codepoint at `fits`. Step forward so the range
            // still narrows.
            mid = fits + 1;
            while (mid < over && isContinuation(mid)) ++mid;
            if (mid >= over) break;
        }

        const float w = MeasureText(size, text, text + mid, weight).x;
        if (w <= budget) {
            fits = mid;
            fitsWidth = w;
        } else {
            over = mid;
        }
    }

    DrawString(dl, size, pos, col, text, text + fits, weight);
    const float used = fitsWidth;
    DrawString(dl, size, ImVec2(pos.x + used, pos.y), col, kEllipsis, nullptr, weight);
    return used + ellipsisW;
}

// Copies one UTF-8 codepoint into `out`. `upper` only changes ASCII.
// It has to be a whole codepoint. A split multibyte sequence draws as '?'.
static const char* NextTrackedGlyph(const char* p, char (&out)[5], bool upper) {
    const unsigned char c = static_cast<unsigned char>(*p);
    // A bad lead byte counts as 1, so a malformed string still terminates.
    const size_t n = c < 0x80        ? 1
                     : (c & 0xE0) == 0xC0 ? 2
                     : (c & 0xF0) == 0xE0 ? 3
                     : (c & 0xF8) == 0xF0 ? 4
                                          : 1;
    size_t i = 0;
    for (; i < n && p[i]; ++i) out[i] = p[i];
    out[i] = '\0';
    if (upper && i == 1 && c < 0x80) out[0] = static_cast<char>(std::toupper(c));
    return p + i;
}

// Letterspaced, drawn a character at a time. Fine for the short
// labels Overline and Tag give it.
float DrawTracked(ImDrawList* dl, float size, ImVec2 pos, ImU32 col, const char* text,
                  float tracking, bool upper) {
    if (!dl || !text || !*text || size <= 0.f) return 0.f;

    const float track = size * tracking;
    float x = pos.x;
    for (const char* p = text; *p;) {
        char up[5];
        p = NextTrackedGlyph(p, up, upper);
        DrawString(dl, size, ImVec2(x, pos.y), col, up, nullptr, TextWeight::Semibold);
        x += MeasureText(size, up, nullptr, TextWeight::Semibold).x + track;
    }
    return x - pos.x - track;
}

float WrappedTextHeight(const char* text, float size, float width, float lineFactor,
                        TextWeight weight) {
    ImFont* font = render::Fonts::At(size, ToFontWeight(weight), CurrentFace());
    if (!font || !text || !*text || width <= 1.f) return 0.f;

    const float px = ImPx(size);
    // CalcTextSizeA advances one `px` per line, so its height gives the line count.
    // Re-multiplying by the line factor keeps this in step with the draw.
    const float raw = font->CalcTextSizeA(px, FLT_MAX, width, text).y;
    const float lines = std::max(1.f, std::round(raw / std::max(px, 1.f)));
    return lineFactor > 0.f ? lines * size * render::Fonts::Scale() * lineFactor : raw;
}

void WrappedText(ImDrawList* dl, const char* text, float size, ImVec2 pos, float width, ImU32 col,
                 TextWeight weight, float lineFactor) {
    ImFont* font = render::Fonts::At(size, ToFontWeight(weight), CurrentFace());
    if (!dl || !font || !text || !*text || width <= 1.f) return;

    if (lineFactor <= 0.f) {
        dl->AddText(font, ImPx(size), pos, col, text, nullptr, width);
        return;
    }

    // Placed one line at a time on the same advance WrappedTextHeight used.
    // ImGui's own line height differs, so the measured box and the draw would drift.
    // DrawString rather than AddText so wrapped lines get the same em correction as
    // unwrapped ones.
    const float px = ImPx(size);
    const float lineH = size * render::Fonts::Scale() * lineFactor;
    // An explicit end, never null. CalcWordWrapPosition doesn't compute one, and in
    // a release build a null end breaks every line after one character.
    const char* end = text + std::strlen(text);
    const char* p = text;
    float y = pos.y;

    while (p < end) {
        const char* stop = font->CalcWordWrapPosition(px, p, end, width);
        if (stop == p) ++stop;   // a single word wider than the column still advances
        DrawString(dl, size, ImVec2(pos.x, y), col, p, stop, weight);
        p = stop;
        // CalcWordWrapPosition stops on the break. Skip the space or it becomes an
        // indent on the next line.
        while (p < end && (*p == ' ' || *p == '\n')) ++p;
        y += lineH;
    }
}

void WrappedTextCentred(ImDrawList* dl, const char* text, float size, ImVec2 pos, float width,
                        ImU32 col, float lineFactor, TextWeight weight) {
    ImFont* font = render::Fonts::At(size, ToFontWeight(weight), CurrentFace());
    if (!dl || !font || !text || !*text || width <= 1.f) return;

    const float px = ImPx(size);
    const float lineH = size * render::Fonts::Scale() * lineFactor;
    // Half-leading. The glyph box sits centred in its line box, so there is as much
    // space above the first line as below the last.
    const float lead = (lineH - px) * 0.5f;
    // An explicit end, never null. CalcWordWrapPosition only asserts on a null
    // end, so in release it breaks after every character.
    const char* end = text + std::strlen(text);
    const char* p = text;
    float y = pos.y;

    while (p < end) {
        const char* stop = font->CalcWordWrapPosition(px, p, end, width);
        if (stop == p) ++stop;   // a single word wider than the column still advances

        const float w = font->CalcTextSizeA(px, FLT_MAX, 0.f, p, stop).x;
        dl->AddText(font, px, ImVec2(pos.x + (width - w) * 0.5f, y + lead), col, p, stop);

        p = stop;
        // Skip the space at the break or it becomes an indent on the next line.
        while (p < end && (*p == ' ' || *p == '\n')) ++p;
        y += lineH;
    }
}

float MeasureTracked(float size, const char* text, float tracking, bool upper) {
    if (!text || !*text || size <= 0.f) return 0.f;

    const float track = size * tracking;
    float w = 0.f;
    for (const char* p = text; *p;) {
        char up[5];
        p = NextTrackedGlyph(p, up, upper);
        w += MeasureText(size, up, nullptr, TextWeight::Semibold).x + track;
    }
    return w - track;
}

namespace {

// Line heights for the text widgets, as a multiple of the type size. Callers
// lining text up with a control read them through BodyLineHeight and SmallLineHeight.
constexpr float kBodyLineFactor = 1.55f;
constexpr float kSmallLineFactor = 1.65f;

// One line of text in the layout. Every text widget below goes through this so
// they share the same vertical rhythm.
void TextLine(const char* text, float size, ImU32 col, TextWeight weight, float lineFactor) {
    if (!text) return;
    text = Tr(text);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float h = size * lineFactor;
    const float avail = ImGui::GetContentRegionAvail().x;

    // Clipped so a long line can't run out of its card.
    const float used = DrawStringClipped(dl, size, ImVec2(pos.x, pos.y + (h - size) * 0.5f), col,
                                         text, avail, weight);
    ImGui::Dummy(ImVec2(std::min(used, avail), h));
}

void WrappedLines(const char* text, float width, float size, ImU32 col, TextWeight weight) {
    if (!text || !*text) return;
    text = Tr(text);

    ImFont* font = render::Fonts::At(size, ToFontWeight(weight));
    if (!font) return;

    if (width <= 0.f) width = ImGui::GetContentRegionAvail().x;
    if (width <= 1.f) return;

    // The wrap point is in ImGui's units. The line advance stays in the caller's.
    const float px = ImPx(size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float lineH = size * render::Fonts::Scale() * 1.55f;
    float used = 0.f;

    const char* p = text;
    const char* end = text + std::strlen(text);
    while (p < end) {
        // Not CalcWordWrapPositionA. That one takes a multiplier of the font's
        // LegacySize, not a pixel size.
        const char* wrap = font->CalcWordWrapPosition(px, p, end, width);
        if (wrap == p) ++wrap;   // a single word wider than the line still advances
        DrawString(dl, size, ImVec2(pos.x, pos.y + used), col, p, wrap, weight);
        used += lineH;
        p = wrap;
        while (p < end && (*p == ' ' || *p == '\n')) ++p;
    }

    ImGui::Dummy(ImVec2(width, used));
}

}  // namespace

void Heading(const char* text) {
    const Theme& t = T();
    TextLine(text, t.type.h1, t.color.ink, TextWeight::Semibold, 1.35f);
}

void Subheading(const char* text) {
    const Theme& t = T();
    TextLine(text, t.type.h2, t.color.ink, TextWeight::Semibold, 1.5f);
}

void Text(const char* text) {
    const Theme& t = T();
    TextLine(text, t.type.body, t.color.ink, TextWeight::Regular, kBodyLineFactor);
}

void Muted(const char* text) {
    const Theme& t = T();
    TextLine(text, t.type.small, t.color.inkMute, TextWeight::Regular, kSmallLineFactor);
}

void Faint(const char* text) {
    const Theme& t = T();
    TextLine(text, t.type.small, t.color.inkFaint, TextWeight::Regular, kSmallLineFactor);
}

float BodyLineHeight() { return T().type.body * kBodyLineFactor; }

float SmallLineHeight() { return T().type.small * kSmallLineFactor; }

// A section label carries its own space, the same on both sides, so callers don't
// add a Spacer after it. A caller can still add space before a new section.
float OverlineHeight() {
    const Theme& t = T();
    return t.type.micro * 2.0f + t.space.xs * 2.0f;
}

void Overline(const char* text) {
    if (!text || !*text) return;
    text = Tr(text);

    const Theme& t = T();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float size = t.type.micro;
    const float h = OverlineHeight();

    const float iconRoom = RowIconRoom(size);
    DrawRowIcon(dl, ImVec2(pos.x, pos.y + h * 0.5f), size, t.color.inkFaint);
    const float used = iconRoom + DrawTracked(dl, size, ImVec2(pos.x + iconRoom, pos.y + (h - size) * 0.5f),
                                              t.color.inkFaint, text);
    ImGui::Dummy(ImVec2(used, h));
}

void TextWrapped(const char* text, float width) {
    const Theme& t = T();
    WrappedLines(text, width, t.type.body, t.color.ink, TextWeight::Regular);
}

void MutedWrapped(const char* text, float width) {
    const Theme& t = T();
    WrappedLines(text, width, t.type.small, t.color.inkFaint, TextWeight::Regular);
}

void Divider() {
    const Theme& t = T();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;

    ImGui::Dummy(ImVec2(w, t.space.md));

    // Flat, not faded at the ends. The line is already faint, and tapering it
    // leaves only part of a rule visible.
    const float y = std::round(pos.y + t.space.md * 0.5f);
    dl->AddRectFilled(ImVec2(pos.x, y), ImVec2(pos.x + w, y + 1.f), t.color.strokeSoft);
}

void Spacer(float height) { ImGui::Dummy(ImVec2(0.f, height)); }

namespace {

void TextOnRow(const char* text, float width, ImU32 col) {
    if (!text || !*text) return;
    text = Tr(text);
    const Theme& t = T();

    const float rowH = ControlHeight();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float avail = ImGui::GetContentRegionAvail().x;
    if (width <= 0.f) width = MeasureText(t.type.small, text).x;
    width = std::min(width, std::max(avail, 0.f));

    // Centred with TextTopForCentre, the same way Button centres its label, so
    // a note sits level with the button beside it. Centring the line box sits low.
    // A Spacer before it would add a hidden ItemSpacing.y too.
    DrawStringClipped(ImGui::GetWindowDrawList(), t.type.small,
                      ImVec2(pos.x, TextTopForCentre(t.type.small, pos.y + rowH * 0.5f)), col, text,
                      width);

    // Claims the whole width, not just the ink, so an item after SameLine lands
    // where the caller planned. It is also the hover rect for a Tooltip.
    ImGui::Dummy(ImVec2(width, rowH));
}

}  // namespace

void FaintOnRow(const char* text, float width) { TextOnRow(text, width, T().color.inkFaint); }

void MutedOnRow(const char* text, float width) { TextOnRow(text, width, T().color.inkMute); }

// Surfaces
void GradientPaint(ImDrawList* dl, int firstVertex, ImVec2 from, ImVec2 to, ImU32 a, ImU32 b) {
    if (!dl || firstVertex >= dl->VtxBuffer.Size) return;

    const ImVec2 axis(to.x - from.x, to.y - from.y);
    const float lenSq = axis.x * axis.x + axis.y * axis.y;
    if (lenSq < 1e-4f) return;

    const int baseA = (a >> IM_COL32_A_SHIFT) & 0xFF;

    for (int i = firstVertex; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];

        // Projection of the vertex onto the gradient axis, in 0..1.
        const float t = std::clamp(
            ((v.pos.x - from.x) * axis.x + (v.pos.y - from.y) * axis.y) / lenSq, 0.f, 1.f);
        const ImU32 blended = Col::Mix(a, b, t);

        // The shape was filled with `a`, so a vertex's alpha relative to a's is its
        // anti-aliasing coverage. Carrying that ratio over keeps the AA fringe.
        const int coverage = (v.col >> IM_COL32_A_SHIFT) & 0xFF;
        const int wanted = (blended >> IM_COL32_A_SHIFT) & 0xFF;
        const int alpha = baseA > 0 ? (coverage * wanted) / baseA : wanted;

        v.col = (blended & ~IM_COL32_A_MASK) |
                (static_cast<ImU32>(std::min(alpha, 255)) << IM_COL32_A_SHIFT);
    }
}

void FadeOut(ImDrawList* dl, int firstVertex, ImVec2 from, ImVec2 to) {
    const ImVec2 axis(to.x - from.x, to.y - from.y);
    const float lenSq = axis.x * axis.x + axis.y * axis.y;
    if (!dl || lenSq < 1e-4f) return;

    for (int i = firstVertex; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        const float along = (v.pos.x - from.x) * axis.x + (v.pos.y - from.y) * axis.y;
        // Before the fade starts, where a vertex keeps all of its alpha.
        if (along <= 0.f) continue;
        const float t = std::clamp(along / lenSq, 0.f, 1.f);
        v.col = Col::Alpha(v.col, 1.f - t);
    }
}

namespace {

// Splits a triangle that crosses any of `ys`, and adds what comes of it to the end of the list's
// indices.
void CutTriangle(ImDrawList* dl, unsigned base, ImDrawIdx a, ImDrawIdx b, ImDrawIdx c, const float* ys,
                 int count) {
    ImDrawIdx at[3] = {a, b, c};
    const auto y = [&](int i) { return dl->VtxBuffer[static_cast<int>(base + at[i])].pos.y; };
    for (; count > 0; ++ys, --count) {
        const float line = *ys;
        if (std::min({y(0), y(1), y(2)}) > line - 0.01f || std::max({y(0), y(1), y(2)}) < line + 0.01f) continue;
        // The indices are 16 bit. A list that's out of them keeps the triangle whole.
        const unsigned next = static_cast<unsigned>(dl->VtxBuffer.Size) - base;
        if (next + 2 > static_cast<ImDrawIdx>(~0)) break;

        // One corner is alone on its side. Turn the triangle until it comes first.
        const bool above[3] = {y(0) < line, y(1) < line, y(2) < line};
        const int lone = above[1] == above[2] ? 0 : above[0] == above[2] ? 1 : 2;
        std::rotate(at, at + lone, at + 3);
        for (int i = 1; i < 3; ++i) {
            const ImDrawVert from = dl->VtxBuffer[static_cast<int>(base + at[0])];
            const ImDrawVert to = dl->VtxBuffer[static_cast<int>(base + at[i])];
            const float k = (line - from.pos.y) / (to.pos.y - from.pos.y);
            ImDrawVert v;
            v.pos = ImVec2(from.pos.x + (to.pos.x - from.pos.x) * k, line);
            v.uv = ImVec2(from.uv.x + (to.uv.x - from.uv.x) * k, from.uv.y + (to.uv.y - from.uv.y) * k);
            v.col = Col::Mix(from.col, to.col, k);
            dl->VtxBuffer.push_back(v);
        }
        const ImDrawIdx p = static_cast<ImDrawIdx>(next), q = static_cast<ImDrawIdx>(next + 1);
        CutTriangle(dl, base, at[0], p, q, ys + 1, count - 1);
        CutTriangle(dl, base, p, at[1], at[2], ys + 1, count - 1);
        CutTriangle(dl, base, p, at[2], q, ys + 1, count - 1);
        return;
    }
    for (const ImDrawIdx i : at) dl->IdxBuffer.push_back(i);
}

}  // namespace

void FadeBelow(ImDrawList* dl, float from, float to) {
    if (!dl || to <= from) return;

    const float ys[] = {from, to};
    ImVector<ImDrawIdx> whole;
    whole.swap(dl->IdxBuffer);
    dl->IdxBuffer.reserve(whole.Size + whole.Size / 8);
    for (ImDrawCmd& cmd : dl->CmdBuffer) {
        const int first = static_cast<int>(cmd.IdxOffset);
        const int start = dl->IdxBuffer.Size;
        for (int i = first; i + 2 < first + static_cast<int>(cmd.ElemCount); i += 3) {
            // Most triangles are clear of both lines and stay as they are.
            const auto y = [&](int corner) { return dl->VtxBuffer.Data[cmd.VtxOffset + whole.Data[i + corner]].pos.y; };
            const float low = std::min(std::min(y(0), y(1)), y(2)), high = std::max(std::max(y(0), y(1)), y(2));
            if ((low > from - 0.01f || high < from + 0.01f) && (low > to - 0.01f || high < to + 0.01f)) {
                dl->IdxBuffer.resize(dl->IdxBuffer.Size + 3);
                std::memcpy(dl->IdxBuffer.Data + dl->IdxBuffer.Size - 3, whole.Data + i, 3 * sizeof(ImDrawIdx));
                continue;
            }
            CutTriangle(dl, cmd.VtxOffset, whole[i], whole[i + 1], whole[i + 2], ys, 2);
        }
        cmd.IdxOffset = static_cast<unsigned>(start);
        cmd.ElemCount = static_cast<unsigned>(dl->IdxBuffer.Size - start);
    }
    // Where the list goes on writing.
    dl->_VtxCurrentIdx = static_cast<unsigned>(dl->VtxBuffer.Size) - dl->_CmdHeader.VtxOffset;
    dl->_VtxWritePtr = dl->VtxBuffer.Data + dl->VtxBuffer.Size;
    dl->_IdxWritePtr = dl->IdxBuffer.Data + dl->IdxBuffer.Size;

    FadeOut(dl, 0, ImVec2(0.f, from), ImVec2(0.f, to));
}

int DimBegin() { return ImGui::GetWindowDrawList()->VtxBuffer.Size; }

void DimEnd(int firstVertex, float alpha) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!dl || firstVertex < 0 || firstVertex >= dl->VtxBuffer.Size) return;

    alpha = std::clamp(alpha, 0.f, 1.f);
    for (int i = firstVertex; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        const int a = (v.col >> IM_COL32_A_SHIFT) & 0xFF;
        v.col = (v.col & ~IM_COL32_A_MASK) |
                (static_cast<ImU32>(static_cast<int>(static_cast<float>(a) * alpha))
                 << IM_COL32_A_SHIFT);
    }
}

namespace {

// The vertex sweep DimEnd does, over a whole buffer.
void ScaleAlpha(ImDrawList* dl, float alpha) {
    if (!dl) return;
    for (ImDrawVert& v : dl->VtxBuffer) {
        const int a = (v.col >> IM_COL32_A_SHIFT) & 0xFF;
        v.col = (v.col & ~IM_COL32_A_MASK) |
                (static_cast<ImU32>(static_cast<int>(static_cast<float>(a) * alpha))
                 << IM_COL32_A_SHIFT);
    }
}

}  // namespace

void FadeWindowTree(const char* rootName, float alpha) {
    if (!rootName || alpha >= 0.999f) return;
    alpha = std::clamp(alpha, 0.f, 1.f);

    ImGuiContext* g = ImGui::GetCurrentContext();
    ImGuiWindow* root = ImGui::FindWindowByName(rootName);
    if (!g || !root) return;

    // Walked by root so the panel and its child regions fade, while popups and
    // tooltips (their own roots) are left alone.
    for (ImGuiWindow* w : g->Windows) {
        if (!w || !w->Active || w->RootWindow != root) continue;
        // Never scale a shared draw list twice.
        if (w != root && w->DrawList == root->DrawList) continue;
        ScaleAlpha(w->DrawList, alpha);
    }
}

void GradientRect(ImDrawList* dl, ImVec2 min, ImVec2 max, ImU32 top, ImU32 bottom, float rounding,
                  ImDrawFlags corners) {
    if (!dl || max.y <= min.y) return;

    // AddRectFilledMultiColor ignores rounding. Fill the rounded shape flat, then
    // repaint its vertices by height.
    const int first = dl->VtxBuffer.Size;
    dl->AddRectFilled(min, max, top, rounding, corners);
    GradientPaint(dl, first, ImVec2(min.x, min.y), ImVec2(min.x, max.y), top, bottom);
}

namespace {

// Samples a stop list at `d` (0..1). End colours hold outside the range, and
// between stops it lerps per channel in sRGB.
[[nodiscard]] ImU32 SampleStops(const ColorStop* stops, int count, float d) {
    if (d <= stops[0].at) return stops[0].col;
    for (int i = 1; i < count; ++i) {
        if (d <= stops[i].at) {
            const float span = stops[i].at - stops[i - 1].at;
            return Col::Mix(stops[i - 1].col, stops[i].col,
                            span > 1e-6f ? (d - stops[i - 1].at) / span : 0.f);
        }
    }
    return stops[count - 1].col;
}

// How far a rounded rect's side wall has curved in at height `y`. Zero between
// the corners. Shared so hand-built shapes end on the same curve ImGui draws.
[[nodiscard]] float WallInset(float y, float top, float bottom, float r) {
    if (r <= 0.f) return 0.f;
    const float dy = (y < top + r)      ? (top + r) - y
                     : (y > bottom - r) ? y - (bottom - r)
                                        : 0.f;
    if (dy <= 0.f) return 0.f;
    const float c = std::min(dy, r);
    return r - std::sqrt(std::max(r * r - c * c, 0.f));
}

// Rows are 1px apart inside the corner bands and this far apart elsewhere.
// The gradient is smooth away from the corners, but a stepped corner arc shows.
constexpr float kMeshRowStep = 6.f;
constexpr float kMeshColWidth = 40.f;
constexpr int kMaxMeshRows = 512;

}  // namespace

void RadialGradientRect(ImDrawList* dl, ImVec2 min, ImVec2 max, ImVec2 centre, ImVec2 radii,
                        const ColorStop* stops, int stopCount, float rounding) {
    if (!dl || !stops || stopCount <= 0) return;

    const float w = max.x - min.x;
    const float h = max.y - min.y;
    if (w <= 1.f || h <= 1.f) return;

    mesh::Key key(dl, mesh::kRadial);
    key << min << max << centre << radii << rounding;
    for (int i = 0; i < stopCount; ++i) key << stops[i].at << stops[i].col;
    const mesh::Kept kept(dl, key);
    if (kept) return;

    const float r = std::clamp(rounding, 0.f, std::min(w, h) * 0.5f);

    // The gradient is an ellipse, so distance is normalised per axis.
    const float cx = min.x + centre.x * w;
    const float cy = min.y + centre.y * h;
    const float rx = std::max(radii.x * w, 1e-3f);
    const float ry = std::max(radii.y * h, 1e-3f);

    // Both steps are budgeted against the row cap, so a large rect coarsens
    // instead of running out of rows.
    const float cornerStep =
        std::max(1.f, 2.f * r / (static_cast<float>(kMaxMeshRows) * 0.4f));
    const float rowStep = std::max(
        kMeshRowStep, (h - 2.f * r) / (static_cast<float>(kMaxMeshRows) * 0.5f));

    float ys[kMaxMeshRows];
    int rows = 0;
    for (float y = min.y;;) {
        ys[rows++] = y;
        if (y >= max.y || rows >= kMaxMeshRows - 1) {
            if (ys[rows - 1] < max.y) ys[rows++] = max.y;
            break;
        }
        const bool inCorner = (y < min.y + r) || (y > max.y - r);
        y = std::min(y + (inCorner ? cornerStep : rowStep), max.y);
    }
    if (rows < 2) return;

    const int cols = std::clamp(static_cast<int>(w / kMeshColWidth), 4, 96);
    const int cols1 = cols + 1;

    const int vtxCount = rows * cols1;
    const int idxCount = (rows - 1) * cols * 6;

    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();

    // Read after the reserve. PrimReserve may start a new draw command and reset
    // _VtxCurrentIdx to 0.
    dl->PrimReserve(idxCount, vtxCount);
    const unsigned int base = dl->_VtxCurrentIdx;

    for (int ri = 0; ri < rows; ++ri) {
        const float y = ys[ri];

        // Corners come from insetting each row to the arc. ImGui can't clip to a
        // rounded path.
        const float inset = WallInset(y, min.y, max.y, r);

        const float x0 = min.x + inset;
        const float x1 = max.x - inset;
        const float ny = (y - cy) / ry;

        for (int ci = 0; ci < cols1; ++ci) {
            const float x = x0 + (x1 - x0) * (static_cast<float>(ci) / static_cast<float>(cols));
            const float nx = (x - cx) / rx;
            const float d = std::min(std::sqrt(nx * nx + ny * ny), 1.f);

            dl->_VtxWritePtr->pos = ImVec2(x, y);
            dl->_VtxWritePtr->uv = uv;
            dl->_VtxWritePtr->col = SampleStops(stops, stopCount, d);
            ++dl->_VtxWritePtr;
        }
    }

    for (int ri = 0; ri + 1 < rows; ++ri) {
        const unsigned int top = base + static_cast<unsigned int>(ri * cols1);
        const unsigned int bot = top + static_cast<unsigned int>(cols1);
        for (int ci = 0; ci < cols; ++ci) {
            const unsigned int c = static_cast<unsigned int>(ci);
            dl->_IdxWritePtr[0] = static_cast<ImDrawIdx>(top + c);
            dl->_IdxWritePtr[1] = static_cast<ImDrawIdx>(top + c + 1);
            dl->_IdxWritePtr[2] = static_cast<ImDrawIdx>(bot + c + 1);
            dl->_IdxWritePtr[3] = static_cast<ImDrawIdx>(top + c);
            dl->_IdxWritePtr[4] = static_cast<ImDrawIdx>(bot + c + 1);
            dl->_IdxWritePtr[5] = static_cast<ImDrawIdx>(bot + c);
            dl->_IdxWritePtr += 6;
        }
    }

    dl->_VtxCurrentIdx += static_cast<unsigned int>(vtxCount);
}

// The glass card. A translucent white gradient, so it picks up the ground behind
// it. A hairline border, which is what marks the card on a dark theme. And a
// one-pixel highlight on the top edge, which makes it read as glass.
void GlassRect(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, float strength,
               ImU32 border) {
    if (!dl || max.y <= min.y || max.x <= min.x) return;

    const Theme& t = T();
    strength = std::clamp(strength, 0.f, 2.f);

    GradientRect(dl, min, max, Col::White(0.045f * strength), Col::White(0.012f * strength),
                 rounding);

    dl->AddRect(min, max, border ? border : t.color.strokeSoft, rounding, 0, 1.f);

    // Inset from the corners so the highlight doesn't ride around the curve.
    const float inset = rounding * 0.8f;
    if (max.x - min.x > inset * 2.f) {
        dl->AddLine(ImVec2(min.x + inset, min.y + 1.f),
                    ImVec2(max.x - inset, min.y + 1.f), Col::White(0.05f * strength), 1.f);
    }
}

void AccentEdge(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, ImU32 col, float thickness,
                float coverage, EdgeSide side) {
    if (!dl || (col & IM_COL32_A_MASK) == 0) return;

    const float w = max.x - min.x;
    const float h = max.y - min.y;
    if (w <= 0.f || h <= 0.f || thickness <= 0.f) return;

    // Clamped the way ImGui clamps its rounded rect, so this traces the same arc.
    const float r = std::clamp(rounding, 0.f, std::min(w, h) * 0.5f);
    const float bar = std::min(thickness, w);

    const float cover = std::clamp(coverage, 0.f, 1.f);
    const float mid = (min.y + max.y) * 0.5f;
    float y0 = mid - h * cover * 0.5f;
    float y1 = mid + h * cover * 0.5f;

    const float arcTop = min.y + r;
    const float arcBot = max.y - r;

    // A marker shorter than the box is a pill, so keep it out of the corners.
    // Full coverage is meant to follow the curve and uses the polygon below.
    if (cover < 1.f && arcBot > arcTop) {
        y0 = std::max(y0, arcTop);
        y1 = std::min(y1, arcBot);
    }

    // Past this point the wall has curved in further than the bar is wide.
    // A bar at least as wide as the radius reaches the end of the box.
    const float reach = (bar >= r) ? r : std::sqrt(std::max(2.f * r * bar - bar * bar, 0.f));
    y0 = std::max(y0, min.y + (r - reach));
    y1 = std::min(y1, max.y - (r - reach));
    if (y1 - y0 <= 0.5f) return;

    // Clear of both arcs. ImGui's rounded rect anti-aliases better than the polygon.
    if (y0 >= arcTop && y1 <= arcBot) {
        const float x0 = (side == EdgeSide::Left) ? min.x : max.x - bar;
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + bar, y1), col, bar * 0.5f);
        return;
    }

    // The span reaches into a corner, so the wall side follows the arc. Outline
    // is the top end, down the inner edge, the bottom end, then back up the wall.
    constexpr int kArcSegs = 10;
    constexpr int kMaxPts = kArcSegs * 2 + 8;
    ImVec2 pts[kMaxPts];
    int n = 0;

    // `u` is distance from the wall, so the right side is a mirror.
    const auto add = [&](float u, float y) {
        if (n >= kMaxPts) return;
        const float x = (side == EdgeSide::Left) ? min.x + u : max.x - u;
        if (n > 0 && std::fabs(pts[n - 1].x - x) < 0.05f && std::fabs(pts[n - 1].y - y) < 0.05f)
            return;   // skip repeated points at the tip
        pts[n++] = ImVec2(x, y);
    };

    add(WallInset(y0, min.y, max.y, r), y0);
    add(bar, y0);
    add(bar, y1);
    add(WallInset(y1, min.y, max.y, r), y1);

    // Back up the wall. Each arc drops its last sample because the polygon
    // closes onto pts[0].
    if (y1 > arcBot) {
        for (int i = 1; i < kArcSegs; ++i) {
            const float y = y1 + (arcBot - y1) * (static_cast<float>(i) / kArcSegs);
            add(WallInset(y, min.y, max.y, r), y);
        }
    }
    if (arcBot > arcTop) {
        add(0.f, arcBot);
        add(0.f, arcTop);
    }
    if (y0 < arcTop) {
        for (int i = 1; i < kArcSegs; ++i) {
            const float y = arcTop + (y0 - arcTop) * (static_cast<float>(i) / kArcSegs);
            add(WallInset(y, min.y, max.y, r), y);
        }
    }
    if (n < 3) return;

    // Mirroring reversed the winding. The triangulator copes, but the AA fringe
    // would grow inwards and leave the edge a pixel light.
    if (side == EdgeSide::Right) {
        for (int i = 0, j = n - 1; i < j; ++i, --j) {
            const ImVec2 tmp = pts[i];
            pts[i] = pts[j];
            pts[j] = tmp;
        }
    }

    dl->AddConcavePolyFilled(pts, n, col);
}

void DropShadow(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, float strength) {
    if (!dl || strength <= 0.f) return;

    // Concentric rects with falling alpha. Quadratic falloff, since linear looks
    // like a hard outline. Wide and faint so it never reads as a black halo.
    // The spread scales, or it shrinks to a hairline at 4K.
    const ImU32 shade = T().color.shade;
    constexpr int kLayers = 8;
    const float step = Px(3.2f);
    for (int i = kLayers; i >= 1; --i) {
        const float spread = static_cast<float>(i) * step;
        const float t = static_cast<float>(i) / kLayers;
        const float alpha = strength * (1.f - t) * (1.f - t) * 0.30f;
        dl->AddRectFilled(ImVec2(min.x - spread, min.y - spread + Px(2.f)),
                          ImVec2(max.x + spread, max.y + spread + Px(5.f)),
                          Col::Alpha(shade, alpha), rounding + spread);
    }
}

namespace {

// `anchorMin` to `anchorMax` is what the tooltip is about. It goes below and right of it, and
// flips to the other side at a screen edge.
void TooltipFor(const char* text, float wrapWidth, ImVec2 anchorMin, ImVec2 anchorMax, ImVec2 gap) {
    if (!text || !*text) return;

    // One tooltip a frame, first caller wins. With nested hover regions the inner
    // one runs first, and it is the more specific.
    static int shownFrame = -1;
    const int frame = ImGui::GetFrameCount();
    if (shownFrame == frame) return;
    shownFrame = frame;

    text = Tr(text);

    const Theme& t = T();
    const float wrap = wrapWidth > 0.f ? wrapWidth : Px(240.f);
    const ImVec2 pad(t.space.sm + Px(2.f), Px(6.f));

    ImFont* font = render::Fonts::At(t.type.micro, render::Weight::SemiBold);
    const float px = ImPx(t.type.micro);
    ImVec2 size = font ? font->CalcTextSizeA(px, FLT_MAX, wrap, text)
                       : MeasureText(t.type.micro, text);
    size.x = std::min(size.x, wrap);

    ImVec2 pos(anchorMin.x + gap.x, anchorMax.y + gap.y);
    const ImVec2 box = size + pad * 2.f;

    // Flip rather than clamp at the screen edge, or it covers what it describes.
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    if (pos.x + box.x > screen.x) pos.x = anchorMax.x - box.x - Px(8.f);
    if (pos.y + box.y > screen.y) pos.y = anchorMin.y - box.y - Px(8.f);

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    DropShadow(dl, pos, pos + box, t.radius.sm, t.elev.modal);

    // Darker than the panel, with a hairline to separate it.
    dl->AddRectFilled(pos, pos + box, Col::Mix(t.color.veil, t.color.surface, 0.35f), t.radius.sm);
    dl->AddRect(pos, pos + box, t.color.stroke, t.radius.sm, 0, 1.f);

    if (font) {
        dl->AddText(font, px, pos + pad, t.color.inkMute, text, nullptr, wrap);
    }
}

}  // namespace

void Tooltip(const char* text, float wrapWidth) {
    const ImVec2 at = ImGui::GetMousePos();
    TooltipFor(text, wrapWidth, at, at, ImVec2(Px(14.f), Px(18.f)));
}

void TooltipAt(const char* text, ImVec2 min, ImVec2 max, float wrapWidth) {
    TooltipFor(text, wrapWidth, min, max, ImVec2(0.f, Px(6.f)));
}

// Indicators
namespace {

// Chip size, shared by ChipSize and the draw so the two can't drift.
ImVec2 ChipBox(const char* text, bool hasIcon) {
    const Theme& t = T();
    const ImVec2 size = MeasureText(t.type.micro, text);
    const float iconSize = hasIcon ? Px(12.f) : 0.f;
    const float gap = hasIcon ? Px(6.f) : 0.f;
    const ImVec2 pad(Px(10.f), Px(4.f));
    return ImVec2(size.x + iconSize + gap + pad.x * 2.f, size.y + pad.y * 2.f);
}

// The shared chip behind Pill and Badge. They differ only in colours.
void ChipItem(const char* text, IconRef icon, ImU32 fill, ImU32 border, ImU32 iconCol,
              ImU32 textCol) {
    // Translated before sizing, same as ChipSize, so a caller's measure matches.
    text = Tr(text);
    const Theme& t = T();
    const float iconSize = icon.Empty() ? 0.f : Px(12.f);
    const float gap = icon.Empty() ? 0.f : Px(6.f);
    const ImVec2 pad(Px(10.f), Px(4.f));
    const ImVec2 box = ChipBox(text, !icon.Empty());

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(pos, pos + box, fill, t.radius.pill);
    dl->AddRect(pos, pos + box, border, t.radius.pill, 0, 1.f);

    const float cy = pos.y + box.y * 0.5f;

    float x = pos.x + pad.x;
    if (!icon.Empty()) {
        DrawIconRef(dl, icon, ImVec2(x + iconSize * 0.5f, cy), iconSize, iconCol, 1.25f);
        x += iconSize + gap;
    }
    // Centred on the ink, not top-aligned in the padding. Top-aligned text keeps
    // room for descenders and a capital word rides high in the pill.
    DrawString(dl, t.type.micro, ImVec2(x, TextTopForCentre(t.type.micro, cy, TextWeight::Medium)),
               textCol, text, nullptr, TextWeight::Medium);

    ImGui::Dummy(box);
}

}  // namespace

ImVec2 ChipSize(const char* text, bool hasIcon) {
    if (!text || !*text) return ImVec2(0.f, 0.f);
    return ChipBox(Tr(text), hasIcon);
}

void Pill(const char* text, IconRef icon, Tile tone) {
    const Theme& t = T();
    const ThemeTile& hue = Tone(tone);
    // White fill, with only the icon in the hue. A hue-filled pill would fight
    // the icon tiles. The label is a little brighter than inkMute so it stays
    // readable on the fill.
    ChipItem(text, icon, Col::White(0.05f), t.color.strokeSoft, hue.text,
             Col::Mix(t.color.inkMute, t.color.ink, 0.24f));
}

// An on/off readout. A lamp, a tracked label and the state word. A dot rather
// than a ring, since a ring reads as a percentage.
void StatusChip(const char* label, const char* value, bool ok, float width) {
    label = Tr(label);
    value = value ? Tr(value) : nullptr;

    const Theme& t = T();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float padL = Px(10.f);
    const float padR = Px(12.f);
    const float dot = Px(8.f);
    const float gap = Px(10.f);
    const float labelSize = t.type.micro * 0.91f;

    const float labelW = MeasureTracked(labelSize, label, 0.12f);
    const float valueW = value ? MeasureText(t.type.micro, value).x : 0.f;
    const float height = t.type.micro * 1.4f + Px(7.f) * 2.f;

    const float natural = padL + dot + gap + labelW + gap + valueW + padR;
    if (width <= 0.f) width = std::max(natural, Px(118.f));

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 max(pos.x + width, pos.y + height);

    dl->AddRectFilled(pos, max, Col::White(0.04f), t.radius.sm);
    dl->AddRect(pos, max, t.color.strokeSoft, t.radius.sm, 0, 1.f);

    const ImU32 lamp = ok ? t.color.ok : Col::Mix(t.color.inkFaint, t.color.veil, 0.15f);
    const ImVec2 c(pos.x + padL + dot * 0.5f, (pos.y + max.y) * 0.5f);
    dl->AddCircleFilled(c, dot * 0.5f, lamp, 16);

    DrawTracked(dl, labelSize, ImVec2(pos.x + padL + dot + gap, c.y - labelSize * 0.62f),
                Col::Mix(t.color.inkFaint, t.color.inkMute, 0.45f), label, 0.12f);

    if (value) {
        DrawString(dl, t.type.micro, ImVec2(max.x - padR - valueW, c.y - t.type.micro * 0.62f),
                   ok ? Tone(Tile::Emerald).text : t.color.inkFaint, value, nullptr,
                   TextWeight::Semibold);
    }

    ImGui::Dummy(ImVec2(width, height));
}

void Badge(const char* text, ImU32 color, IconRef icon) {
    // Tinted fill and edge. Louder than a Pill because it shows a state.
    ChipItem(text, icon, Col::Alpha(color, 0.14f), Col::Alpha(color, 0.30f), color,
             Col::Mix(color, Col::White(), 0.35f));
}

void Tag(const char* text) {
    if (!text || !*text) return;
    text = Tr(text);

    const Theme& t = T();
    const float size = t.type.micro * 0.86f;
    const float textW = MeasureTracked(size, text, 0.14f);
    const ImVec2 pad(t.space.sm, Px(3.f));
    const ImVec2 box(textW + pad.x * 2.f, size + pad.y * 2.f);

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(pos, pos + box, Col::White(0.05f), t.radius.pill);
    dl->AddRect(pos, pos + box, t.color.strokeSoft, t.radius.pill, 0, 1.f);
    DrawTracked(dl, size, ImVec2(pos.x + pad.x, pos.y + pad.y), t.color.inkFaint, text, 0.14f);

    ImGui::Dummy(box);
}

void ProgressBar(float t01, float height) {
    const Theme& t = T();
    if (height <= 0.f) height = Px(6.f);

    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    t01 = std::clamp(t01, 0.f, 1.f);
    const float r = height * 0.5f;

    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + height), Col::White(0.08f), r);

    if (t01 > 0.001f) {
        const float end = pos.x + std::max(w * t01, height);
        const ImVec2 min = pos;
        const ImVec2 max(end, pos.y + height);
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(min, max, t.color.accent, r);
        GradientPaint(dl, first, min, ImVec2(max.x, min.y), t.color.accent, t.color.accentDeep);
    }
    ImGui::Dummy(ImVec2(w, height));
}

void DrawSpinner(ImDrawList* dl, ImVec2 centre, float radius) {
    DrawSpinner(dl, centre, radius, T().color.accent);
}

void DrawSpinner(ImDrawList* dl, ImVec2 centre, float radius, ImU32 colour) {
    if (!dl || radius <= 0.f) return;

    const float time = static_cast<float>(ImGui::GetTime());

    // The arc also changes length. A fixed arc looks stuck when the frame rate dips.
    const float spin = time * 3.2f;
    const float sweep = 1.2f + 0.8f * std::sin(time * 2.f);
    const float thickness = std::max(Px(2.f), radius * 0.26f);

    // A faint track ring so the arc doesn't float in empty space.
    dl->AddCircle(centre, radius, Col::Alpha(colour, 0.14f), 0, thickness);

    dl->PathClear();
    dl->PathArcTo(centre, radius, spin, spin + sweep, 28);
    dl->PathStroke(colour, 0, thickness);
}

void Spinner(float radius) {
    if (radius <= 0.f) radius = Px(9.f);

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    DrawSpinner(ImGui::GetWindowDrawList(), ImVec2(pos.x + radius, pos.y + radius), radius);
    ImGui::Dummy(ImVec2(radius * 2.f, radius * 2.f));
}

void EmptyState(IconRef icon, const char* title, const char* body) {
    EmptyState(icon, title, body, nullptr);
}

bool EmptyState(IconRef icon, const char* title, const char* body, const char* action) {
    // Translated before measuring, since a translation is rarely the same length.
    title = title ? Tr(title) : nullptr;
    body = body ? Tr(body) : nullptr;

    const Theme& t = T();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 origin = ImGui::GetCursorScreenPos();

    const float gap = t.space.md;
    const float wrap = std::min(avail.x, Px(360.f));

    // Measured first because the block is centred in the region, not stacked
    // from the cursor.
    const float titleH = (title && *title) ? t.type.h2 * 1.8f : 0.f;
    const float bodyH = (body && *body) ? WrappedTextHeight(body, t.type.small, wrap, 1.6f) : 0.f;

    // Centred on a fixed two-line body, not the real one. Otherwise two notices
    // side by side put their marks at different heights just because their text
    // wraps differently. Same line advance as WrappedTextHeight.
    const float bodySlot =
        (body && *body) ? t.type.small * render::Fonts::Scale() * 1.6f * 2.f : 0.f;

    // The glyph shrinks and then goes when the region is too short, since the
    // words matter more. Overflowing would make the region scroll.
    float glyph = Px(56.f);
    const float actionH = (action && *action) ? gap + ControlHeight() : 0.f;
    // Against the larger of the real body and the slot, so both blocks fit and a
    // long body can shift down instead of clipping.
    if (avail.y > 0.f)
        glyph = std::min(glyph, avail.y - titleH - std::max(bodyH, bodySlot) - actionH - gap);
    if (glyph < Px(20.f)) glyph = 0.f;  // too small to read as a mark

    const float slotBlockH = glyph + (glyph > 0.f ? gap : 0.f) + titleH + bodySlot + actionH;
    const float realBlockH = glyph + (glyph > 0.f ? gap : 0.f) + titleH + bodyH + actionH;

    // Never above the region's top edge.
    float top = origin.y + std::max((avail.y - slotBlockH) * 0.5f, 0.f);

    // Shift up only when the real body would otherwise be clipped, as in a
    // fixed-height box with no scrollbar (BoxedEmptyState).
    if (avail.y > 0.f && top + realBlockH > origin.y + avail.y)
        top = origin.y + std::max(avail.y - realBlockH, 0.f);

    const float cx = origin.x + avail.x * 0.5f;

    // Bare and faint. An empty state shouldn't out-shout the content it stands in for.
    if (glyph > 0.f) DrawIconRef(dl, icon, ImVec2(cx, top + glyph * 0.5f), glyph, Col::White(0.10f));

    float y = top + (glyph > 0.f ? glyph + gap : 0.f);

    if (title && *title) {
        const ImVec2 ts = MeasureText(t.type.h2, title, nullptr, TextWeight::Semibold);
        DrawString(dl, t.type.h2, ImVec2(cx - ts.x * 0.5f, y), t.color.ink, title, nullptr,
                   TextWeight::Semibold);
        y += titleH;
    }

    if (body && *body) {
        // Centred per line to sit under the centred glyph.
        WrappedTextCentred(dl, body, t.type.small, ImVec2(cx - wrap * 0.5f, y), wrap,
                           Col::Alpha(t.color.inkFaint, 0.85f), 1.6f);
        y += bodyH;
    }

    bool pressed = false;
    if (actionH > 0.f) {
        y += gap;
        const float width = ButtonWidth(action, ButtonStyle::Secondary);
        ImGui::SetCursorScreenPos(ImVec2(std::round(cx - width * 0.5f), y));
        pressed = Button(action, ButtonStyle::Secondary, ImVec2(width, 0.f));
        y += ControlHeight();
        ImGui::SetCursorScreenPos(origin);
    }

    // Everything above went straight to the draw list, so claim the space for
    // ImGui's layout.
    ImGui::Dummy(ImVec2(avail.x, std::max(avail.y, y - origin.y)));
    return pressed;
}

void FocusRing(ImDrawList* dl, ImVec2 min, ImVec2 max, float radius, float unit, ImU32 colour) {
    const ImU32 ring = colour ? colour : T().color.accent;
    for (int i = 2; i >= 1; --i) {
        const float grow = unit * static_cast<float>(i);
        dl->AddRect(min - ImVec2(grow, grow), max + ImVec2(grow, grow), Col::Alpha(ring, 0.08f),
                    radius + grow, 0, unit);
    }
    dl->AddRectFilled(min, max, Col::White(0.06f), radius);
    dl->AddRect(min, max, ring, radius, 0, unit);
}

int detail::ResetDisplayDepth() {
    const int left = g_displayDepth > 0 ? g_displayDepth : 0;
    g_displayDepth = 0;
    return left;
}

}  // namespace xt::novus
