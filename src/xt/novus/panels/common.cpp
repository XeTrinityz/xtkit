#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "xt/novus/support.h"
#include "xt/novus/anim.h"
#include "xt/novus/panels/common.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus::panels {

bool Matches(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;

    // ASCII fold, and the needle is folded once. This runs over whole lists every frame, and
    // locale-aware std::tolower in the inner loop is not free.
    const auto fold = [](unsigned char c) {
        return static_cast<char>((c >= 'A' && c <= 'Z') ? c + 32 : c);
    };

    // The stack buffer covers any typed word. The heap string handles a long paste in full.
    char stack[64];
    std::string heap;
    char* folded = stack;
    if (needle.size() > sizeof(stack)) {
        heap.resize(needle.size());
        folded = heap.data();
    }
    for (size_t i = 0; i < needle.size(); ++i) {
        folded[i] = fold(static_cast<unsigned char>(needle[i]));
    }
    const std::string_view pattern(folded, needle.size());

    for (size_t i = 0; i + pattern.size() <= haystack.size(); ++i) {
        size_t j = 0;
        for (; j < pattern.size(); ++j) {
            if (fold(static_cast<unsigned char>(haystack[i + j])) != pattern[j]) break;
        }
        if (j == pattern.size()) return true;
    }
    return false;
}

void TabLabel(char* buf, size_t bufSize, const char* label, int count) {
    // Translate the name before the count is added, since no catalog has the combined string.
    const char* name = core::Tr(label);
    if (count > 0)
        std::snprintf(buf, bufSize, "%s \xC2\xB7 %d", name, count);
    else
        std::snprintf(buf, bufSize, "%s", name);
}

void PinColumnWidth(float width) {
    // Zero item spacing around the dummy so it costs no vertical room.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 0.f));
    ImGui::Dummy(ImVec2(width, 0.f));
    ImGui::PopStyleVar();
}

void CentredNote(const char* text) {
    // The draw primitives below don't translate, so do it here.
    text = core::Tr(text);

    const Theme& t = T();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    // Measured and drawn at the same lineFactor so the Dummy claims the right height.
    constexpr float kLine = 1.6f;
    WrappedTextCentred(dl, text, t.type.small, origin, width, t.color.inkMute, kLine);
    ImGui::Dummy(ImVec2(width, WrappedTextHeight(text, t.type.small, width, kLine)));
}

void CentredWait(const char* text) {
    const Theme& t = T();
    Spacer(t.space.lg);
    // Centred in the card's inner width, since the cursor is already inside the padding.
    const float radius = Px(9.f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x * 0.5f - radius);
    Spinner(radius);
    Spacer(t.space.sm);
    CentredNote(text);
    Spacer(t.space.lg);
}

bool CardNote(const char* text, float cardWidth, bool faint) {
    if (!text || !*text || cardWidth <= 0.f) return false;
    // Translate before measuring, or the slot is sized for the wrong text.
    text = core::Tr(text);
    const Theme& t = T();

    // A little extra width so float rounding doesn't ellipsise it. Capped at half the card so a long
    // name gives way to the title.
    const float textW = std::min(MeasureText(t.type.small, text).x + Px(2.f), cardWidth * 0.5f);
    if (!CardHeaderBegin(textW)) return false;

    // On the band's midline, with the title, tile and count chip.
    if (faint) FaintOnRow(text, textW);
    else MutedOnRow(text, textW);
    if (ImGui::IsItemHovered()) Tooltip(text);

    CardHeaderEnd();
    return true;
}

