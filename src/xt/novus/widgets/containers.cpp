// Icon tiles, cards, page and section headings, tab strips, the navigation
// rail, list rows, action cards, log rows, stat tiles and the scrollbar.

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "xt/novus/support.h"
#include "xt/novus/anim.h"
#include "xt/novus/color.h"
#include "xt/novus/focus.h"
#include "xt/novus/icons.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus {

// Titles, headings, tab names, rail labels, rows, readouts, action cards and log lines
// are translated here, not at the call sites. Ids still come from the raw string.
using core::Tr;

namespace {

struct CardFrame {
    ImVec2 origin;
    ImGuiID id;
    // A fixed-size card's height is the caller's. Nothing to cache, and no gap after it.
    bool fixed;
    // CardBegin opened a scroll region for the body. The cached height is then what the
    // content wanted, not the clipped box.
    bool scrolling;
    // Header band plus top pad. CardEnd needs it to rebuild the natural height from the
    // clipped body's extent.
    float chromeH;
    // ItemSpacing.y when the body was sized. Both sides of the clip test must count the
    // same number of these or the card oscillates.
    float spacing;
    // Height something inside took only because the card was pinned taller. See CardFilled.
    float filled;
    // How much natural height the contents could give up to meet a short pin. 0 means none.
    float absorb;
    // Last frame's measurement and give-back, for CardEnd to fall back on when nothing
    // measured this frame.
    float wanted;
    float wantedAbsorb;
    // The trailing gap the last item claimed but did not paint, and the cursor it left.
    // CardEnd uses them to tell if that item ended the card. See NoteTrailingGap.
    float trailGap;
    float trailY;
    // Taken from the bottom pad so pinned contents fit instead of clipping behind a
    // scrollbar.
    float trim;
    // Fields below sit outside the braced initialiser in CardBegin, so they carry default
    // initialisers. A field added mid-list would shift every value in it.
    // Header band height and card width, for CardHeaderBegin. The band's geometry is gone
    // by then. headerH of 0 means no header.
    float headerH = 0.f;
    float width = 0.f;
    // Screen x where the title and count chip end. A header slot that would cover the title
    // is refused and drops into the body.
    float titleRight = 0.f;
    // Width of the band's right end already taken by slots, plus gaps. A card can hold
    // several slots, so they stack leftwards in call order.
    float headerUsed = 0.f;
    // Header icon tile rect and its description. See CardAbout. Both are painted at CardEnd,
    // when the band is gone. An empty rect means no tile (no icon, or a centred header), so
    // the description goes in the body.
    ImVec2 tileMin{};
    ImVec2 tileMax{};
    std::string about;
    // Where the layout cursor was when CardHeaderBegin took it away.
    ImVec2 headerReturn{};
    // Set when the caller saw two scrollbars last frame (CardPinHint). CardIsScrolling then
    // says yes, so a list inside hands its content over.
    bool forcedHandover = false;
    // Seen again this frame. Keeps the correction latched while the card still clips.
    bool sawInnerBar = false;
    // Pinned height, 0 when none. A notice can grow into this minus the measured height.
    // See CardNoticeHeight.
    float pinned = 0.f;
    // The last notice drawn (BoxedEmptyState), with its key, extra height and the cursor it left.
    // A notice that ends the card takes its leftover room. Only CardEnd can tell if it did.
    ImGuiID noticeKey = 0;
    unsigned noticeSeq = 0;
    float noticeExtra = 0.f;
    float noticeY = 0.f;
};

std::vector<CardFrame> g_cardStack;

// The last card's measurement corrections, for the caller that chose the pin. See
// CardOverflow and CardStretch in widgets.h. Both are needed to recover the natural height.
float g_cardOverflow = 0.f;
float g_cardStretch = 0.f;
float g_cardAbsorb = 0.f;

// The pinning caller's measured height, give-back and last clip state. See CardPinHint.
float g_pinHintHeight = 0.f;
float g_pinHintAbsorb = 0.f;
bool g_pinHintWasClipped = false;
bool g_pinHintDoubleBarred = false;
// Tallest height measured while clipped. Lets the release test tell real shrinking from
// the ~20px clipped/unclipped wobble. 0 when not clipped.
float g_pinHintClipPeak = 0.f;
bool g_pinHintSet = false;

// Whether any card since CardMeasureReset clipped. The grid lends it back through
// CardPinHint so the clip decision knows its last answer.
bool g_cardDidClip = false;

// Whether any of them also had a nested scrollbar. Same round trip. See CardPinHint.
bool g_cardDidDoubleBar = false;

// Tallest clipped measurement in the cell, for releasing the sticky clip bit. 0 when
// nothing clipped, which re-arms the release.
float g_cardClipPeak = 0.f;

// Whether OverlayScrollbar drew a bar since the last card body opened. Cleared there,
// read at CardEnd.
bool g_barDrawnInBody = false;

// The rail column. Each entry is a glyph with the page's name under it. Wide enough for a
// nine letter name like Commander at the smallest scale, where text is widest for its size.
constexpr float kRailWidthRef = 88.f;
constexpr float kRailItemWRef = 80.f;
constexpr float kRailItemHRef = 56.f;

// Most entries the rail shows at once. Past this it scrolls. A fixed cap keeps the rail
// the same on every monitor and scale, and leaves air at the top and bottom.
constexpr int kRailMaxVisible = 8;

// How far an entry may hang out of the viewport before it is gone, as a fraction of the
// square. At 0.55 the clip edge only cuts something near zero alpha, and fully visible
// entries are never dimmed.
constexpr float kRailFadeSpan = 0.55f;

// Count chip height. Callers need it before placing one on a midline. It comes from the
// type size, never a measured height.
float CountChipHeight() {
    const Theme& t = T();
    return t.type.micro + Px(2.f) * 2.f;
}

// Placed by left edge and centre line. A measured text height is the font's full
// ascent-to-descent box, taller than the type size, so anything hung on a midline uses
// the type token. See primitives.cpp. Returns its width.
float DrawHeadingChip(ImDrawList* dl, float x, float cy, float height, const char* text, ImU32 fill, ImU32 edge,
                      ImU32 ink) {
    const Theme& t = T();
    const float size = t.type.micro;
    const float width = MeasureText(size, text, nullptr, TextWeight::Semibold).x + t.space.sm * 2.f;
    const float radius = t.radius.sm * 0.75f;
    const ImVec2 min(x, cy - height * 0.5f);
    const ImVec2 max(x + width, min.y + height);
    dl->AddRectFilled(min, max, fill, radius);
    dl->AddRect(min, max, edge, radius, 0, 1.f);
    DrawString(dl, size, ImVec2(min.x + t.space.sm, TextTopForCentre(size, cy, TextWeight::Semibold)), ink, text,
               nullptr, TextWeight::Semibold);
    return width;
}

// How much a section holds, in its own hue.
float DrawCountChip(ImDrawList* dl, float x, float cy, const ThemeTile& hue, int count) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d", count);
    return DrawHeadingChip(dl, x, cy, CountChipHeight(), buf, hue.soft, Col::Alpha(hue.from, 0.28f), hue.text);
}

// How many of a card's rows are on, in the accent, like the rows themselves.
float DrawOnChip(ImDrawList* dl, float x, float cy, int count) {
    const Theme& t = T();
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%d on", count);
    return DrawHeadingChip(dl, x, cy, Px(18.f), buf, t.color.accentWash, Col::Alpha(t.color.accent, 0.45f),
                           Col::Lighten(t.color.accent, 0.6f));
}

}  // namespace

// Icon tile. A diagonal gradient and a white highlight along the top edge, so a column
// of tiles doesn't read as a colour picker. No cast shadow, it doesn't port to a draw list.
void DrawIconTile(ImDrawList* dl, ImVec2 min, ImVec2 max, Tile tone, IconRef icon, float radius,
                  float lift, float glyphFrac) {
    if (!dl || max.x <= min.x || max.y <= min.y) return;

    const ThemeTile& hue = Tone(tone);
    const float side = std::min(max.x - min.x, max.y - min.y);
    if (radius <= 0.f) radius = std::max(Px(4.f), side * 0.31f);

    {
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(min, max, hue.from, radius);
        // A 140 degree diagonal, running down and right.
        GradientPaint(dl, first, ImVec2(min.x, min.y), ImVec2(max.x, max.y), hue.from, hue.to);
    }

    const float hi = radius * 0.7f;
    if (max.x - min.x > hi * 2.f) {
        dl->AddLine(ImVec2(min.x + hi, min.y + 1.f), ImVec2(max.x - hi, min.y + 1.f),
                    Col::White(0.30f), 1.f);
    }

    if (!icon.Empty()) {
        const float frac = glyphFrac > 0.f ? glyphFrac : 0.46f;
        DrawIconRef(dl, icon, ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f),
                    side * (frac + lift * 0.05f), Col::White(0.98f), 1.15f);
    }
}

void IconTile(IconRef icon, Tile tone, float size, float radius) {
    if (size <= 0.f) size = Px(34.f);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    DrawIconTile(ImGui::GetWindowDrawList(), pos, pos + ImVec2(size, size), tone, icon, radius);
    ImGui::Dummy(ImVec2(size, size));
}

// The card background is drawn before its contents, but the height is known only after.
// Channel splitting doesn't nest, so the height is stored per window and used next frame.
// A new or resized card is one frame off.

// Outset for the card body scrollbar so the pill sits in the right padding. Same lane as
// panels::kCardScrollOutsetRef, copied because a widget can't include a panel header.
constexpr float kCardScrollOutsetRef = 16.f;

// Least body worth scrolling. Below this, overflowing the box beats a header, a bar and
// one row.
constexpr float kCardMinBodyRef = 64.f;

void CardBegin(const char* title, IconRef icon, Tile tone, int on, float fixedHeight,
               CardHeader header, const std::function<void()>& topSlot) {
    const Theme& t = T();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float pad = t.space.lg;

    // Keyed by position on both axes. Two columns put their first cards at the same Y, and
    // a Y-only key would make them share one stored height.
    const ImGuiID id = ImGui::GetID(static_cast<int>(
        g_cardStack.size() * 1013 + static_cast<int>(ImGui::GetCursorPosY()) * 31 +
        static_cast<int>(ImGui::GetCursorPosX()) * 7919));

    const ImVec2 origin = ImGui::GetCursorScreenPos();

    const float width = ImGui::GetContentRegionAvail().x;
    // Last frame's natural height. Paints the surface when no height was given.
    const float natural = ImGui::GetStateStorage()->GetFloat(id, 0.f);
    const float height = fixedHeight > 0.f ? fixedHeight : natural;

    // The clip decision can't use that number. The id comes from position, so a card that
    // moves a pixel reads zero, stops clipping, shifts the layout back and flip-flops. The
    // pinning caller caches by grid slot, which doesn't move. See CardPinHint.
    const bool hinted = g_pinHintSet;
    const float wanted = (hinted && g_pinHintHeight > 0.f) ? g_pinHintHeight : natural;
    const float absorb = hinted ? g_pinHintAbsorb : 0.f;
    const bool doubleBarred = hinted && g_pinHintDoubleBarred && fixedHeight > 0.f;
    // Consumed by the outermost card of the cell, so a nested one cannot take
    // the enclosing card's hint for its own.
    g_pinHintSet = false;

    g_cardStack.push_back(CardFrame{origin, id, fixedHeight > 0.f, false, 0.f, 0.f, 0.f, 0.f,
                                    wanted, absorb, 0.f, 0.f, 0.f});
    g_cardStack.back().width = width;
    g_cardStack.back().forcedHandover = doubleBarred;
    g_cardStack.back().pinned = fixedHeight > 0.f ? fixedHeight : 0.f;

    if (height > 0.f) {
        const ImVec2 max(origin.x + width, origin.y + height);
        // No drop shadow at rest. A shadow on every card turns a page into floating boxes.
        GlassRect(dl, origin, max, t.radius.lg);
    }

    // Placed directly rather than with Dummies, which would each add ItemSpacing.
    float bodyTop = origin.y + pad;
    if (title) {
        // Strip the "##id" suffix before measuring, or the visible name truncates early.
        // Translated here too, since the band is sized around what it draws. The id above
        // came from the raw string.
        const std::string visible = TrLabel(title);

        const bool centred = header == CardHeader::Centred;
        const float titleSize = t.type.cardTitle;
        const float tile = Px(32.f);
        const float rowH = std::max(centred ? Px(20.f) : tile, titleSize * 1.5f);
        const float headH = rowH + t.space.md * 2.f;
        const float bottom = origin.y + headH;
        g_cardStack.back().headerH = headH;

        // Wash first so the title paints over it.
        GradientRect(dl, origin, ImVec2(origin.x + width, bottom), Col::White(0.045f),
                     Col::White(0.f), t.radius.lg, ImDrawFlags_RoundCornersTop);
        dl->AddRectFilled(ImVec2(origin.x, bottom), ImVec2(origin.x + width, bottom + 1.f),
                          t.color.strokeSoft);

        const float cy = origin.y + headH * 0.5f;

        if (centred) {
            // A plain glyph, not a tile, so the card reads as a panel rather than a section.
            const float glyph = icon.Empty() ? 0.f : Px(18.f);
            const float gapX = icon.Empty() ? 0.f : t.space.sm;
            DisplayFace face;
            const float room = width - pad * 2.f - glyph - gapX;
            const float textW = std::min(MeasureText(titleSize, visible.c_str()).x, room);

            float x = origin.x + (width - glyph - gapX - textW) * 0.5f;
            if (!icon.Empty()) {
                DrawIconRef(dl, icon, ImVec2(x + glyph * 0.5f, cy), glyph,
                            Col::Mix(t.color.inkMute, t.color.ink, 0.55f), 1.1f);
                x += glyph + gapX;
            }
            DrawStringClipped(dl, titleSize,
                              ImVec2(x, TextTopForCentre(titleSize, cy, TextWeight::Semibold)),
                              t.color.ink, visible.c_str(), room, TextWeight::Semibold);
            g_cardStack.back().titleRight = x + textW;
        } else {
            float x = origin.x + pad;

            if (!icon.Empty()) {
                const ImVec2 tileMin(x, cy - tile * 0.5f);
                const ImVec2 tileMax(x + tile, cy + tile * 0.5f);
                DrawIconTile(dl, tileMin, tileMax, tone, icon, Px(10.f));
                // Kept for CardAbout, which can run late in the body after the band is drawn.
                g_cardStack.back().tileMin = tileMin;
                g_cardStack.back().tileMax = tileMax;
                x += tile + t.space.md;
            }

            const float room = origin.x + width - pad - x;
            float used = 0.f;
            {
                DisplayFace face;
                // Centring reads the loaded face's own metrics, so it stays inside the face scope.
                used = DrawStringClipped(
                    dl, titleSize, ImVec2(x, TextTopForCentre(titleSize, cy, TextWeight::Semibold)),
                    t.color.ink, visible.c_str(), room, TextWeight::Semibold);
            }

            float titleRight = x + used;
            if (on > 0) {
                // The chip shares the title's midline.
                titleRight += t.space.sm + DrawOnChip(dl, x + used + t.space.sm, cy, on);
            }
            g_cardStack.back().titleRight = titleRight;
        }

        bodyTop = bottom + 1.f + pad;
    }

    ImGui::SetCursorScreenPos(ImVec2(origin.x, bodyTop));
    ImGui::Indent(pad);

    // Clamp the right edge too. Indent only moves the cursor, so full-width children would
    // run to the card's outer edge.
    PushColumnWidth(std::max(width - pad * 2.f, Px(40.f)));

    // Before the body child opens. A control put in the band from inside the child is outside
    // its scissor, and one at the child's top scrolls away. A slot that doesn't fit the band
    // falls back into the body and is measured as chrome.
    if (topSlot) topSlot();

    // A pinned card that doesn't fit scrolls its body instead of pushing the page down. Decided
    // from last frame's natural height, and never for an unpinned card, which would feed back.
    // A list inside can give rows back (CardFilled), so the test uses the height after all of
    // that. Past the list's floor it hands its content to the card. See BrowserListHeight.
    CardFrame& frame = g_cardStack.back();
    // How far the contents overrun the box once everything inside has given height back.
    const float over = fixedHeight > 0.f ? wanted - absorb - fixedHeight : 0.f;

    // Sticky. Clipped and unclipped layouts can differ by a wrapped line (~20px), and a pin
    // inside that band would flip every frame. A card clips past its pad and unclips only
    // once it is Px(24) back inside its box.
    const bool wasClipped = hinted && g_pinHintWasClipped;

    // Without a release, a card that overran for a moment (a progress line) stays clipped
    // once it settles a hair under zero. A real shrink drops a lot of height and a wobble
    // doesn't, so the card lets go once wanted falls Px(24) under its clipped peak and it fits.
    const float clipPeak = hinted ? g_pinHintClipPeak : 0.f;
    const bool shrankOut =
        wasClipped && clipPeak > 0.f && wanted < clipPeak - Px(24.f) && over <= pad;
    const bool clip =
        fixedHeight > 0.f && !shrankOut && (wasClipped ? over > -Px(24.f) : over > pad);
    if (clip) g_cardClipPeak = std::max(g_cardClipPeak, std::max(clipPeak, wanted));

    // A few pixels over spends the bottom pad instead of adding a scrollbar. Trimming hides
    // nothing. Occupancy is the same either way (CardEnd), so this can't feed the clip test.
    if (!clip && over > 1.f) {
        frame.trim = std::min(over, pad);
    } else if (clip) {
        frame.chromeH = ImGui::GetCursorScreenPos().y - origin.y;
        frame.spacing = ImGui::GetStyle().ItemSpacing.y;

        // Two ItemSpacings come off the body. A clipped card ends with two (EndChild's ItemSize
        // and the closing pad), so it would occupy 8px more than it paints and measure
        // differently clipped and unclipped, which flips it. The raw sum in CardEnd has them too.
        const float bodyH = fixedHeight - frame.chromeH - pad - frame.spacing * 2.f;
        if (bodyH >= Px(kCardMinBodyRef)) {
            frame.scrolling = true;
            ImGui::BeginChild(SubId(id, 7), ImVec2(-1.f, bodyH), ImGuiChildFlags_None,
                              ImGuiWindowFlags_NoScrollbar);
            // Any bar drawn between here and this card's own belongs to something inside it.
            // See CardPinHint.
            g_barDrawnInBody = false;
        }
    }
}

