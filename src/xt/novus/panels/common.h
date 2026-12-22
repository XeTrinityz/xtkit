#pragma once

// Shared page helpers. The id guard, substring match, column pin, browser list sizing and the
// card grid. Use these rather than copying them, the card grid especially.

#include <functional>
#include <string_view>
#include <vector>

#include <imgui.h>

#include "xt/novus/icons.h"

namespace xt::novus::panels {

// The two reasons a control is greyed out, worded as something the player can act on. The
// technical state belongs in the log.
inline constexpr const char* kNeedsGame =
    "The game has not finished loading yet - try again in a moment.";
inline constexpr const char* kNeedsLevel = "You need to be in a level for this.";

// "<label> · <n>", or the bare label when the count is zero, so real counts stand out.
void TabLabel(char* buf, size_t bufSize, const char* label, int count);

// PushID/PopID as a scope guard. Draw helpers return early, and a skipped PopID silently breaks
// some other widget's input.
struct IdScope {
    explicit IdScope(const char* id) { ImGui::PushID(id); }
    explicit IdScope(std::string_view id) { ImGui::PushID(id.data(), id.data() + id.size()); }
    explicit IdScope(int id) { ImGui::PushID(id); }
    ~IdScope() { ImGui::PopID(); }
    IdScope(const IdScope&) = delete;
    IdScope& operator=(const IdScope&) = delete;
};

// Case-insensitive substring. Not fuzzy on purpose, since fuzzy hits on short names are mostly noise.
[[nodiscard]] bool Matches(std::string_view haystack, std::string_view needle);

// Pins a column group to an exact width. A card claims no layout width, so a group of cards only
// measures as wide as its widest item and the next column can land on top of it.
void PinColumnWidth(float width);

// A wrapped muted note with each line centred, for under a centred mark like a spinner.
void CentredNote(const char* text);

// A centred spinner with a line under it, for a card that is waiting on something.
void CentredWait(const char* text);

// An EmptyState in its own box, so it doesn't claim the whole remaining region. `height` is a
// floor. A notice that ends its card grows to fill it anyway through CardNoticeHeight, so only
// pass one for an unpinned card or a notice with controls under it.
void BoxedEmptyState(IconRef icon, const char* title, const char* body, float height = 0.f);

// The card's subject as a note in its header band, like the folder a list shows. Call it from
// CardBegin's header slot. Returns false when the band can't take it, and the caller then draws
// it in the body instead.
// `faint` is for a placeholder like "(none)". The note ellipsises at half the card width and shows
// the full text on hover.
[[nodiscard]] bool CardNote(const char* text, float cardWidth, bool faint = false);


// How tall a browser list should be in a card of the given height. A pinned card spends its spare
// room on the list rather than leaving empty glass under it. The result stays between the natural
// height and the rows there are. The stretch is reported through CardFilled so no height cache
// feeds on it. Returns the natural height while the card is clipping, so only one scrollbar shows.
// `cardTop` is the card's origin. `reserve` is chrome drawn under the list in the card, and
// `inList` is chrome inside the scroll region like section headings. Mixing them up leaves a
// second scrollbar.
[[nodiscard]] float BrowserListHeight(float rowH, size_t rows, float cardTop, float fixedHeight,
                                      float reserve = 0.f, float inList = 0.f);

// The card grid. Cards pack into two columns, each going to the shorter one. Each cell gets its
// column width and the height to fill, which is 0 on its first frame and means measure naturally.
// `viewKey` keeps one view's stored heights apart from another's. A lone card spans both columns.
// `maxCardHeight` caps a card, usually at the page's visible height, and 0 means no cap.
inline constexpr bool kLoneCardSpansRow = true;

// The floor under the cap. A card can't fit a header, a row and a scrollbar in less.
inline constexpr float kMinRowCapRef = 220.f;

using CardCell = std::function<void(float width, float fixedHeight)>;

// `split` is the share of the width the left column takes. 0.5 is an even grid. `single` stacks every card in one
// column across the whole width, for a window too narrow for two.
void CardGrid(const std::vector<CardCell>& cells, float columnWidth, float gap, int viewKey,
              float maxCardHeight = 0.f, float split = 0.5f, bool single = false);

// The outset CardGrid gives the page scrollbar, centring it in the shell's right gutter.
inline constexpr float kPageScrollOutsetRef = 18.f;

// The outset a list inside a card gives OverlayScrollbar, putting the bar in the card's padding.
inline constexpr float kCardScrollOutsetRef = 16.f;

// Drops the feature block and sub-setting stacks and returns how many entries went. Only
// ResetFrameStacks in shell.cpp should call it.
namespace detail {
int ResetSectionStacks();
}  // namespace detail

}  // namespace xt::novus::panels