void BoxedEmptyState(IconRef icon, const char* title, const char* body, float height) {
    // `height` is a minimum. A notice that ends its card grows to fill it, see CardNoticeHeight.
    const float base = height > 0.f ? height : Px(180.f);
    const float h = CardNoticeHeight(base);
    // NoScrollWithMouse too, or the notice eats the wheel and the page stops scrolling.
    ImGui::BeginChild("##notice", ImVec2(-1.f, h), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    EmptyState(icon, title, body);
    ImGui::EndChild();
    // All of the growth can be given back, or the card would clip when it fits.
    CardFilled(h - base, h - base);
    NoteNoticeDrawn(h, base);
}

float BrowserListHeight(float rowH, size_t rows, float cardTop, float fixedHeight, float reserve,
                        float inList) {
    // Whole pixels, ceiled. BeginChild truncates its size while the rows land on the fractional sum,
    // and a box a sub-pixel short of its rows grows a tiny second scrollbar.
    // `inList` counts as content, since headings share the scroll region with the rows.
    const float content =
        ImCeil(std::max(rowH * 3.f, rowH * static_cast<float>(rows) + inList));
    const float natural = std::min(ImCeil(Px(280.f)), content);
    // Three rows is the floor. Below that the card has to clip instead.
    const float floorH = ImCeil(rowH * 3.f);
    const float slack = std::max(0.f, natural - floorH);

    if (fixedHeight <= 0.f) {
        // Report the slack anyway so the card knows next frame, once pinned, how much the list can give.
        CardFilled(0.f, slack);
        return natural;
    }

    // The card is clipping, so the list hands over its whole content and the card's scrollbar is
    // the only one.
    if (CardIsScrolling()) {
        CardFilled(content - natural, slack);
        return content;
    }

    // Two ItemSpacings come off, one after the list's EndChild and one after the card's pad, or the
    // list overfills its pin.
    const float room = (cardTop + fixedHeight) - ImGui::GetCursorScreenPos().y - CardPad() -
                       reserve - ImGui::GetStyle().ItemSpacing.y * 2.f;

    // Below the floor, report nothing left to give so the card clips next frame and takes over
    // scrolling. Otherwise the list keeps its own bar inside an overrunning card.
    // This is stable because the clip decision is sticky by more than this band. The floor is drawn
    // for the frame in between so the rows don't paint over the card below.
    if (room < floorH) {
        CardFilled(floorH - natural, 0.f);
        return floorH;
    }
    // The list shrinks as well as grows, so the card only clips when even the floor won't fit.
    // Ceiled like the rest, since `room` comes off the live cursor.
    const float h = ImCeil(std::max(floorH, std::min(room, content)));
    CardFilled(h - natural, slack);
    return h;
}

void CardGrid(const std::vector<CardCell>& cells, float columnWidth, float gap, int viewKey,
              float maxCardHeight, float split, bool single) {
    if (cells.empty()) return;

    const float rowContentW = columnWidth * 2.f;
    const float leftW = std::max(Px(160.f), rowContentW * std::clamp(split, 0.1f, 0.9f));
    const float rightW = std::max(Px(160.f), rowContentW - leftW);
    ImGuiStorage* store = ImGui::GetStateStorage();

    // A card taller than the page is capped to it and scrolls its own body. Less
    // the scroll tail, so a capped card can still be seen whole at the end of the
    // page's travel.
    const float cap =
        maxCardHeight > 0.f ? std::max(maxCardHeight - ScrollTail(), Px(kMinRowCapRef)) : 0.f;

    const ImVec2 start = ImGui::GetCursorPos();
    const float colX[2] = {start.x, start.x + leftW + gap};
    float colY[2] = {start.y, start.y};
    // A lone card spans the page, so it is the whole layout.
    const bool lone = single || (cells.size() == 1 && kLoneCardSpansRow);

    // Packed from last frame's heights. Height does not depend on the column,
    // so a card cannot flip back and forth between them.
    float packed[2] = {0.f, 0.f};

    for (size_t i = 0; i < cells.size(); ++i) {
        // Keyed by the card's place in this view. The *16 keeps the per-card
        // slots below from overlapping another card's or another view's.
        const int keyBase = (viewKey * 1009 + static_cast<int>(i) * 31) * 16;
        const ImGuiID key = ImGui::GetID(keyBase);
        // Last frame's height and the one before it, for the extrapolation.
        const ImGuiID prevKey = ImGui::GetID(keyBase + 2);
        // The height the card was pinned to last frame.
        const ImGuiID pinKey = ImGui::GetID(keyBase + 4);
        // What the card could give back, whether it clipped, whether it had two
        // scrollbars, and the tallest it measured while clipped. Kept by slot
        // because the card's own id moves with the layout. See CardPinHint.
        const ImGuiID absKey = ImGui::GetID(keyBase + 6);
        const ImGuiID clipKey = ImGui::GetID(keyBase + 8);
        const ImGuiID dblKey = ImGui::GetID(keyBase + 10);
        const ImGuiID peakKey = ImGui::GetID(keyBase + 12);

        const float own = store->GetFloat(key, 0.f);

        // Growth is led by a frame so the glass does not trail an opening
        // disclosure. A card that only filled its pin has not grown.
        const float pinned = store->GetFloat(pinKey, 0.f);
        float wanted = own;
        if (!(pinned > 0.f && own <= pinned + 1.f))
            wanted = own + std::max(0.f, own - store->GetFloat(prevKey, own));

        // Each card is pinned to its own height, which paints its glass from the
        // grid's cache instead of from an id that moves with the layout. The
        // first frame in a view measures naturally.
        const float fixed = own <= 0.f ? 0.f : (cap > 0.f ? std::min(wanted, cap) : wanted);

        const int col = lone ? 0 : (packed[1] < packed[0] ? 1 : 0);
        const float cellW = lone ? rowContentW + gap : (col == 0 ? leftW : rightW);
        packed[col] += (fixed > 0.f ? fixed : own) + gap;

        ImGui::SetCursorPos(ImVec2(colX[col], colY[col]));
        CardMeasureReset();
        CardPinHint(own, store->GetFloat(absKey, 0.f), store->GetBool(clipKey, false),
                    store->GetBool(dblKey, false), store->GetFloat(peakKey, 0.f));
        ImGui::BeginGroup();
        PinColumnWidth(cellW);
        cells[i](cellW, fixed);
        ImGui::EndGroup();
        store->SetFloat(absKey, CardAbsorb());
        store->SetBool(clipKey, CardDidClip());
        store->SetBool(dblKey, CardDidDoubleBar());
        store->SetFloat(peakKey, CardClipPeak());

        // `drawn` is what the card occupied, `content` what it wanted. The cache
        // keeps the second, without the gap an unfixed card appends, less what it
        // stretched and plus what it clipped away.
        const float drawn =
            std::max(0.f, ImGui::GetItemRectSize().y - (fixed > 0.f ? 0.f : CardGap()));
        const float content = std::max(0.f, drawn - CardStretch() + CardOverflow());

        // Last frame's height becomes the one before, in that order, or the
        // extrapolation always sees zero growth.
        store->SetFloat(prevKey, own);
        store->SetFloat(key, content);
        store->SetFloat(pinKey, fixed);

        // A fixed card can paint below its item rect, so the column clears both.
        colY[col] += std::max(drawn, fixed) + gap;
        if (lone) colY[1] = colY[0];
    }

    // A real item at the bottom of the taller column, since a cursor move alone
    // does not grow the page's scroll extent.
    ImGui::SetCursorPos(ImVec2(start.x, std::max(colY[0], colY[1]) - gap));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 0.f));
    ImGui::Dummy(ImVec2(leftW, 0.f));
    ImGui::PopStyleVar();

    ScrollFade();
    OverlayScrollbar(Px(kPageScrollOutsetRef));
}

}  // namespace xt::novus::panels