namespace {

// The trailing gap the last item in frame claimed and didn't paint, or 0 if anything
// followed it. Matched on screen position, so a record from inside the card's scroll region
// can't pass for the card's last item.
float TrailingSurplus(const CardFrame& frame) {
    if (frame.trailGap <= 0.f) return 0.f;
    return std::fabs(ImGui::GetCursorScreenPos().y - frame.trailY) < 0.5f ? frame.trailGap : 0.f;
}

// The mark on the header tile that says the card has a description, and the
// description itself on hover. See CardAbout for why it is painted from here.
void PaintCardAbout(const CardFrame& frame) {
    const Theme& t = T();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // The whole left of the band is the hover target, since that's the title. It stops at
    // titleRight so it never overlaps a header action's tooltip.
    const ImVec2 hmin = frame.origin;
    const ImVec2 hmax(std::max(frame.titleRight, frame.tileMax.x),
                      frame.origin.y + frame.headerH);

    // Never while dragging. A slider at the top of a body puts the pointer over the band above.
    const bool over = !ImGui::IsAnyItemActive() &&
                      ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
                      ImGui::IsMouseHoveringRect(hmin, hmax);

    // An info glyph on a disc of the card's ground at the tile's corner, so it reads as sitting
    // on the tile and not as part of the icon. It takes no layout.
    const float r = Px(7.f);
    const ImVec2 c(frame.tileMax.x - Px(2.f), frame.tileMax.y - Px(2.f));
    dl->AddCircleFilled(c, r, Col::Mix(t.color.surface, t.color.veil, 0.35f));
    dl->AddCircle(c, r, over ? t.color.stroke : t.color.strokeSoft, 0, 1.f);
    DrawIconRef(dl, icons::Info, c, Px(9.f), over ? t.color.ink : t.color.inkMute, 1.3f);

    // Wider than default because these are paragraphs. See Tooltip.
    if (over) Tooltip(frame.about.c_str(), Px(320.f));
}

}  // namespace

void CardEnd() {
    if (g_cardStack.empty()) return;

    // Moved, not copied. The frame holds a string and this runs for every card every frame.
    const CardFrame frame = std::move(g_cardStack.back());
    g_cardStack.pop_back();

    const float pad = T().space.lg;

    // A scrolling card measures its body from inside the clip, using CursorMaxPos, the extent
    // ImGui sizes the scroll from. A body scrolled fully off the page skips its items and
    // measures zero. Believing that would unclip it and flicker, so the old number is kept,
    // the same as ImGui does for ContentSize.
    bool bodyMeasured = true;
    float bodyWanted = 0.f;
    if (frame.scrolling) {
        ImGuiWindow* body = ImGui::GetCurrentWindow();
        bodyMeasured = !body->SkipItems;
        // Drop the last row's trailing gap from the scroll extent and bodyWanted, or the bar
        // scrolls onto nothing. One ItemSpacing less than the cursor rewind, since CursorMaxPos
        // already sits a spacing short of the cursor. See NoteTrailingGap.
        const float surplus =
            std::max(TrailingSurplus(frame) - ImGui::GetStyle().ItemSpacing.y, 0.f);
        if (surplus > 0.f) body->DC.CursorMaxPos.y -= surplus;
        bodyWanted = body->DC.CursorMaxPos.y - body->DC.CursorStartPos.y;
        // Read before this card draws its own bar. Live only, since latching last frame's
        // answer would let one stray bar stick for the session.
        const bool innerBar = g_barDrawnInBody;
        ScrollFade();
        // Drawn last, over the body, and outset into the right padding like lists in cards.
        OverlayScrollbar(Px(kCardScrollOutsetRef));
        if (innerBar) {
            g_cardDidDoubleBar = true;
            // Logged once a second. This should be impossible and the guards span three files,
            // so the log names the card and the numbers.
            static double lastSaid = -10.0;
            const double now = ImGui::GetTime();
            if (now - lastSaid > 1.0) {
                lastSaid = now;
                Log::Warn(Cat::Ui,
                          "card has two scrollbars: box={:.0f} chrome={:.0f} bodyWanted={:.0f} "
                          "natural={:.0f} absorb={:.0f} y={:.0f}",
                          body->Size.y, frame.chromeH, bodyWanted, frame.wanted,
                          frame.wantedAbsorb, frame.origin.y);
            }
        }
        ImGui::EndChild();

        // No scroll chaining. A card body that hits its end stops, and the page has to be
        // pointed at to scroll. With a wheel every notch is its own gesture, so any chaining
        // rule would jump the page on the very next notch.
    }

    PopColumnWidth();
    ImGui::Unindent(pad);

    // Painted here, not at the CardAbout call. That call may sit inside the body's scroll
    // region, whose scissor would cull a mark in the band. Before the fixed-card return so
    // pinned cards get it too.
    if (!frame.about.empty() && frame.headerH > 0.f) PaintCardAbout(frame);

    // The bottom pad is laid from the last thing drawn, not the cursor it left, since the
    // card pads against content (NoteTrailingGap). Minus trim, so a trimmed card occupies
    // exactly its pin.
    const float surplus = frame.scrolling ? 0.f : TrailingSurplus(frame);
    const ImVec2 padTop(ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y - surplus);
    if (surplus > 0.f) ImGui::SetCursorScreenPos(padTop);
    ImGui::Dummy(ImVec2(0.f, std::max(0.f, pad - frame.trim)));

    // Pull CursorMaxPos back too. It is a max, so the rewound gap is still in it, and the
    // group rect and the page's scroll extent come from it.
    if (surplus > 0.f) {
        ImGuiWindow* w = ImGui::GetCurrentWindow();
        w->DC.CursorMaxPos.y = ImMin(w->DC.CursorMaxPos.y, ImGui::GetItemRectMax().y);
    }

    // The height the card wanted. For a clipped body that's chrome plus what the body asked
    // for, not its box. Cached for pinned cards too, since the clip decision reads it.
    // Minus what only filled the pin, so this and the grid's cache agree. Otherwise a filled
    // browser card would think it overflowed and open a second scrollbar.
    const float drawn = ImGui::GetCursorScreenPos().y - frame.origin.y;
    // What the card would take this frame if nothing clipped. Equals drawn when nothing did.
    // The two spacings are the ones the body gave back in CardBegin. Unclipped heights carry
    // both and CursorMaxPos carries neither, and both sides of the clip test must count the
    // same pixels or the card flips. Plus trim, for the same reason.
    const float raw = frame.scrolling
                          ? frame.chromeH + bodyWanted + pad + frame.spacing * 2.f
                          : drawn + frame.trim;
    const float natural = !bodyMeasured ? frame.wanted : raw - frame.filled;
    ImGui::GetStateStorage()->SetFloat(frame.id, std::max(0.f, natural));

    // A notice that ends its card takes the leftover room and centres in it, so notices in
    // side by side cards line up. Not when something follows it, or that would be pushed to
    // the bottom. The notice can't know what follows, so it draws at last frame's size and is
    // corrected here. The stretch goes through CardFilled, so natural excludes it and this
    // settles on the second frame. Unmeasured frames are skipped, like the height.
    if (frame.noticeKey != 0 && bodyMeasured) {
        // Not frame.fixed. An unpinned card has no leftover room, and asking for some runs away.
        const float slack = frame.pinned > 0.f ? frame.pinned - natural : 0.f;
        // Half a pixel, since both sides are the same cursor read when this holds. A notice in a
        // clipped body never matches, and such a card has no slack anyway.
        const bool endsCard = !frame.scrolling && std::fabs(frame.noticeY - padTop.y) < 0.5f;
        ImGui::GetStateStorage()->SetFloat(
            frame.noticeKey, endsCard ? std::max(0.f, frame.noticeExtra + slack) : 0.f);
    }

    // Preserved like the height. A skipped body never ran the list that reports this, and a
    // 0 would clip the card, then unclip it once it is back on screen.
    g_cardAbsorb += bodyMeasured ? frame.absorb : frame.wantedAbsorb;

    // Whether this card clipped. The caller lends it back through CardPinHint for the sticky
    // half of the clip decision.
    if (frame.scrolling) g_cardDidClip = true;

    if (frame.fixed) {
        // Published for whoever chose the pin, summed because a cell can hold several cards.
        // Stretch is signed. A list that gave rows up took less height, and clamping at zero
        // would cache the shrunk size so the list never grows back.
        // The grid checks (group rect) - stretch + overflow == natural. Its group rect ends
        // before the trailing ItemSpacing and drawn is the cursor after it, so overflow uses
        // drawn minus spacing. Otherwise a culled card loses a spacing every frame. The added
        // filled stops natural carrying the stretch twice.
        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        g_cardOverflow += std::max(0.f, natural - (drawn - spacing) + frame.filled);
        g_cardStretch += frame.filled;
        return;
    }

    ImGui::Dummy(ImVec2(0.f, T().space.lg));
}

float CardGap() { return T().space.lg; }

float CardPad() { return T().space.lg; }

bool CardAbout(const char* text) {
    // Nothing to place and nothing to fall back to, so report it as taken.
    if (!text || !*text) return true;

    // Translated here, not at the tooltip. A second CardAbout appends, and the joined text
    // isn't a catalog key.
    text = Tr(text);

    if (!g_cardStack.empty()) {
        CardFrame& frame = g_cardStack.back();
        // The mark needs a tile to sit on. Without one the paragraph stays in the body.
        if (frame.headerH > 0.f && frame.tileMax.x > frame.tileMin.x) {
            if (!frame.about.empty()) frame.about += "\n\n";
            frame.about += text;
            return true;
        }
    }

    MutedWrapped(text);
    return false;
}

bool CardHeaderBegin(float width) {
    if (g_cardStack.empty() || width <= 0.f) return false;
    CardFrame& frame = g_cardStack.back();
    if (frame.headerH <= 0.f) return false;

    // Not once the body clips. The band is outside the body child's scissor, so a control
    // there is culled and never drawn or clickable. False sends the caller to its fallback.
    if (frame.scrolling) return false;

    const float pad = T().space.lg;
    // Never overlap the title. Tested against where the title really ended, not the card's
    // outer edge. A header too narrow for the slot sends the caller to its body fallback.
    const float left = frame.origin.x + frame.width - pad - frame.headerUsed - width;
    if (left < frame.origin.x + pad) return false;
    if (frame.titleRight > 0.f && left < frame.titleRight + T().space.md) return false;

    // Claimed only once it fits, so a refused slot leaves the band as it was.
    frame.headerUsed += width + T().space.sm;
    frame.headerReturn = ImGui::GetCursorPos();

    const float rowH = ControlHeight();
    ImGui::SetCursorScreenPos(ImVec2(left, frame.origin.y + (frame.headerH - rowH) * 0.5f));
    // The column pin stops full-width controls at the slot's edge. See PushColumnWidth.
    PushColumnWidth(width);
    return true;
}

void CardHeaderEnd() {
    PopColumnWidth();
    if (g_cardStack.empty()) return;
    // Restored, not advanced. CardBegin already laid out the band, so nothing in it takes layout.
    ImGui::SetCursorPos(g_cardStack.back().headerReturn);
}

bool CardAction(const char* label, IconRef icon, bool blocked, const char* tooltip,
                ButtonStyle style) {
    const float width = ButtonWidth(label, style, !icon.Empty());
    const bool inHeader = CardHeaderBegin(width);

    const int first = DimBegin();
    const bool hit = Button(label, style, ImVec2(inHeader ? width : -1.f, 0.f), icon);
    if (blocked) DimEnd(first, 0.45f);
    if (tooltip && ImGui::IsItemHovered()) Tooltip(tooltip);

    if (inHeader) CardHeaderEnd();
    else Spacer(T().space.xs);
    return hit;
}

int CardActions(const CardActionDef* actions, int count) {
    if (!actions || count <= 0) return -1;
    if (count == 1 && !actions[0].compact)
        return CardAction(actions[0].label, actions[0].icon, actions[0].blocked,
                          actions[0].tooltip, actions[0].style)
                   ? 0
                   : -1;

    const float gap = T().space.xs;
    const float square = ControlHeight();

    // Measured first. The band takes one slot and the group has to fit in it whole.
    const auto bandWidth = [square](const CardActionDef& a, bool squares) {
        return (a.compact || squares) ? square : ButtonWidth(a.label, a.style, !a.icon.Empty());
    };

    const auto groupWidth = [&](bool squares) {
        float total = gap * static_cast<float>(count - 1);
        for (int i = 0; i < count; ++i) total += bandWidth(actions[i], squares);
        return total;
    };

    // Labelled in the band, then squares in the band, then labelled in the body. Squares cost
    // a hover to read the verb. Dropping to the body costs list rows. The compact tooltip
    // carries the label.
    bool squares = false;
    for (int i = 0; i < count; ++i) squares = squares || actions[i].compact;
    bool inHeader = CardHeaderBegin(groupWidth(squares));
    if (!inHeader && !squares) {
        squares = true;
        inHeader = CardHeaderBegin(groupWidth(squares));
        if (!inHeader) squares = false;
    }

    int hit = -1;
    for (int i = 0; i < count; ++i) {
        const CardActionDef& a = actions[i];
        if (inHeader && i > 0) ImGui::SameLine(0.f, gap);

        bool pressed = false;
        if (inHeader && (a.compact || squares)) {
            // A square of ControlHeight fills the band and sits on the title's midline.
            // IconButton's tooltip is the label, so no second one. Danger keeps its colour,
            // since the glyph is all that's left to say it.
            const int first = DimBegin();
            pressed = IconButton(a.label, a.icon, a.tooltip, square,
                                 a.style == ButtonStyle::Danger ? T().color.danger : 0);
            if (a.blocked) DimEnd(first, 0.45f);
        } else {
            // Measured widths in the band so the group ends flush with the padding. Full width
            // in the body like every other body button.
            const float w = inHeader ? bandWidth(a, squares) : -1.f;
            const int first = DimBegin();
            pressed = Button(a.label, a.style, ImVec2(w, 0.f), a.icon);
            if (a.blocked) DimEnd(first, 0.45f);
            if (a.tooltip && ImGui::IsItemHovered()) Tooltip(a.tooltip);
        }

        if (pressed) hit = i;
        if (!inHeader) Spacer(T().space.xs);
    }

    if (inHeader) CardHeaderEnd();
    return hit;
}

bool CardPicker(const char* label, int* value, const std::vector<std::string>& names,
                const char* tooltip, float width) {
    if (names.empty()) return false;

    // Same width as a settings row field, so band and body pickers match.
    const float w = width > 0.f ? width : Px(180.f);
    if (!CardHeaderBegin(w)) return Dropdown(label, value, names);

    // The band centres on a full ControlHeight and a field is a bit shorter. Half the
    // difference fixes it.
    const float slack = (ControlHeight() - ControlHeight() * 0.92f) * 0.5f;
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + slack);

    // Hidden label. The visible name goes in the tooltip.
    char id[64];
    std::snprintf(id, sizeof(id), "##%s", label);
    const bool changed = DropdownField(id, value, names, w, tooltip ? tooltip : label);

    CardHeaderEnd();
    return changed;
}

bool CardToggle(const char* label, bool* value, const char* description) {
    if (!value) return false;
    const Theme& t = T();

    // ListRowSwitch proportions, not the settings row's 46x26. A full-size track beside a
    // title reads as a second control.
    const float trackH = std::max(Px(13.f), ControlHeight() * 0.52f);
    const float trackW = trackH * (46.f / 26.f);

    const std::string visible = TrLabel(label);
    const ImVec2 labelSize = MeasureText(t.type.small, visible.c_str(), nullptr, TextWeight::Medium);
    const float gap = t.space.sm;

    // Same ladder as CardActions. Labelled in the band, then the bare switch with its name as
    // the tooltip, then the body.
    bool labelled = true;
    if (!CardHeaderBegin(labelSize.x + gap + trackW)) {
        labelled = false;
        // The body form is the ordinary settings row. Not a button, since a verb that stays
        // pressed is what this widget avoids.
        if (!CardHeaderBegin(trackW)) return Toggle(label, value, description);
    }

    const float w = labelled ? labelSize.x + gap + trackW : trackW;
    const float rowH = ControlHeight();
    const ImVec2 origin = ImGui::GetCursorScreenPos();

    // One hit box over the label and track. A 24x13 pill alone is too easy to miss.
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(w, rowH));
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiID id = ImGui::GetItemID();
    if (pressed) *value = !*value;

    // SnapFirst, as in Toggle. A header slot re-submitted after a scroll or tab change isn't
    // a state change.
    const float raw = Anim::ToSnapFirst(SubId(id, 0), *value ? 1.f : 0.f, t.motion.base);
    const float on = Ease::OutCubic(raw);
    const float slide = std::clamp(Ease::OutBack(raw, 1.10f), -0.15f, 1.15f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 tp(origin.x + w - trackW, origin.y + (rowH - trackH) * 0.5f);

    // TextTopForCentre centres the label on its ink. The em box arithmetic rides high beside
    // the switch.
    if (labelled)
        DrawStringClipped(dl, t.type.small,
                          ImVec2(origin.x, TextTopForCentre(t.type.small, tp.y + trackH * 0.5f,
                                                            TextWeight::Medium)),
                          Col::Mix(t.color.inkMute, t.color.ink,
                                   std::max({on, hovered ? 1.f : 0.f, 0.55f})),
                          visible.c_str(), labelSize.x, TextWeight::Medium);

    DrawSwitch(dl, tp, tp + ImVec2(trackW, trackH), on, slide);

    // Hover rings the track only, like ListRowSwitch. A box around the whole slot reads as a
    // second widget.
    if (hovered) {
        dl->AddRect(tp, tp + ImVec2(trackW, trackH), Col::Alpha(t.color.accent, 0.55f),
                    trackH * 0.5f, 0, 1.f);
        Tooltip(description && *description ? description : visible.c_str());
    }

    CardHeaderEnd();
    return pressed;
}

void CardMeasureReset() {
    g_cardOverflow = 0.f;
    g_cardStretch = 0.f;
    g_cardAbsorb = 0.f;
    g_cardDidClip = false;
    g_cardDidDoubleBar = false;
    g_cardClipPeak = 0.f;
}

bool CardDidClip() { return g_cardDidClip; }

bool CardDidDoubleBar() { return g_cardDidDoubleBar; }

float CardClipPeak() { return g_cardClipPeak; }

float CardOverflow() { return g_cardOverflow; }

float CardStretch() { return g_cardStretch; }

float CardAbsorb() { return g_cardAbsorb; }

void CardPinHint(float naturalHeight, float absorb, bool wasClipped, bool doubleBarred,
                 float clipPeak) {
    g_pinHintHeight = naturalHeight;
    g_pinHintAbsorb = absorb;
    g_pinHintWasClipped = wasClipped;
    g_pinHintDoubleBarred = doubleBarred;
    g_pinHintClipPeak = clipPeak;
    g_pinHintSet = true;
}

void CardFilled(float extra, float absorb) {
    if (g_cardStack.empty()) return;
    g_cardStack.back().filled += extra;
    g_cardStack.back().absorb += std::max(0.f, absorb);
}

float CardNoticeHeight(float base) {
    if (g_cardStack.empty()) return base;
    CardFrame& frame = g_cardStack.back();

    // Keyed by card and notice count, so a card with two notices keeps two figures. An
    // ordinal can't be knocked off its key by layout shifts.
    frame.noticeKey = SubId(frame.id, 40 + frame.noticeSeq);
    return base + std::max(0.f, ImGui::GetStateStorage()->GetFloat(frame.noticeKey, 0.f));
}

void NoteNoticeDrawn(float used, float base) {
    if (g_cardStack.empty()) return;
    CardFrame& frame = g_cardStack.back();

    // Only the last notice keeps its stretch, so the one before is cleared here. CardEnd
    // only looks at one key.
    if (frame.noticeSeq > 0)
        ImGui::GetStateStorage()->SetFloat(SubId(frame.id, 40 + frame.noticeSeq - 1), 0.f);

    ++frame.noticeSeq;
    frame.noticeExtra = std::max(0.f, used - base);
    frame.noticeY = ImGui::GetCursorScreenPos().y;
}

bool CardIsScrolling() {
    if (g_cardStack.empty()) return false;
    const CardFrame& frame = g_cardStack.back();
    return frame.scrolling || frame.forcedHandover;
}

void NoteTrailingGap(float gap) {
    if (g_cardStack.empty() || gap <= 0.f) return;
    // Last writer wins. Only the record whose cursor is still the card's cursor at CardEnd
    // counts, and sub-items like a slider grab don't move the cursor.
    CardFrame& frame = g_cardStack.back();
    frame.trailGap = gap;
    frame.trailY = ImGui::GetCursorScreenPos().y;
}

// Disclosure. Same measure and remember shape as the card. The block is a child window
// clipped to measured * eased(open), since layout, hit tests and ids follow the window.

// A key the layout can't move. A clipping card moves its body into a scroll child, and
// window storage doesn't follow. Keyed per window, a block would come up shut in the new
// window and flip the card every frame.
ImGuiID StableId(std::string_view s) { return ImHashStr(s.data(), s.size(), 0); }

namespace {

// One entry per block, never shrinking. It has to outlive the window the block was drawn in.
ImGuiStorage& StableStore() {
    static ImGuiStorage s;
    return s;
}

struct DisclosureFrame {
    ImGuiID cache;
    int firstVertex;
    float openT;
};

std::vector<DisclosureFrame> g_disclosureStack;

}  // namespace

bool DisclosureBegin(const char* id, bool open, ImGuiID stableKey) {
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return false;

    // The child id still comes from the parent, since BeginChild scopes it there. Everything
    // that sets the height uses stableKey. See StableId.
    const ImGuiID gid = w->GetID(id);
    const ImGuiID cache = SubId(stableKey, 1);

    // The height survives the block being shut or re-parented, so a page opened with the
    // block open draws it at full height on the first frame.
    const float measured = StableStore().GetFloat(cache, 0.f);

    // One device pixel, not Px(1). BeginChild truncates the size and reads zero as fit to
    // content. Px(1) is 0.8 at the minimum scale and would truncate to zero.
    constexpr float kFloorPx = 1.f;
    const float full = std::max(measured, kFloorPx);

    // Duration comes from distance, so no frame is a still frame. The quintic's first step
    // covers 10*(dt/D)^3 of the block, and one pixel gives D = dt * cbrt(10 * height).
    // kStepPx is margin for the later steps. Swept at 30 to 144Hz, stalls stop at 1.2.
    // dt is a 60Hz reference so the length is the same on every machine. motion.expand caps
    // big blocks and the floor catches tiny ones.
    constexpr float kRefFrame = 1.f / 60.f;
    constexpr float kStepPx = 1.25f;
    const float seconds = std::clamp(kRefFrame * std::cbrt(10.f * full / kStepPx),
                                     t.motion.expand * 0.35f, t.motion.expand);

    // A linear ramp shaped by a quintic (Anim::Ramp, not Anim::To). Keyed off the stable id
    // so a block changing windows doesn't restart its caret.
    const float openT = Ease::Smoother(Anim::Ramp(stableKey, open ? 1.f : 0.f, seconds));

    // Shut. A ramp reaches exactly 0. Nothing was begun, so the caller must not end it.
    if (openT <= 0.f) return false;

    // Mapped onto [1px, full], not scaled then clamped. A clamp plateaus at the floor and
    // freezes the last frame of a collapse. A block never opened measures at the 1px sliver,
    // so there's no pop.
    const float h = kFloorPx + (full - kFloorPx) * openT;

    // Pinned to the top. The content is taller than the child during the animation, and ImGui
    // would scroll it to keep an active item visible.
    ImGui::SetNextWindowScroll(ImVec2(0.f, 0.f));
    ImGui::BeginChild(gid, ImVec2(ImGui::GetContentRegionAvail().x, h), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    g_disclosureStack.push_back(
        DisclosureFrame{cache, ImGui::GetWindowDrawList()->VtxBuffer.Size, openT});
    return true;
}

void DisclosureEnd() {
    if (g_disclosureStack.empty()) return;
    const DisclosureFrame f = g_disclosureStack.back();
    g_disclosureStack.pop_back();

    // ImGui's content size, without the trailing spacing, so the block ends flush with its
    // last row. A child scrolled out of view skips its items and measures zero. Storing that
    // would shut the block, pull it back into view and oscillate, so unmeasured frames keep
    // the old height. DisclosureBegin's SkipItems check sees the parent, not this child.
    const ImGuiWindow* c = ImGui::GetCurrentWindow();
    const bool bodyMeasured = !c->SkipItems;
    const float content = c->DC.CursorMaxPos.y - c->DC.CursorStartPos.y;

    // Fades with the reveal, so the block arrives instead of sliding out from a shutter. Uses
    // the child's own list, so it runs before EndChild.
    if (f.openT < 0.999f) DimEnd(f.firstVertex, f.openT);

    // Zero ItemSpacing across EndChild, or a fixed 4px follows the block and vanishes in one
    // step when it stops being submitted. Set directly, not pushed, since the child's End()
    // asserts the style stack size. Restored on the next line.
    ImGuiStyle& style = ImGui::GetStyle();
    const float spacingY = style.ItemSpacing.y;
    style.ItemSpacing.y = 0.f;
    ImGui::EndChild();
    style.ItemSpacing.y = spacingY;

    // Add one ItemSpacing to the measurement. A settings row gets its spacing back between
    // rows but not after the last row in a child, so the open block would crowd the next
    // row. In the measurement so it animates with everything else.
    const float measured = content + spacingY;

    // Re-noted at the block's real bottom. The last row inside noted its gap against a cursor
    // spacingY higher, so a card ending on a block would keep 12px of nothing under it.
    // See NoteTrailingGap.
    NoteTrailingGap(SettingRowGap());

    if (bodyMeasured) StableStore().SetFloat(f.cache, measured);
}

void SectionHeading(IconRef icon, const char* title, const char* description, int count,
                    Tile tone) {
    title = Tr(title);
    description = description ? Tr(description) : nullptr;

    const Theme& t = T();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float avail = ImGui::GetContentRegionAvail().x;

    // A 34px tile, then the title over a smaller description. The title uses body size,
    // smaller than a card title, so a page of sections doesn't read as equally loud headings.
    const float tile = Px(34.f);
    const float titleH = t.type.body * 1.3f;
    const float descH = description ? t.type.small * 1.45f : 0.f;
    const float rowH = std::max(tile, titleH + descH);

    float x = pos.x;
    if (!icon.Empty()) {
        DrawIconTile(dl, ImVec2(x, pos.y + (rowH - tile) * 0.5f),
                     ImVec2(x + tile, pos.y + (rowH + tile) * 0.5f), tone, icon, Px(11.f));
        x += tile + t.space.md;
    }

    const float textTop = pos.y + (rowH - titleH - descH) * 0.5f;
    const float room = pos.x + avail - x;
    float used = 0.f;
    {
        DisplayFace face;
        used = DrawStringClipped(dl, t.type.body, ImVec2(x, textTop), t.color.ink, title, room,
                                 TextWeight::Semibold);
    }

    if (count >= 0) {
        // Half a body height down from textTop. Half of titleH would include line padding.
        DrawCountChip(dl, x + used + t.space.sm, textTop + t.type.body * 0.5f, Tone(tone), count);
    }

    if (description) {
        DrawStringClipped(dl, t.type.small, ImVec2(x, textTop + titleH - Px(1.f)),
                          t.color.inkFaint, description, room);
    }

    ImGui::Dummy(ImVec2(avail, rowH + Px(14.f)));
}

namespace {

// Tab label width, always measured at SemiBold. The active tab is bold, and measuring at
// the drawn weight would make the strip's width change with the selection. The label is
// already cut and translated. See TabLabels.
float TabLabelWidth(float size, const char* visible) {
    return MeasureText(size, visible, nullptr, TextWeight::Semibold).x;
}

// Each tab's drawn label, suffix off and translated. TabStripWidth and the strip both use
// this, so the reserved width matches the laid out one.
std::vector<std::string> TabLabels(const char* const* names, int count) {
    std::vector<std::string> out;
    if (count <= 0 || !names) return out;
    out.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) out.push_back(TrLabel(names[i]));
    return out;
}

// Per-tab side padding for the room there is. The strip gives up padding before any text.
float TabPadding(const Theme& t, float textTotal, int count, float avail) {
    const float natural = t.space.lg;
    if (avail <= 0.f || count <= 0) return natural;
    const float room = (avail - textTotal) / (2.f * static_cast<float>(count));
    return std::clamp(room, t.space.xs, natural);
}

// Most tabs a strip shows at once. Past this it scrolls like the rail, since an ellipsised
// tab name can't be read when choosing by name.
constexpr int kTabMaxVisible = 6;

// How far a tab may hang out of the viewport before it is gone, as a fraction of its own
// width. Same 0.55 as the rail, so no fully visible tab is dimmed.
constexpr float kTabFadeSpan = 0.55f;

// The viewport cap is the widest run of kTabMaxVisible consecutive tabs. Tabs differ in
// width, so capping on the first six would show five and a bit once scrolled.
float TabViewportCap(const std::vector<float>& widths) {
    const int n = static_cast<int>(widths.size());
    float best = 0.f, run = 0.f;
    for (int i = 0; i < n; ++i) {
        run += widths[static_cast<size_t>(i)];
        if (i >= kTabMaxVisible) run -= widths[static_cast<size_t>(i - kTabMaxVisible)];
        if (i >= kTabMaxVisible - 1 || i == n - 1) best = std::max(best, run);
    }
    return best;
}

// Chevron band at one end of a scrolling strip or rail. Drawn only when there is travel
// that way. Takes the animated presence so it fades as travel runs out. lean is the hover
// nudge direction in pixels.
bool EdgeBand(ImGuiID id, ImRect bb, Icon icon, ImVec2 lean, float presence) {
    const Theme& t = T();
    if (presence <= 0.01f) return false;

    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImDrawList* dl = w->DrawList;

    bool hovered = false, held = false;
    ImGui::ItemAdd(bb, id);
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);

    const float hoverT = Ease::OutCubic(Anim::To(SubId(id, 1), hovered ? 1.f : 0.f, t.motion.fast));

    // Same ink ladder as the entries. The chevron is never brighter than what it points at.
    const ImU32 idle = Col::Mix(t.color.inkFaint, t.color.veil, 0.20f);
    const ImU32 lit = Col::Mix(t.color.inkMute, t.color.ink, 0.28f);
    const ImU32 col = Col::Alpha(Col::Mix(idle, lit, hoverT), presence);

    // Nudged a pixel toward the list on hover. The band is too small for a wash or a stroke.
    const ImVec2 c(bb.GetCenter().x + lean.x * hoverT * Px(1.f),
                   bb.GetCenter().y + lean.y * hoverT * Px(1.f));
    DrawIconCentred(dl, icon, c, Px(12.f), col, 1.2f);

    return pressed;
}

}  // namespace

float TabStripWidth(const char* const* names, int count) {
    const Theme& t = T();
    if (count <= 0 || !names) return 0.f;
    const std::vector<std::string> labels = TabLabels(names, count);
    std::vector<float> widths;
    widths.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i)
        widths.push_back(TabLabelWidth(t.type.body, labels[static_cast<size_t>(i)].c_str()) +
                         t.space.lg * 2.f);

    // Past the cap this is the scrolling width, the visible run plus two chevron bands. Pages
    // split their header row on this, so asking for too much starves the half beside it.
    const float cap = TabViewportCap(widths);
    return count > kTabMaxVisible ? cap + T().space.lg * 2.f : cap;
}

bool TabStrip(const char* id, int* active, const char* const* names, int count,
              const char* const* tips) {
    const Theme& t = T();
    if (count <= 0) return false;

    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return false;

    const ImGuiID base = w->GetID(id);
    const float height = t.type.body + t.space.md * 2.f;
    const float avail = ImGui::GetContentRegionAvail().x;

    // The strip always fits its column. Padding goes first, then it scrolls rather than
    // squeezing, since ellipsised tab names can't be chosen by name. The id came from id
    // above, so label text can't move it.
    const std::vector<std::string> labels = TabLabels(names, count);

    std::vector<float> text(static_cast<size_t>(count));
    float textTotal = 0.f;
    for (int i = 0; i < count; ++i) {
        text[static_cast<size_t>(i)] = TabLabelWidth(t.type.body, labels[static_cast<size_t>(i)].c_str());
        textTotal += text[static_cast<size_t>(i)];
    }

    // Past the cap the padding stays natural. Squeezing it would only cramp the visible tabs.
    const bool capped = count > kTabMaxVisible;
    const float pad = capped ? t.space.lg : TabPadding(t, textTotal, count, avail);

    std::vector<float> widths(static_cast<size_t>(count));
    float total = 0.f;
    for (int i = 0; i < count; ++i) {
        widths[static_cast<size_t>(i)] = text[static_cast<size_t>(i)] + pad * 2.f;
        total += widths[static_cast<size_t>(i)];
    }

    const ImVec2 origin = w->DC.CursorPos;
    ImGui::ItemSize(ImVec2(avail, height));

    ImDrawList* dl = w->DrawList;

    // When it fits, nothing below runs. It scrolls past kTabMaxVisible even if all would fit,
    // so the strip is the same at any window size and scale.
    const float edge = T().space.lg;
    const bool scrolls = capped || (total > avail + 0.5f && avail > 0.f);

    // Kept in window storage, so ImGui evicts it with the window.
    ImGuiStorage* store = ImGui::GetStateStorage();
    // Create both keys before taking either pointer. ImGuiStorage is a sorted vector, and
    // inserting the second key can move the buffer under the first pointer. Same as
    // OverlayScrollbar.
    store->GetFloatRef(SubId(base, 800), 0.f);
    store->GetIntRef(SubId(base, 801), -1);
    float* scrollTo = store->GetFloatRef(SubId(base, 800), 0.f);
    int* followed = store->GetIntRef(SubId(base, 801), -1);

    const bool stripHovered =
        ImGui::IsWindowHovered() &&
        ImGui::IsMouseHoveringRect(origin, ImVec2(origin.x + avail, origin.y + height), false);

    float viewL = origin.x;
    float viewR = origin.x + std::min(total, avail);
    float scroll = 0.f, maxScroll = 0.f;

    if (scrolls) {
        // The lane is the column minus a chevron band at each end, capped to kTabMaxVisible.
        const float laneW = std::max(avail - edge * 2.f, widths[0]);
        const float viewW = std::min(laneW, TabViewportCap(widths));
        viewL = origin.x + edge;
        viewR = viewL + viewW;
        maxScroll = std::max(total - viewW, 0.f);

        // Follow the selection on change only, or the strip can't be scrolled away from it.
        // Pages and search can set *active themselves.
        if (*followed != *active && *active >= 0 && *active < count) {
            float a = 0.f;
            for (int i = 0; i < *active; ++i) a += widths[static_cast<size_t>(i)];
            const float aW = widths[static_cast<size_t>(*active)];
            if (a < *scrollTo) {
                *scrollTo = a;
            } else if (a + aW > *scrollTo + viewW) {
                *scrollTo = a + aW - viewW;
            }
            *followed = *active;
        }

        // Either wheel axis. Most mice have no tilt wheel.
        if (stripHovered) {
            const ImGuiIO& io = ImGui::GetIO();
            const float wheel = io.MouseWheelH != 0.f ? io.MouseWheelH : io.MouseWheel;
            if (wheel != 0.f) *scrollTo -= wheel * (total / static_cast<float>(count));
        }

        *scrollTo = std::clamp(*scrollTo, 0.f, maxScroll);

        // Snapped on the first frame, or the strip slides in when the page opens.
        scroll = std::clamp(Anim::ToSnapFirst(SubId(base, 802), *scrollTo, t.motion.base), 0.f,
                            maxScroll);
    } else {
        // Reset, so a strip that starts scrolling later begins from the left.
        *scrollTo = 0.f;
        *followed = *active;
    }

    // Tabs clip to the viewport. Chevron bands draw after the pop, so tabs never bleed in.
    if (scrolls) {
        ImGui::PushClipRect(ImVec2(viewL, origin.y), ImVec2(viewR, origin.y + height), true);
    }

    bool changed = false;

    // Content space starts at the viewport's left edge minus scroll. The underline animates
    // in this space. In screen space the scroll would apply twice and the bar would lag.
    const float contentX = viewL - scroll;

    float x = contentX;

    for (int i = 0; i < count; ++i) {
        const float wI = widths[static_cast<size_t>(i)];

        // How much of the tab is outside the viewport, as alpha. Fully hidden tabs are not
        // added, or ImGui can keep a clipped id as hovered.
        float vis = 1.f;
        if (scrolls) {
            const float hidden = std::max(0.f, viewL - x) + std::max(0.f, (x + wI) - viewR);
            vis = std::clamp(1.f - hidden / std::max(wI * kTabFadeSpan, 1.f), 0.f, 1.f);
            if (vis <= 0.004f) {
                x += wI;
                continue;
            }
        }

        const ImRect bb(ImVec2(x, origin.y), ImVec2(x + wI, origin.y + height));
        const ImGuiID tabId = SubId(base, static_cast<unsigned>(i));

        focus::Item(tabId, bb.Min, bb.Max, focus::Kind::Tabs);
        ImGui::ItemAdd(bb, tabId);
        bool hovered = false, held = false;
        if ((ImGui::ButtonBehavior(bb, tabId, &hovered, &held) || focus::Pressed(tabId)) &&
            *active != i) {
            *active = i;
            changed = true;
        }

        // The tab's description on hover. A tooltip window isn't bound by the strip's clip.
        if (hovered && tips && tips[i] && *tips[i]) Tooltip(tips[i]);

        const bool isActive = (*active == i);
        const float hoverT = Anim::To(SubId(tabId, 1), hovered ? 1.f : 0.f, t.motion.fast);

        const char* label = labels[static_cast<size_t>(i)].c_str();
        const ImVec2 ts = MeasureText(t.type.body, label, nullptr,
                                      isActive ? TextWeight::Semibold : TextWeight::Regular);
        const ImU32 col = Col::Alpha(
            isActive ? t.color.ink : Col::Mix(t.color.inkFaint, t.color.ink, hoverT), vis);
        const float top = bb.GetCenter().y - ts.y * 0.5f;

        // The room inside the tab. Wider than the text normally, and it buys the ellipsis when
        // squeezed. Centred on the drawn width so a truncated label stays centred.
        const float maxText = std::max(wI - pad * 2.f, 0.f);
        if (ts.x <= maxText) {
            DrawString(dl, t.type.body, ImVec2(bb.GetCenter().x - ts.x * 0.5f, top), col,
                       label, nullptr, isActive ? TextWeight::Semibold : TextWeight::Regular);
        } else {
            DrawStringClipped(dl, t.type.body,
                              ImVec2(bb.GetCenter().x - maxText * 0.5f, top), col,
                              label, maxText,
                              isActive ? TextWeight::Semibold : TextWeight::Regular);
        }

        x += wI;
    }

    // The selected box comes from the layout, not the draw loop, which culls a selection
    // scrolled out of view. After the loop so a click moves the bar the same frame.
    const int sel = std::clamp(*active, 0, count - 1);
    float selX = contentX;
    for (int i = 0; i < sel; ++i) selX += widths[static_cast<size_t>(i)];
    const float selW = widths[static_cast<size_t>(sel)];

    // The underline glides between tabs instead of jumping.
    const float ux =
        Anim::ToSnapFirst(SubId(base, 900), selX - contentX, t.motion.base) + contentX;
    const float uw = Anim::ToSnapFirst(SubId(base, 901), selW, t.motion.base);

    const float baseline = origin.y + height - Px(2.f);

    // Inset by the tab's padding when that is smaller. A fixed md inset on a squeezed tab
    // would invert the bar.
    const float half = Px(1.5f);
    const float inset = std::min(t.space.md, pad);
    const ImVec2 barMin(ux + inset, baseline - half);
    const ImVec2 barMax(ux + uw - inset, baseline + half);
    dl->AddRectFilled(barMin, barMax, t.color.accent, half);

    if (!scrolls) return changed;

    ImGui::PopClipRect();

    // The bands show only while the pointer is on the strip and fade with the travel left. A
    // click pages by a viewport less one tab, so something stays on screen across the press.
    const float step = total / static_cast<float>(count);
    const float page = std::max(step, (viewR - viewL) - step);
    const float reveal =
        Ease::OutCubic(Anim::To(SubId(base, 907), stripHovered ? 1.f : 0.f, t.motion.base));
    const float leftT = reveal * Ease::OutCubic(Anim::To(SubId(base, 903),
                                                        scroll > 1.f ? 1.f : 0.f, t.motion.fast));
    const float rightT =
        reveal * Ease::OutCubic(Anim::To(SubId(base, 904), scroll < maxScroll - 1.f ? 1.f : 0.f,
                                         t.motion.fast));

    // Hung off the viewport and short of the baseline, so the bands belong to the tab row.
    const float bandBot = origin.y + height - Px(2.f);
    if (EdgeBand(SubId(base, 905), ImRect(ImVec2(viewL - edge, origin.y), ImVec2(viewL, bandBot)),
                 Icon::ChevronLeft, ImVec2(-1.f, 0.f), leftT)) {
        *scrollTo = std::clamp(*scrollTo - page, 0.f, maxScroll);
    }
    if (EdgeBand(SubId(base, 906), ImRect(ImVec2(viewR, origin.y), ImVec2(viewR + edge, bandBot)),
                 Icon::ChevronRight, ImVec2(1.f, 0.f), rightT)) {
        *scrollTo = std::clamp(*scrollTo + page, 0.f, maxScroll);
    }

    return changed;
}

float NavRailWidth() { return Px(kRailWidthRef); }

bool NavRail(const char* id, int* active, const IconRef* icons, const char* const* names,
             const Tile* tones, const int* badges, int count, float height) {
    const Theme& t = T();
    if (count <= 0) return false;

    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return false;

    const ImGuiID base = w->GetID(id);
    const float railW = NavRailWidth();
    const float itemW = Px(kRailItemWRef);
    const float item = Px(kRailItemHRef);
    const float gap = t.space.sm;
    const float step = item + gap;
    const ImVec2 origin = w->DC.CursorPos;

    ImGui::ItemSize(ImVec2(railW, height));

    ImDrawList* dl = w->DrawList;

    // The rail's right edge. It's the only structural border in the shell and makes the nav
    // read as chrome.
    dl->AddRectFilled(ImVec2(origin.x + railW - 1.f, origin.y),
                      ImVec2(origin.x + railW, origin.y + height), t.color.strokeSoft);

    // A rail that fits is centred as a block with nothing clipped. Past
    // kRailMaxVisible entries, or when they do not fit, it scrolls between two
    // chevron bands and the entries keep their size.
    const float stackH = item * count + gap * (count - 1);
    const float edge = t.space.lg;
    const float capH = item * kRailMaxVisible + gap * (kRailMaxVisible - 1);
    const bool scrolls =
        count > kRailMaxVisible || stackH > height - t.space.sm * 2.f;

    // Kept in window storage, so ImGui evicts it with the window.
    ImGuiStorage* store = ImGui::GetStateStorage();
    // Both keys before either pointer, as in OverlayScrollbar. An insert can move the buffer.
    store->GetFloatRef(SubId(base, 700), 0.f);
    store->GetIntRef(SubId(base, 701), -1);
    float* scrollTo = store->GetFloatRef(SubId(base, 700), 0.f);
    int* followed = store->GetIntRef(SubId(base, 701), -1);

    // Read once. The wheel and the chevron bands both need it.
    const bool railHovered =
        ImGui::IsWindowHovered() &&
        ImGui::IsMouseHoveringRect(origin, ImVec2(origin.x + railW, origin.y + height), false);

    float viewTop = origin.y;
    float viewBot = origin.y + height;
    // Centred as a block. The scrolling branch below owns any stack taller than
    // the rail.
    float top = origin.y + std::max((height - stackH) * 0.5f, 0.f);
    float scroll = 0.f;
    float maxScroll = 0.f;

    if (scrolls) {
        // The lane is the column minus a chevron band at each end, capped to kRailMaxVisible
        // and centred in what is left.
        const float laneTop = origin.y + edge;
        const float laneBot = origin.y + height - edge;
        const float laneH = std::max(laneBot - laneTop, item);
        const float viewH = std::min(laneH, capH);
        viewTop = laneTop + (laneH - viewH) * 0.5f;
        viewBot = viewTop + viewH;
        maxScroll = std::max(stackH - viewH, 0.f);

        // Follow the selection on change only. The shell can move *active without touching
        // the rail, and chasing every frame would stop it being scrolled away.
        if (*followed != *active && *active >= 0 && *active < count) {
            const float a = static_cast<float>(*active) * step;
            if (a < *scrollTo) {
                *scrollTo = a;
            } else if (a + item > *scrollTo + viewH) {
                *scrollTo = a + item - viewH;
            }
            *followed = *active;
        }

        // The wheel anywhere over the rail. The shell window is NoScrollWithMouse, so nothing
        // else takes the event.
        if (railHovered) {
            const float wheel = ImGui::GetIO().MouseWheel;
            if (wheel != 0.f) *scrollTo -= wheel * step;
        }

        *scrollTo = std::clamp(*scrollTo, 0.f, maxScroll);

        // Snapped on the first frame, or the rail slides in when the shell opens.
        scroll = std::clamp(Anim::ToSnapFirst(SubId(base, 702), *scrollTo, t.motion.base), 0.f,
                            maxScroll);
        top = viewTop - scroll;
    } else {
        // Reset, so a rail that starts scrolling later begins from the top.
        *scrollTo = 0.f;
        *followed = *active;
    }

    const float x = origin.x + (railW - itemW) * 0.5f;

    // The accent as a tile, for when the caller names no tones. Tile hues come from the theme
    // file and can't follow the accent.
    const ThemeTile accentTile{t.color.accent, t.color.accentDeep, t.color.accentWash,
                               Col::Alpha(t.color.accent, 0.12f), t.color.accent};

    // Entries clip to the viewport. Chevron bands draw after the pop, so entries never bleed in.
    if (scrolls) {
        ImGui::PushClipRect(ImVec2(origin.x, viewTop), ImVec2(origin.x + railW, viewBot), true);
    }

    bool changed = false;
    for (int i = 0; i < count; ++i) {
        const float y = top + static_cast<float>(i) * step;

        // How much of the square is outside the viewport, as alpha. Fully hidden entries are
        // skipped, not drawn at zero, or ImGui keeps a clipped id as hovered and it eats clicks.
        float vis = 1.f;
        if (scrolls) {
            const float hidden =
                std::max(0.f, viewTop - y) + std::max(0.f, (y + item) - viewBot);
            vis = std::clamp(1.f - hidden / (item * kRailFadeSpan), 0.f, 1.f);
            if (vis <= 0.004f) continue;
        }

        const ImRect bb(ImVec2(x, y), ImVec2(x + itemW, y + item));
        const ImGuiID itemId = SubId(base, static_cast<unsigned>(i));

        focus::Item(itemId, bb.Min, bb.Max, focus::Kind::Rail);
        ImGui::ItemAdd(bb, itemId);
        bool hovered = false, held = false;
        if ((ImGui::ButtonBehavior(bb, itemId, &hovered, &held) || focus::Pressed(itemId)) &&
            *active != i) {
            *active = i;
            changed = true;
        }

        const bool isActive = (*active == i);
        const float hoverT = Ease::OutCubic(
            Anim::To(SubId(itemId, 1), hovered ? 1.f : 0.f, t.motion.fast));
        const float activeT = Ease::OutCubic(
            Anim::ToSnapFirst(SubId(itemId, 2), isActive ? 1.f : 0.f, t.motion.base));

        // A wash of the entry's hue when active or hovered, and no border. Null
        // `tones` means the accent, so the rail follows a user's accent colour.
        const ThemeTile& hue = tones ? Tone(tones[i]) : accentTile;

        const float radius = t.radius.md;
        const float fill = std::max(activeT * 0.12f, hoverT * 0.06f) * vis;
        if (fill > 0.004f) {
            // Hover washes the hue too, at a third the strength. A white lift vanished next
            // to an accent-washed selection.
            dl->AddRectFilled(bb.Min, bb.Max, Col::Alpha(hue.from, fill), radius);
        }

        // The resting glyph sits below the text tiers, so the rail reads as chrome.
        const ImU32 idle = Col::Mix(t.color.inkFaint, t.color.veil, 0.20f);
        const ImU32 lit = Col::Mix(Col::Mix(t.color.inkMute, t.color.ink, 0.28f), hue.from, 0.45f);
        const ImU32 resting = Col::Mix(idle, lit, hoverT);
        const float glyph = Px(22.f);
        DrawIconRef(dl, icons[i], ImVec2(bb.GetCenter().x, bb.Min.y + t.space.sm + glyph * 0.5f),
                    glyph, Col::Alpha(Col::Mix(resting, hue.from, activeT), vis),
                    1.f + 0.15f * activeT);

        // The name under the glyph, clipped with an ellipsis when it is too long.
        bool clipped = false;
        if (names && names[i]) {
            const std::string name = TrLabel(names[i]);
            const float nameW = MeasureText(t.type.micro, name.c_str(), nullptr,
                                            TextWeight::Semibold).x;
            clipped = nameW > itemW;
            const float shown = std::min(nameW, itemW);
            DrawStringClipped(dl, t.type.micro,
                              ImVec2(bb.GetCenter().x - shown * 0.5f,
                                     bb.Min.y + t.space.sm + glyph + t.space.xs),
                              Col::Alpha(Col::Mix(t.color.inkMute, t.color.ink, activeT), vis),
                              name.c_str(), itemW, TextWeight::Semibold);
        }

        // Unread pip, bordered in the shell colour so it reads as sitting on
        // top of the icon rather than punched through it.
        const int badge = badges ? badges[i] : 0;
        if (badge > 0) {
            char buf[8];
            if (badge > 99) {
                std::snprintf(buf, sizeof(buf), "99+");
            } else {
                std::snprintf(buf, sizeof(buf), "%d", badge);
            }
            const float pipH = Px(15.f);
            const float textW = MeasureText(t.type.micro * 0.85f, buf).x;
            const float pipW = std::max(pipH, textW + Px(7.f));
            const ImVec2 pmin(bb.Max.x - pipW * 0.72f, bb.Min.y - Px(2.f));
            const ImVec2 pmax(pmin.x + pipW, pmin.y + pipH);
            dl->AddRectFilled(ImVec2(pmin.x - Px(2.f), pmin.y - Px(2.f)),
                              ImVec2(pmax.x + Px(2.f), pmax.y + Px(2.f)),
                              Col::Alpha(t.color.surfaceAlt, vis), t.radius.pill);
            dl->AddRectFilled(pmin, pmax, Col::Alpha(t.color.danger, vis), t.radius.pill);
            DrawString(dl, t.type.micro * 0.85f,
                       ImVec2((pmin.x + pmax.x) * 0.5f - textW * 0.5f,
                              (pmin.y + pmax.y) * 0.5f - t.type.micro * 0.45f),
                       Col::White(vis), buf, nullptr, TextWeight::Semibold);
        }

        // The whole name on hover when it was clipped. Not on an entry that is
        // mostly scrolled out, where the tooltip would land over the next one.
        if (hovered && vis > 0.6f && clipped) Tooltip(TrLabel(names[i]).c_str());
    }

    if (!scrolls) return changed;

    ImGui::PopClipRect();

    // The bands show only while the pointer is on the rail, multiplied into the travel left
    // so a rail parked at the top shows one chevron. A click pages by a viewport less one
    // square, so something stays on screen across the press. A faded band skips ItemAdd in
    // EdgeBand and can't eat a click.
    const float page = std::max(step, (viewBot - viewTop) - step);
    const float reveal =
        Ease::OutCubic(Anim::To(SubId(base, 707), railHovered ? 1.f : 0.f, t.motion.base));
    const float upT = reveal * Ease::OutCubic(Anim::To(SubId(base, 703), scroll > 1.f ? 1.f : 0.f,
                                                       t.motion.fast));
    const float downT =
        reveal * Ease::OutCubic(
                     Anim::To(SubId(base, 704), scroll < maxScroll - 1.f ? 1.f : 0.f,
                              t.motion.fast));

    // Hung off the viewport, not the column. A capped viewport doesn't reach the ends of a
    // tall rail.
    const float bandW = railW - 1.f;   // stop short of the rail's own border
    if (EdgeBand(SubId(base, 705),
                 ImRect(ImVec2(origin.x, viewTop - edge), ImVec2(origin.x + bandW, viewTop)),
                 Icon::ChevronUp, ImVec2(0.f, -1.f), upT)) {
        *scrollTo = std::clamp(*scrollTo - page, 0.f, maxScroll);
    }
    if (EdgeBand(SubId(base, 706),
                 ImRect(ImVec2(origin.x, viewBot), ImVec2(origin.x + bandW, viewBot + edge)),
                 Icon::ChevronDown, ImVec2(0.f, 1.f), downT)) {
        *scrollTo = std::clamp(*scrollTo + page, 0.f, maxScroll);
    }

    return changed;
}

// Row box and gap in one place so ListRow and ListRowHeight can't disagree.
namespace {
float ListRowBoxHeight() {
    const Theme& t = T();
    return t.space.md * 2.f + t.type.body * 1.4f;
}
constexpr float kListRowGapRef = 12.f;

// Inset of the trailing action group from the row edge. Each square is the row minus this
// top and bottom, so the group reads as one band inside the row.
constexpr float kListRowActionInsetRef = 8.f;

float ListRowActionsWidth(int count) {
    if (count <= 0) return 0.f;
    return static_cast<float>(count) * ListRowActionSide() +
           static_cast<float>(count - 1) * T().space.xs;
}

// The last drawn row and its reserved action count, so ListRowAction can place into a rect
// the layout has moved past. Cleared on any row that didn't draw, so actions vanish with it.
ImGuiWindow* g_listRowWindow = nullptr;
ImRect g_listRowBox;
int g_listRowActions = 0;

}  // namespace

// Public so a caller drawing its own chrome in a reserved slot gets the same square. See
// the header.
float ListRowActionSide() { return ListRowBoxHeight() - Px(kListRowActionInsetRef) * 2.f; }

float ListRowHeight() { return ListRowBoxHeight() + Px(kListRowGapRef); }

void ListSectionRow(const char* text) {
    const float pitch = ListRowHeight();

    // The heading sits between the previous row's box and the next one, a space of gap plus
    // pitch. Equal room above and below puts its centre at (pitch - gap) / 2, half the row box.
    const float centre = ListRowBoxHeight() * 0.5f;

    // Overline centres its text in a block of OverlineHeight(). Asked of the widget, not
    // copied, so the clipper's pitch and the real cursor can't drift apart.
    const float block = OverlineHeight();
    const float top = (std::max)(0.f, centre - block * 0.5f);
    if (top > 0.f) Spacer(top);
    Overline(text);

    // Whatever is left, so the item measures exactly one pitch however the theme
    // scales.
    const float rest = (std::max)(0.f, pitch - top - block);
    if (rest > 0.f) Spacer(rest);
}

bool ListRow(const char* label, bool selected, const char* rightText, IconRef icon, int actions) {
    const Theme& t = T();
    // Clear both. ListRowBadge has no index to check, so a stale window would put a culled
    // row's badge on the last row that drew.
    g_listRowActions = 0;
    g_listRowWindow = nullptr;

    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return false;

    // The same tile a settings row is.
    const ImGuiID id = w->GetID(label);
    const float height = ListRowBoxHeight();
    const ImVec2 size(ImGui::GetContentRegionAvail().x, height);
    const ImRect bb(w->DC.CursorPos, w->DC.CursorPos + size);

    ImGui::ItemSize(ImVec2(size.x, ListRowHeight()));
    // Lets the row's own action buttons, submitted right after, take hover over it.
    // ItemHoverable refuses items whose rect another id already claimed. See ListRowAction.
    if (actions > 0) ImGui::SetNextItemAllowOverlap();
    if (!ImGui::ItemAdd(bb, id)) return false;

    g_listRowWindow = w;
    g_listRowBox = bb;
    g_listRowActions = actions;

    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);

    const float hoverT = Anim::To(SubId(id, 0), hovered ? 1.f : 0.f, t.motion.fast);
    const float selT = Anim::To(SubId(id, 1), selected ? 1.f : 0.f, t.motion.fast);

    ImDrawList* dl = w->DrawList;
    dl->AddRectFilled(bb.Min, bb.Max,
                      Col::Mix(Col::White(0.035f + hoverT * 0.025f), t.color.accentWash, selT),
                      t.radius.md);
    dl->AddRect(bb.Min, bb.Max,
                Col::Mix(Col::Mix(t.color.strokeSoft, t.color.stroke, hoverT),
                         Col::Alpha(t.color.accent, 0.35f), selT),
                t.radius.md, 0, 1.f);

    // No left-edge tick. The wash, accent hairline and accent icon already show selection.

    // Row labels are usually data and miss the catalog, which hands the name back. This is
    // for the fixed entries a list seeds itself with.
    const std::string visible = TrLabel(label);

    float x = bb.Min.x + t.space.lg;
    const ImU32 col = selected ? t.color.ink : Col::Mix(t.color.inkMute, t.color.ink, hoverT);

    if (!icon.Empty()) {
        const float glyph = t.type.body * 1.2f;
        DrawIconRef(dl, icon, ImVec2(x + glyph * 0.5f, bb.GetCenter().y), glyph,
                    selected ? t.color.accent : t.color.inkFaint, 1.1f);
        x += glyph + t.space.sm;
    }

    // Text stops at the padding, or at the action group's left edge. Reserved even if the
    // caller draws fewer buttons.
    float textRight = bb.Max.x - t.space.lg;
    if (actions > 0)
        textRight = bb.Max.x - Px(kListRowActionInsetRef) - ListRowActionsWidth(actions) -
                    t.space.sm;

    // Split the line before drawing either run. Otherwise wide right text starts further left
    // and hands the label a negative width, which DrawStringClipped treats as no limit. The
    // label keeps at least half the line and the value gets the rest, ellipsised.
    const float span = std::max(0.f, textRight - x);
    const float gap = t.space.md;

    float rightW = 0.f;
    if (rightText && *rightText) {
        rightText = Tr(rightText);
        const float labelW =
            MeasureText(t.type.body, visible.c_str(), nullptr, TextWeight::Medium).x;
        const float room = std::max(0.f, span - gap - std::min(labelW, span * 0.5f));
        rightW = std::min(MeasureText(t.type.small, rightText).x, room);
        if (rightW > 0.f)
            DrawStringClipped(dl, t.type.small,
                              ImVec2(textRight - rightW, bb.GetCenter().y - t.type.small * 0.5f),
                              t.color.inkFaint, rightText, rightW);
    }

    const float labelRoom = span - (rightW > 0.f ? rightW + gap : 0.f);
    if (labelRoom > 0.f)
        DrawStringClipped(dl, t.type.body, ImVec2(x, bb.GetCenter().y - t.type.body * 0.5f), col,
                          visible.c_str(), labelRoom, TextWeight::Medium);

    return pressed;
}

bool ListRowAction(int index, const char* id, IconRef icon, const char* tooltip, bool blocked) {
    if (index < 0 || index >= g_listRowActions) return false;

    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (!w || w != g_listRowWindow || w->SkipItems) return false;

    const Theme& t = T();
    const float side = ListRowActionSide();
    const float left = g_listRowBox.Max.x - Px(kListRowActionInsetRef) -
                       ListRowActionsWidth(g_listRowActions) +
                       static_cast<float>(index) * (side + t.space.xs);

    // Restore the layout exactly. The row already advanced the cursor, and a list clipper
    // sizes its scroll from a fixed pitch, so any extra height makes the rows drift.
    const ImVec2 cursor = w->DC.CursorPos;
    const ImVec2 maxPos = w->DC.CursorMaxPos;
    ImGui::SetCursorScreenPos(
        ImVec2(left, g_listRowBox.Min.y + (g_listRowBox.GetHeight() - side) * 0.5f));

    const int first = DimBegin();
    const bool hit = IconButton(id, icon, tooltip, side);
    if (blocked) DimEnd(first, 0.45f);

    w->DC.CursorPos = cursor;
    w->DC.CursorMaxPos = maxPos;
    return hit;
}

ImVec2 ListRowActionCentre(int index) {
    if (index < 0 || index >= g_listRowActions) return ImVec2(0.f, 0.f);
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (!w || w != g_listRowWindow) return ImVec2(0.f, 0.f);

    const float side = ListRowActionSide();
    const float left = g_listRowBox.Max.x - Px(kListRowActionInsetRef) -
                       ListRowActionsWidth(g_listRowActions) +
                       static_cast<float>(index) * (side + T().space.xs);
    return ImVec2(left + side * 0.5f, (g_listRowBox.Min.y + g_listRowBox.Max.y) * 0.5f);
}

bool ListRowSwitch(int index, const char* id, bool* value, const char* tooltip) {
    if (!value || index < 0 || index >= g_listRowActions) return false;

    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (!w || w != g_listRowWindow || w->SkipItems) return false;

    const Theme& t = T();
    const float side = ListRowActionSide();
    const float left = g_listRowBox.Max.x - Px(kListRowActionInsetRef) -
                       ListRowActionsWidth(g_listRowActions) +
                       static_cast<float>(index) * (side + t.space.xs);

    // The switch fills the square's width and a bit over half its height. The settings
    // row's 46x26 doesn't fit the action lane.
    const float trackH = std::max(Px(12.f), side * 0.58f);
    const ImVec2 min(left, g_listRowBox.Min.y + (g_listRowBox.GetHeight() - trackH) * 0.5f);
    const ImVec2 max(left + side, min.y + trackH);

    // Restore the layout exactly, as in ListRowAction.
    const ImVec2 cursor = w->DC.CursorPos;
    const ImVec2 maxPos = w->DC.CursorMaxPos;

    // The hit box is the whole square. A 30x17 track alone is too easy to miss.
    ImGui::SetCursorScreenPos(
        ImVec2(left, g_listRowBox.Min.y + (g_listRowBox.GetHeight() - side) * 0.5f));
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(side, side));
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiID itemId = ImGui::GetItemID();

    w->DC.CursorPos = cursor;
    w->DC.CursorMaxPos = maxPos;

    if (pressed) *value = !*value;

    // SnapFirst, as in Toggle. A scrolled list re-submits rows all the time.
    const float raw = Anim::ToSnapFirst(SubId(itemId, 0), *value ? 1.f : 0.f, t.motion.base);
    const float on = Ease::OutCubic(raw);
    const float slide = std::clamp(Ease::OutBack(raw, 1.10f), -0.15f, 1.15f);

    DrawSwitch(w->DrawList, min, max, on, slide);

    // Hover rings the track, not the square behind it. A box around a pill reads as a second
    // widget. The row already has its own hover wash.
    if (hovered) {
        w->DrawList->AddRect(min, max, Col::Alpha(t.color.accent, 0.55f),
                             (max.y - min.y) * 0.5f, 0, 1.f);
        if (tooltip && *tooltip) Tooltip(tooltip);
    }

    return pressed;
}

void ListRowBadge(const char* text, ImU32 color, IconRef icon) {
    if (!text || !*text) return;

    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (!w || w != g_listRowWindow || w->SkipItems) return;

    const Theme& t = T();
    const ImVec2 size = ChipSize(text, !icon.Empty());
    if (size.x <= 0.f) return;

    // The row's text stop, worked out the same way as in ListRow.
    float right = g_listRowBox.Max.x - t.space.lg;
    if (g_listRowActions > 0)
        right = g_listRowBox.Max.x - Px(kListRowActionInsetRef) -
                ListRowActionsWidth(g_listRowActions) - t.space.sm;

    // Restore the layout exactly, as in ListRowAction.
    const ImVec2 cursor = w->DC.CursorPos;
    const ImVec2 maxPos = w->DC.CursorMaxPos;

    ImGui::SetCursorScreenPos(
        ImVec2(right - size.x, g_listRowBox.GetCenter().y - size.y * 0.5f));
    Badge(text, color, icon);

    w->DC.CursorPos = cursor;
    w->DC.CursorMaxPos = maxPos;
}

namespace {

struct ColumnRestore {
    float work;
    float content;
    // The window the saved rects belong to. CardBegin and CardEnd straddle a child window,
    // and a pop in the wrong window would clamp one and corrupt the other.
    const ImGuiWindow* window;
};

std::vector<ColumnRestore> g_columnStack;

}  // namespace

void PushColumnWidth(float width) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    g_columnStack.push_back({w->WorkRect.Max.x, w->ContentRegionRect.Max.x, w});

    // Both rects. GetContentRegionAvail reads ContentRegionRect, while wrapping and item
    // sizing read WorkRect. Clamping one gives a column half the widgets ignore.
    const float right = w->DC.CursorPos.x + width;
    w->WorkRect.Max.x = right;
    w->ContentRegionRect.Max.x = right;
}

void PopColumnWidth() {
    if (g_columnStack.empty()) return;
    const ColumnRestore restore = g_columnStack.back();
    g_columnStack.pop_back();

    // A mismatch is a caller bug. Writing into the wrong window would add a second one, so
    // skip and log.
    const ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w != restore.window) {
        XT_LOG_ONCE(Warn, Cat::Ui, "column width popped in a different window than it was pushed");
        return;
    }
    ImGui::GetCurrentWindow()->WorkRect.Max.x = restore.work;
    ImGui::GetCurrentWindow()->ContentRegionRect.Max.x = restore.content;
}

float KeyValueHeight() { return T().type.small * 2.1f; }

void KeyValue(const char* key, const char* value, ImU32 valueColor) {
    // Both sides. The value is often a caption like "Automatic", and data just misses the
    // catalog.
    key = Tr(key);
    value = value ? Tr(value) : nullptr;

    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return;

    const float lineH = KeyValueHeight();
    const ImVec2 pos = w->DC.CursorPos;
    ImDrawList* dl = w->DrawList;
    const float width = ImGui::GetContentRegionAvail().x;

    // Measured at the drawn weight. Measured Regular, a right-aligned value overruns its
    // room and loses its last glyph at a scrolling body's clip edge.
    const float valueW =
        value ? MeasureText(t.type.small, value, nullptr, TextWeight::Medium).x : 0.f;
    const float textRoom = width - valueW - t.space.md;

    const float y = pos.y + lineH * 0.5f - t.type.small * 0.5f;

    DrawStringClipped(dl, t.type.small, ImVec2(pos.x, y), t.color.inkFaint, key, textRoom);
    if (value) {
        DrawString(dl, t.type.small, ImVec2(pos.x + width - valueW, y),
                   valueColor ? valueColor : t.color.inkMute, value, nullptr, TextWeight::Medium);
    }

    ImGui::Dummy(ImVec2(width, lineH));
}

void ReadoutPlate(const ReadoutLine* lines, int count, bool pictures) {
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems || !lines || count <= 0) return;

    ImDrawList* dl = w->DrawList;
    const ImVec2 origin = w->DC.CursorPos;
    const float width = ImGui::GetContentRegionAvail().x;
    const float pad = t.space.lg;
    const float iconRoom = pictures ? Px(18.f) + t.space.sm : 0.f;

    // The value takes what the name leaves, and never less than half, so both show where they start.
    struct Fit {
        float height;
        float valueW;
        float textW;
        bool helped;
        bool cut;
    };
    std::vector<Fit> fits;
    float total = 0.f;
    for (int i = 0; i < count; ++i) {
        const ReadoutLine line{Tr(lines[i].name), Tr(lines[i].value), lines[i].help ? Tr(lines[i].help) : nullptr, lines[i].icon};
        const float room = std::max(width - pad * 2.f - iconRoom, Px(24.f));
        const float nameW = MeasureText(t.type.body, line.name).x;
        const float valueFull = std::ceil(MeasureText(t.type.body, line.value, nullptr, TextWeight::Medium).x);
        Fit fit{};
        fit.valueW = std::min(valueFull, std::max(room - nameW - t.space.md, room * 0.5f));
        fit.textW = std::max(room - fit.valueW - t.space.md, 0.f);
        const bool help = line.help && *line.help;
        fit.helped = help && MeasureText(t.type.small, line.help).x <= fit.textW;
        fit.cut = valueFull > fit.valueW || nameW > fit.textW + 1.f || (help && !fit.helped);
        fit.height = Px(fit.helped ? 58.f : 40.f);
        total += fit.height;
        fits.push_back(fit);
    }

    dl->AddRectFilled(origin, origin + ImVec2(width, total), Col::White(0.035f), t.radius.md);
    dl->AddRect(origin, origin + ImVec2(width, total), t.color.strokeSoft, t.radius.md, 0, 1.f);
    float y = origin.y;
    for (int i = 0; i < count; ++i) {
        const ReadoutLine line{Tr(lines[i].name), Tr(lines[i].value), lines[i].help ? Tr(lines[i].help) : nullptr, lines[i].icon};
        const Fit& fit = fits[static_cast<size_t>(i)];
        const float cy = y + fit.height * 0.5f;
        const float x = origin.x + pad + iconRoom;
        if (i > 0)
            dl->AddRectFilled(ImVec2(origin.x + 1.f, y), ImVec2(origin.x + width - 1.f, y + 1.f), t.color.strokeSoft);
        if (pictures)
            DrawIconRef(dl, line.icon, ImVec2(origin.x + pad + Px(9.f), cy), Px(18.f), t.color.inkMute);
        const ImU32 ink = Col::Mix(t.color.inkMute, t.color.ink, 0.55f);
        const float nameY = fit.helped ? cy - Px(9.5f) : cy;
        DrawStringClipped(dl, t.type.body, ImVec2(x, TextTopForCentre(t.type.body, nameY)), ink, line.name, fit.textW);
        if (fit.helped)
            DrawString(dl, t.type.small, ImVec2(x, TextTopForCentre(t.type.small, cy + Px(9.5f))), t.color.inkFaint,
                       line.help);
        DrawStringClipped(dl, t.type.body,
                          ImVec2(origin.x + width - pad - fit.valueW, TextTopForCentre(t.type.body, cy, TextWeight::Medium)),
                          t.color.inkMute, line.value, fit.valueW + 1.f, TextWeight::Medium);
        if (fit.cut && ImGui::IsWindowHovered() && !ImGui::IsAnyItemActive() &&
            ImGui::IsMouseHoveringRect(ImVec2(origin.x, y), ImVec2(origin.x + width, y + fit.height)) &&
            ImGui::GetCurrentContext()->MouseStationaryTimer >= ImGui::GetStyle().HoverStationaryDelay) {
            std::string whole = std::string(line.name) + "  " + line.value;
            if (line.help && *line.help) whole += std::string("\n") + line.help;
            Tooltip(whole.c_str());
        }
        y += fit.height;
    }

    // The same gap under it as a settings row.
    ImGui::ItemSize(ImVec2(width, total + std::max(t.space.md - ImGui::GetStyle().ItemSpacing.y, 0.f)));
    ImGui::ItemAdd(ImRect(origin, origin + ImVec2(width, total)), 0);
    NoteTrailingGap(t.space.md);
}

bool ActionCard(const char* id, IconRef icon, const char* title, const char* description,
                const char* buttonLabel, Tile tone, const char* tag, bool disabled, bool danger,
                float width) {
    // Before measuring. The height depends on how the description wraps, and the button on
    // its label.
    title = Tr(title);
    description = Tr(description);
    buttonLabel = Tr(buttonLabel);
    tag = tag ? Tr(tag) : nullptr;

    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return false;

    if (width <= 0.f) width = ImGui::GetContentRegionAvail().x;

    const float pad = t.space.lg;
    const float tile = Px(42.f);
    const float textLeft = pad + tile + t.space.md;
    const float textW = std::max(width - textLeft - pad, Px(40.f));

    const float titleH = t.type.h2 * 1.45f;
    const float descH = WrappedTextHeight(description, t.type.small, textW);
    const float headH = std::max(tile, titleH + descH);

    const float btnH = t.type.small + t.space.sm * 2.f + Px(2.f);
    const float height = pad + headH + t.space.md + btnH + pad;

    const ImVec2 origin = w->DC.CursorPos;
    const ImVec2 max(origin.x + width, origin.y + height);
    const ImGuiID cardId = w->GetID(id);

    ImGui::ItemSize(ImVec2(width, height));
    if (!ImGui::ItemAdd(ImRect(origin, max), cardId)) return false;

    const bool over = !disabled && ImGui::IsMouseHoveringRect(origin, max);
    const float hoverT = Ease::OutCubic(Anim::To(SubId(cardId, 0), over ? 1.f : 0.f, t.motion.base));

    ImDrawList* dl = w->DrawList;

    // The card lifts on hover. Two pixels up, a shadow underneath, and a brighter hairline.
    const float lift = hoverT * Px(2.f);
    const ImVec2 cmin(origin.x, origin.y - lift);
    const ImVec2 cmax(max.x, max.y - lift);

    if (hoverT > 0.01f) DropShadow(dl, cmin, cmax, t.radius.lg, hoverT * t.elev.card);
    GlassRect(dl, cmin, cmax, t.radius.lg, disabled ? 0.55f : 1.f,
              Col::Mix(t.color.strokeSoft, t.color.stroke, hoverT));

    const float alpha = disabled ? 0.45f : 1.f;
    const float ty = cmin.y + pad;

    // The tile grows on hover.
    {
        const float grow = 1.f + hoverT * 0.10f;
        const float side = tile * grow;
        const ImVec2 c(cmin.x + pad + tile * 0.5f, ty + tile * 0.5f);
        DrawIconTile(dl, ImVec2(c.x - side * 0.5f, c.y - side * 0.5f),
                     ImVec2(c.x + side * 0.5f, c.y + side * 0.5f), tone, icon, Px(13.f) * grow,
                     hoverT);
    }

    float x = cmin.x + textLeft;
    float used = 0.f;
    {
        DisplayFace face;
        used = DrawStringClipped(dl, t.type.h2, ImVec2(x, ty + Px(2.f)),
                                 Col::Alpha(t.color.ink, alpha), title, textW,
                                 TextWeight::Semibold);
    }

    if (tag && *tag) {
        const float tagSize = t.type.micro * 0.86f;
        const float tagW = MeasureTracked(tagSize, tag, 0.14f);
        const ImVec2 tpad(t.space.sm, Px(3.f));
        const ImVec2 tmin(x + used + t.space.sm, ty + Px(1.f));
        const ImVec2 tmax(tmin.x + tagW + tpad.x * 2.f, tmin.y + tagSize + tpad.y * 2.f);
        if (tmax.x < cmax.x - pad) {
            dl->AddRectFilled(tmin, tmax, Col::White(0.05f * alpha), t.radius.pill);
            dl->AddRect(tmin, tmax, Col::Alpha(t.color.strokeSoft, alpha), t.radius.pill, 0,
                        1.f);
            DrawTracked(dl, tagSize, ImVec2(tmin.x + tpad.x, tmin.y + tpad.y),
                        Col::Alpha(t.color.inkFaint, alpha), tag, 0.14f);
        }
    }

    WrappedText(dl, description, t.type.small, ImVec2(x, ty + titleH - Px(2.f)), textW,
                Col::Alpha(t.color.inkFaint, alpha));

    // The button is pinned to the bottom-left so a row of cards with different
    // description lengths still has its actions on one line.
    bool pressed = false;
    if (buttonLabel && *buttonLabel) {
        // Measured at SemiBold, the drawn weight. Regular comes up short and centres off by a
        // pixel or two.
        const float labelW = MeasureText(t.type.small, buttonLabel, nullptr, TextWeight::Semibold).x;
        const ImVec2 bmin(cmin.x + pad, cmax.y - pad - btnH);
        const ImVec2 bmax(bmin.x + labelW + t.space.lg * 2.f, bmin.y + btnH);

        bool bHovered = false, bHeld = false;
        const ImGuiID btnId = SubId(cardId, 1);
        ImGui::ItemAdd(ImRect(bmin, bmax), btnId);
        const bool clicked = ImGui::ButtonBehavior(ImRect(bmin, bmax), btnId, &bHovered, &bHeld);
        if (!disabled) pressed = clicked;

        const float bt = Ease::OutCubic(
            Anim::To(SubId(cardId, 2), (bHovered && !disabled) ? 1.f : 0.f, t.motion.fast));

        const ImU32 fill = disabled  ? Col::White(0.03f)
                           : danger  ? Col::Alpha(t.color.danger, 0.10f + 0.10f * bt)
                                     : Col::White(0.05f + 0.04f * bt);
        const ImU32 edge = disabled  ? t.color.strokeSoft
                           : danger  ? Col::Alpha(t.color.danger, 0.28f)
                                     : Col::Mix(t.color.strokeSoft, t.color.stroke, bt);
        const ImU32 ink = disabled  ? t.color.inkFaint
                          : danger  ? Col::Mix(t.color.danger, Col::White(), 0.25f + 0.2f * bt)
                                    : Col::Mix(t.color.inkMute, t.color.ink, bt);

        dl->AddRectFilled(bmin, bmax, fill, t.radius.md);
        dl->AddRect(bmin, bmax, edge, t.radius.md, 0, 1.f);
        DrawString(dl, t.type.small,
                   ImVec2((bmin.x + bmax.x) * 0.5f - labelW * 0.5f,
                          (bmin.y + bmax.y) * 0.5f - t.type.small * 0.6f),
                   ink, buttonLabel, nullptr, TextWeight::Semibold);
    }

    return pressed;
}

void StatTile(const char* caption, const char* value, IconRef icon, ImU32 accent, float width) {
    // Both are asked. The value is usually a formatted figure that just misses the catalog.
    caption = Tr(caption);
    value = value ? Tr(value) : nullptr;

    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return;

    if (width <= 0.f) width = ImGui::GetContentRegionAvail().x;
    if (accent == 0) accent = t.color.accent;

    // A caption pill over a large readout. Rounded md, not a card's lg, since
    // it sits inside a card.
    const float pad = t.space.md;
    const float capH = t.type.micro * 2.6f;
    const float height = capH + Px(12.f) + Px(22.f) + pad * 2.f;
    const ImVec2 pos = w->DC.CursorPos;
    const ImVec2 max(pos.x + width, pos.y + height);
    ImDrawList* dl = w->DrawList;

    GlassRect(dl, pos, max, t.radius.md);

    {
        const float glyph = Px(12.f);
        const float capW = MeasureText(t.type.micro, caption).x;
        const ImVec2 cmin(pos.x + pad, pos.y + pad);
        const ImVec2 cmax(std::min(cmin.x + Px(10.f) * 2.f + glyph + Px(6.f) + capW,
                                   max.x - pad),
                          cmin.y + capH - Px(6.f));
        dl->AddRectFilled(cmin, cmax, Col::White(0.05f), t.radius.pill);
        dl->AddRect(cmin, cmax, t.color.strokeSoft, t.radius.pill, 0, 1.f);

        DrawIconRef(dl, icon, ImVec2(cmin.x + Px(10.f) + glyph * 0.5f, (cmin.y + cmax.y) * 0.5f),
                    glyph, accent, 1.15f);
        DrawStringClipped(dl, t.type.micro,
                          ImVec2(cmin.x + Px(10.f) + glyph + Px(6.f),
                                 (cmin.y + cmax.y) * 0.5f - t.type.micro * 0.62f),
                          Col::Mix(t.color.inkMute, t.color.ink, 0.24f), caption,
                          cmax.x - cmin.x - glyph - Px(10.f) * 2.f, TextWeight::Medium);
    }

    // The large readout, sitting on the tile's bottom padding.
    {
        DisplayFace face;
        DrawStringClipped(dl, Px(22.f), ImVec2(pos.x + pad, max.y - pad - Px(22.f)), t.color.ink,
                          value, width - pad * 2.f, TextWeight::Semibold);
    }

    ImGui::Dummy(ImVec2(width, height));
}

namespace {

// A 12px gutter holding a 4px pill, accent-tinted 30% at rest, 55% hovered, 72% held. The
// pill is what you see and the gutter is what you hit, since a 4px target is too hard to hit.
constexpr float kBarGutterRef = 12.f;
constexpr float kBarPillRef = 4.f;
constexpr float kBarMinPillRef = 28.f;

// The square end buttons, and the height below which they drop. Shorter bars are a plain
// full-height pill, better than three controls squeezed into 60px.
constexpr float kBarEndRef = 12.f;
constexpr float kBarEndsMinRef = 96.f;

// A click on an arrow moves about a row. Held past the delay it glides, which is easier to
// stop on a line than a stepping repeat. A held click in the track glides to the pointer.
constexpr float kBarStepRef = 48.f;
constexpr float kBarGlideRef = 900.f;    // px/sec
constexpr float kBarHoldDelay = 0.28f;   // seconds held before the glide starts
constexpr float kBarPageFrac = 0.9f;     // of the visible height, per page click

// The hair of extent past the last item, so the end of the travel does not land
// on its bottom edge. See the note at the top of OverlayScrollbar.
constexpr float kScrollTailRef = 2.f;

enum BarGrab { BarNone = 0, BarPill, BarUp, BarDown, BarPageUp, BarPageDown };

// The window ImGui would have wheeled. Start under the pointer and bubble out of children
// that can't scroll or don't take the wheel. This mirrors the vertical half of
// FindBestWheelingWindow and has to keep agreeing with it.
ImGuiWindow* WheelTargetWindow() {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* win = g.HoveredWindow;
    while (win && (win->Flags & ImGuiWindowFlags_ChildWindow) && win->ParentWindow) {
        const bool scrolls = win->ScrollMax.y != 0.f;
        const bool inputsOff = (win->Flags & ImGuiWindowFlags_NoScrollWithMouse) &&
                               !(win->Flags & ImGuiWindowFlags_NoMouseInputs);
        if (scrolls && !inputsOff) break;
        win = win->ParentWindow;
    }
    return win;
}

// One region takes the wheel per frame. Regions close innermost first, so the first claim
// is the deepest one under the pointer. An outset bar's lane sits over its parent, so
// without this one notch would move both.
ImGuiID g_wheelOwner = 0;
int g_wheelOwnerFrame = -1;

}  // namespace

// Three device pixels is a floor. It covers two truncations plus the stroke overhang, and
// Px() goes under that at the smallest scale.
float ScrollTail() { return std::max(Px(kScrollTailRef), 3.f); }

void ScrollFade() {
    ImGuiWindow* body = ImGui::GetCurrentWindow();
    const float more = body->ScrollMax.y - body->Scroll.y;
    if (more <= 0.5f) return;
    const float edge = body->InnerRect.Max.y;
    // Shorter near the end, so it goes as the last row comes in and not in one step.
    const float band = std::min({Px(30.f), more, body->InnerRect.GetHeight() * 0.5f});
    // What scrolls inside it draws to lists of its own, like an open row's options.
    for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        if (window->Active && ImGui::IsWindowChildOf(window, body, false))
            FadeBelow(window->DrawList, edge - band, edge);
}

void OverlayScrollbar(float outset) {
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (!w) return;

    // Give the extent a tail so the last row doesn't end on the clip line. ItemSize and
    // CalcWindowContentSizes each truncate, and a hairline is stroked centred on its rect, so
    // at 150% the last row's border gets scissored. Added here because this runs last in
    // every scroll region, after CardEnd has measured its body. Only when the region already
    // scrolls this frame, tested against the same sum ImGui uses minus the tail, so it can't
    // latch itself.
    {
        const float extent =
            w->DC.CursorMaxPos.y - w->DC.CursorStartPos.y + w->WindowPadding.y * 2.f;
        // More than a whole pixel over. BeginChild truncates its height, so content at
        // fractional offsets overhangs by a fraction. With the tail that would be a ~3px
        // scroll range over nothing. Real overflow past a pixel scrolls either way.
        if (extent > w->InnerRect.GetHeight() + 1.f) w->DC.CursorMaxPos.y += ScrollTail();
    }

    const float maxScroll = ImGui::GetScrollMaxY();
    if (maxScroll <= 0.f) return;

    // A bar is being drawn, which an enclosing card needs to know. See CardEnd. The card
    // clears it when its body opens. Not from a popup, whose bar floats over the page and
    // isn't inside the card.
    if ((w->RootWindow->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) == 0)
        g_barDrawnInBody = true;

    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiID id = w->GetID("##overlayscroll");
    ImGuiStorage* store = ImGui::GetStateStorage();

    // Always visible, brightening on hover. Fading out suits a light theme, where a resting
    // track reads as a border.
    const float scroll = ImGui::GetScrollY();
    const float lastScroll = store->GetFloat(SubId(id, 1), -1.f);
    const bool moved = lastScroll >= 0.f && scroll != lastScroll;
    store->SetFloat(SubId(id, 1), scroll);

    const ImRect inner = w->InnerRect;
    const float pillW = Px(kBarPillRef);
    const float pillX = inner.Max.x - pillW - Px(4.f) + std::max(outset, 0.f);
    const float cx = pillX + pillW * 0.5f;
    const float laneHalf = Px(kBarGutterRef) * 0.5f;

    const float railTop = inner.Min.y;
    const float railBot = inner.Max.y;
    const float railH = railBot - railTop;

    const bool ends = railH >= Px(kBarEndsMinRef);
    const float endH = ends ? Px(kBarEndRef) : 0.f;
    const float trackTop = railTop + endH;
    const float trackH = std::max(railH - endH * 2.f, Px(2.f));

    // The pill is sized against the visible height but travels the track between the
    // buttons. Two spans, so the fraction and travel are worked out apart.
    const float visibleFrac = railH / (railH + maxScroll);
    const float pillH = std::min(std::max(trackH * visibleFrac, Px(kBarMinPillRef)), trackH);
    const float travel = std::max(trackH - pillH, 1.f);
    const float pillY = trackTop + travel * ImClamp(scroll / maxScroll, 0.f, 1.f);

    const ImRect lane(ImVec2(cx - laneHalf, railTop), ImVec2(cx + laneHalf, railBot));
    const ImRect upBox(ImVec2(lane.Min.x, railTop), ImVec2(lane.Max.x, railTop + endH));
    const ImRect downBox(ImVec2(lane.Min.x, railBot - endH), ImVec2(lane.Max.x, railBot));
    const ImRect grip(ImVec2(lane.Min.x, pillY), ImVec2(lane.Max.x, pillY + pillH));

    // Hit-tested by hand. ItemHoverable rejects any window other than g.HoveredWindow, and an
    // outset bar sits in the parent's gutter. Testing the shared root covers both placements.
    // ActiveId still arbitrates, so a grabbed bar keeps the drag when the pointer leaves.
    const bool sameRoot = g.HoveredWindow && g.HoveredWindow->RootWindow == w->RootWindow;
    const bool inLane = sameRoot && ImGui::IsMouseHoveringRect(lane.Min, lane.Max, false);
    const bool overLane = inLane && (g.ActiveId == 0 || g.ActiveId == id);

    // A fresh click takes ActiveId even if a row underneath just claimed it. The bar is
    // hit-tested last, and a full-width row would swallow every click. Rows fire on release
    // only while they hold ActiveId. A held button can't click again, so no real drag is lost.
    int mode = g.ActiveId == id ? store->GetInt(SubId(id, 2), BarNone) : BarNone;
    if (g.ActiveId != id && inLane && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const ImVec2 m = g.IO.MousePos;
        if (ends && upBox.Contains(m)) {
            mode = BarUp;
        } else if (ends && downBox.Contains(m)) {
            mode = BarDown;
        } else if (grip.Contains(m)) {
            mode = BarPill;
            // Keep the grab offset so the pill's middle doesn't jump to the cursor.
            store->SetFloat(SubId(id, 3), m.y - pillY);
        } else {
            mode = m.y < pillY ? BarPageUp : BarPageDown;
        }
        store->SetInt(SubId(id, 2), mode);
        ImGui::SetActiveID(id, w);
    }

    // The wheel is taken by hand too. An outset bar sits in the parent's gutter, so ImGui
    // routes its notches to the parent. Routing happens in NewFrame, so the key is owned a
    // frame ahead and only an armed frame's notch is ours, or it would scroll twice. Taken
    // for the whole region so the notch can be eased instead of jumping first.
    const bool wantWheel = inLane || WheelTargetWindow() == w;
    bool claimed = false;
    if (wantWheel) {
        if (g_wheelOwnerFrame != g.FrameCount) {
            g_wheelOwnerFrame = g.FrameCount;
            g_wheelOwner = id;
        }
        claimed = (g_wheelOwner == id);
    }

    const bool armed = store->GetInt(SubId(id, 6), -1) == g.FrameCount - 1;
    if (claimed) {
        ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, id);
        store->SetInt(SubId(id, 6), g.FrameCount);
    }
    const bool wheeling = claimed && armed && !g.IO.KeyCtrl && g.IO.MouseWheel != 0.f;

    // Inputs move a target and the position eases toward it. The position is kept here, not
    // read back off the window, since ImGui rounds the applied scroll and the easing tail
    // would stall short. Rounding then only picks which frame shows each pixel.
    // Both keys exist before either pointer is taken. An insert can reallocate the buffer.
    store->GetFloatRef(SubId(id, 7), scroll);
    store->GetFloatRef(SubId(id, 8), scroll);
    float* want = store->GetFloatRef(SubId(id, 7), scroll);
    float* pos = store->GetFloatRef(SubId(id, 8), scroll);

    // Adopt any outside scroll move, like SetScrollHereY or content shrinking, or an in-flight
    // target drags the region back. Compared against where the window would sit after the
    // last request, rounding and clamp included.
    if (scroll != ImMin(std::round(ImMax(*pos, 0.f)), maxScroll)) {
        *pos = scroll;
        *want = scroll;
    }

    const bool dragging = g.ActiveId == id;
    if (!dragging && wheeling) {
        // The same step UpdateMouseWheel uses. Added to the target, so two quick notches
        // cover two notches of list.
        const float step = ImTrunc(ImMin(5.f * w->FontRefSize, railH * 0.67f));
        *want -= g.IO.MouseWheel * step;
    }

    // The pill drag snaps instead of easing. See below.
    bool snap = false;
    if (dragging) {
        // Required. Since 1.87 KeepAliveID lives in ItemAdd, so without it the next NewFrame
        // clears the active id and the drag never registers.
        ImGui::KeepAliveID(id);

        const float downFor = g.IO.MouseDownDuration[ImGuiMouseButton_Left];
        const bool first = downFor <= 0.f;   // the frame of the click itself
        const bool glide = downFor > kBarHoldDelay;

        switch (mode) {
            case BarPill: {
                const float grab = store->GetFloat(SubId(id, 3), 0.f);
                *want = (g.IO.MousePos.y - grab - trackTop) / travel * maxScroll;
                // The pill follows the pointer exactly. Easing what the hand holds feels slippery.
                snap = true;
                break;
            }
            case BarUp:
            case BarDown: {
                const float dir = mode == BarUp ? -1.f : 1.f;
                if (first) *want += dir * Px(kBarStepRef);
                else if (glide) *want += dir * Px(kBarGlideRef) * g.IO.DeltaTime;
                break;
            }
            case BarPageUp:
            case BarPageDown: {
                const float dir = mode == BarPageUp ? -1.f : 1.f;
                // The glide stops once the pill reaches the pointer. Tested against where the
                // pill is heading, not where it's painted, or the lag carries it past the click.
                const float wantY = trackTop + travel * ImClamp(*want / maxScroll, 0.f, 1.f);
                const bool reached = g.IO.MousePos.y >= wantY && g.IO.MousePos.y <= wantY + pillH;
                if (first) *want += dir * railH * kBarPageFrac;
                else if (glide && !reached) *want += dir * Px(kBarGlideRef) * g.IO.DeltaTime;
                break;
            }
            default:
                break;
        }

        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            ImGui::ClearActiveID();
            store->SetInt(SubId(id, 2), BarNone);
        }
    }

    *want = ImClamp(*want, 0.f, maxScroll);

    // Frame-rate independent exponential smoothing with Anim::To's time constant, so lists
    // settle at the same speed as everything else. Not Anim itself because outside moves
    // must be adopted. The last hundredth of a pixel snaps, since this value decides whether
    // the window gets written.
    if (snap || t.motion.base <= 0.f) {
        *pos = *want;
    } else {
        *pos += (*want - *pos) * (1.f - std::exp(-g.IO.DeltaTime / t.motion.base));
        if (std::fabs(*want - *pos) < 0.01f) *pos = *want;
    }

    // A scroll request the region made this frame wins. This runs last, and writing here
    // would undo a SetScrollHereY from the panel that owns the list. Otherwise the window is
    // only told when the shown pixel changes.
    float shown = *pos;
    if (w->ScrollTarget.y < FLT_MAX) {
        shown = scroll;
    } else if (ImMin(std::round(ImMax(*pos, 0.f)), maxScroll) != scroll) {
        ImGui::SetScrollY(w, *pos);
    }

    // Painted at the scroll just asked for. SetScrollY lands on the next Begin, so the old
    // value would leave the pill a frame behind.
    const float paintY = trackTop + travel * ImClamp(shown / maxScroll, 0.f, 1.f);

    const bool regionHover = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows |
                                                    ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    float tone = 0.30f;
    if (regionHover || moved) tone = 0.40f;
    if (overLane) tone = 0.55f;
    if (dragging && mode == BarPill) tone = 0.72f;
    const float alpha = Anim::To(id, tone, t.motion.fast);

    const bool hotUp = ends && overLane && upBox.Contains(g.IO.MousePos);
    const bool hotDown = ends && overLane && downBox.Contains(g.IO.MousePos);
    const float upT = Anim::To(SubId(id, 4), (hotUp || (dragging && mode == BarUp)) ? 1.f : 0.f,
                               t.motion.fast);
    const float downT = Anim::To(SubId(id, 5), (hotDown || (dragging && mode == BarDown)) ? 1.f : 0.f,
                                 t.motion.fast);

    // An arrow with nowhere left to go dims instead of vanishing, so nothing else moves.
    const float upEnd = shown > 0.5f ? 1.f : 0.42f;
    const float downEnd = shown < maxScroll - 0.5f ? 1.f : 0.42f;

    ImDrawList* dl = w->DrawList;
    // An outset bar lands outside the child's own clip rect, so it would be
    // scissored away entirely. The gutter it is drawn into belongs to the
    // parent card, and the caller has promised it is empty.
    const bool escapes = outset > 0.f;
    if (escapes) {
        dl->PushClipRect(w->ClipRect.Min, ImVec2(lane.Max.x + Px(1.f), w->ClipRect.Max.y), false);
    }

    dl->AddRectFilled(ImVec2(pillX, paintY), ImVec2(pillX + pillW, paintY + pillH),
                      Col::Alpha(t.color.accent, alpha), pillW * 0.5f);

    if (ends) {
        // A bit heavier than default. At this size the chevron is three pixels of stroke and
        // reads as a smudge otherwise.
        const float glyph = Px(13.f);
        DrawIconCentred(dl, Icon::ChevronUp, ImVec2(cx, railTop + endH * 0.5f), glyph,
                        Col::Alpha(t.color.accent, (alpha + 0.20f * upT) * upEnd), 1.15f);
        DrawIconCentred(dl, Icon::ChevronDown, ImVec2(cx, railBot - endH * 0.5f), glyph,
                        Col::Alpha(t.color.accent, (alpha + 0.20f * downT) * downEnd), 1.15f);
    }

    if (escapes) dl->PopClipRect();
}

namespace {

// 4px dots on an 18px pitch, the active one 6px. The dot matches the pill's width so paged
// and scrolled regions put the same accent in the lane. 18px is the tightest pitch where
// six dots don't read as a dotted line.
constexpr float kDotRef = 4.f;
constexpr float kDotActiveRef = 6.f;
constexpr float kDotPitchRef = 18.f;

}  // namespace

void SnapDots(const float* stops, int count, float outset) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (!w || !stops || count < 2) return;

    const float maxScroll = ImGui::GetScrollMaxY();
    if (maxScroll <= 0.f) return;

    const Theme& t = T();
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiID id = w->GetID("##snapdots");
    ImGuiStorage* store = ImGui::GetStateStorage();
    const float scroll = ImGui::GetScrollY();

    // OverlayScrollbar's lane, centred on the region.
    const ImRect inner = w->InnerRect;
    const float cx = inner.Max.x - Px(kBarPillRef) * 0.5f - Px(4.f) + std::max(outset, 0.f);
    const float laneHalf = Px(kBarGutterRef) * 0.5f;
    const float pitch = Px(kDotPitchRef);
    const float first = (inner.Min.y + inner.Max.y) * 0.5f - pitch * (count - 1) * 0.5f;
    const ImRect lane(ImVec2(cx - laneHalf, first - pitch * 0.5f),
                      ImVec2(cx + laneHalf, first + pitch * (count - 0.5f)));

    // Hit-tested by hand, as in OverlayScrollbar. An outset lane is outside this child.
    const bool sameRoot = g.HoveredWindow && g.HoveredWindow->RootWindow == w->RootWindow;
    const bool inLane = sameRoot && ImGui::IsMouseHoveringRect(lane.Min, lane.Max, false);

    int idx = ImClamp(store->GetInt(id, 0), 0, count - 1);

    // The eased position, kept at full precision as in OverlayScrollbar. Held as a value, not
    // a ref into storage. ImGuiStorage is sorted by key, so the writes below insert on the
    // first frame and would leave a ref pointing at a neighbour or freed memory.
    float pos = store->GetFloat(SubId(id, 1), scroll);

    // An outside scroll move snaps to the nearest stop. The wheel is armed a frame ahead, so
    // ImGui spends the first notch before this runs, and pulling it back would feel dead.
    if (scroll != ImMin(std::round(ImMax(pos, 0.f)), maxScroll)) {
        int nearest = 0;
        for (int i = 1; i < count; ++i)
            if (std::fabs(stops[i] - stops[0] - scroll) <
                std::fabs(stops[nearest] - stops[0] - scroll))
                nearest = i;
        idx = nearest;
        pos = scroll;
    }

    // Wheel taken off ImGui as in OverlayScrollbar, armed a frame ahead. Otherwise the page
    // would also free scroll by the notch.
    const bool wantWheel = inLane || WheelTargetWindow() == w;
    bool claimed = false;
    if (wantWheel) {
        if (g_wheelOwnerFrame != g.FrameCount) {
            g_wheelOwnerFrame = g.FrameCount;
            g_wheelOwner = id;
        }
        claimed = (g_wheelOwner == id);
    }
    const bool armed = store->GetInt(SubId(id, 2), -1) == g.FrameCount - 1;
    if (claimed) {
        ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, id);
        store->SetInt(SubId(id, 2), g.FrameCount);
    }
    // One stop per notch, whatever its size. A flick that skipped four pages would land
    // nowhere anyone aimed, and the dots jump further in one click.
    if (claimed && armed && !g.IO.KeyCtrl && g.IO.MouseWheel != 0.f)
        idx += g.IO.MouseWheel > 0.f ? -1 : 1;

    // A dot's target is the whole pitch around it, not the 6px it paints.
    int hot = -1;
    if (inLane && g.ActiveId == 0) {
        hot = ImClamp(static_cast<int>((g.IO.MousePos.y - first + pitch * 0.5f) / pitch), 0,
                      count - 1);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) idx = hot;
    }

    idx = ImClamp(idx, 0, count - 1);
    store->SetInt(id, idx);

    // Ease toward the stop.
    const float want = ImClamp(stops[idx] - stops[0], 0.f, maxScroll);
    if (t.motion.base <= 0.f) {
        pos = want;
    } else {
        pos += (want - pos) * (1.f - std::exp(-g.IO.DeltaTime / t.motion.base));
        if (std::fabs(want - pos) < 0.01f) pos = want;
    }
    store->SetFloat(SubId(id, 1), pos);
    if (w->ScrollTarget.y >= FLT_MAX && ImMin(std::round(ImMax(pos, 0.f)), maxScroll) != scroll)
        ImGui::SetScrollY(w, pos);

    ImDrawList* dl = w->DrawList;
    const bool escapes = outset > 0.f;
    if (escapes)
        dl->PushClipRect(w->ClipRect.Min, ImVec2(lane.Max.x + Px(1.f), w->ClipRect.Max.y), false);

    const float r = Px(kDotRef) * 0.5f;
    const float rOn = Px(kDotActiveRef) * 0.5f;
    for (int i = 0; i < count; ++i) {
        // Anim::To advances what it returns, so read this dot's id once for size and tone.
        const float on = Anim::To(SubId(id, static_cast<unsigned>(8 + i)), i == idx ? 1.f : 0.f,
                                  t.motion.fast);
        const float alpha =
            (i == idx ? 0.55f + 0.35f * on : (i == hot ? 0.55f : (inLane ? 0.42f : 0.28f)));
        dl->AddCircleFilled(ImVec2(cx, first + pitch * i), r + (rOn - r) * on,
                            Col::Alpha(t.color.accent, alpha), 0);
    }

    if (escapes) dl->PopClipRect();
}

int detail::ResetContainerStacks() {
    // Column clamps aren't restored here. Their rects belong to windows not begun yet, and
    // windows rebuild each frame. Dropping them stops a late PopColumnWidth writing stale
    // numbers into the current window.
    const int left = static_cast<int>(g_cardStack.size() + g_disclosureStack.size() +
                                      g_columnStack.size());
    g_cardStack.clear();
    g_disclosureStack.clear();
    g_columnStack.clear();
    return left;
}

}  // namespace xt::novus
