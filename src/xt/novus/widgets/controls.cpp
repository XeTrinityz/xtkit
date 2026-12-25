// Buttons, toggles, sliders, segmented controls, dropdowns, text fields.
// Each one reserves a rect, runs behaviour, animates, then draws.
//
// The accent is only for the primary action, selection and focus. Tile colours
// mark identity, never state.
//
// Every distance is a theme token or Px(), since the theme rescales to the
// viewport each frame.

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <utility>

#include "xt/novus/support.h"
#include "xt/novus/anim.h"
#include "xt/novus/color.h"
#include "xt/novus/focus.h"
#include "xt/novus/icons.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus {

// Labels, descriptions, option names and placeholders are translated here, not
// at call sites. Ids always come from the raw label. See core/i18n.h.
using core::Tr;

// Shared by every inline control so they line up side by side.
float ControlHeight() {
    const Theme& t = T();
    return t.type.body + t.space.sm * 2.f + Px(4.f);
}

// The bare field height. Named so DropdownField and anything placed beside a
// field read the same number.
float FieldHeight() { return ControlHeight() * 0.92f; }

namespace {

// The row every settings control shares. Label on the left, control on the
// right, hover highlight across the whole row.
struct Row {
    ImRect bb;
    ImGuiID id;
    bool hovered = false;
    bool held = false;
    bool pressed = false;
    // The press came from Enter on the focus ring, not the pointer.
    bool keyed = false;
    float hoverT = 0.f;
    ImDrawList* dl = nullptr;
    float controlLeft = 0.f;   // x where the right-hand control starts
    float lively = 0.f;        // hovered, ringed or on
    // The help RowLabel puts under the label, already translated. See HelpedRowHeight.
    const char* help = nullptr;
};

// The help line's leading, used for both measuring and drawing.
constexpr float kDescLeading = 1.375f;

// The reason the row being drawn is locked, or null. See RowLockBegin.
const char* g_lockReason = nullptr;
bool g_lockCut = false;
// Where the locked row's control starts in the draw list, so only it is dimmed.
int g_lockDimFrom = -1;
// Whether the row drawn last has the focus ring. See RowFocused.
bool g_rowFocused = false;
// The picture the rows being drawn lead with, and whether its room is kept. See RowIconBegin.
IconRef g_rowIcon;
bool g_rowIconRoom = false;
// The help the rows being drawn put under their label, and whether the last one did. See
// RowHelpBegin.
const char* g_rowHelp = nullptr;
bool g_rowHelpShown = false;
// The button the rows being drawn end with, and whether one was pressed. See RowActionBegin.
IconRef g_rowAction;
const char* g_rowActionTip = nullptr;
bool g_rowActionPressed = false;
float g_rowActionSince = -1.f;
bool g_rowActionFailed = false;
bool g_rowActionBusy = false;
// Whether the next row is on. See RowLit.
bool g_rowLit = false;
// Whether the next row shares its line, and the least height it takes there. See RowPaired.
bool g_rowPaired = false;
float g_rowLeast = 0.f;
// How tall the last row is by itself. See RowNaturalHeight.
float g_rowNatural = 0.f;
// Whether the rows being drawn are off their default, and whether one's arrow was pressed. See
// RowResetBegin.
bool g_rowOff = false;
bool g_rowResetPressed = false;
// See RowKeysBegin.
std::vector<std::string> g_rowKeys;
std::vector<std::string> g_rowKeysWaiting;
bool g_rowKeysOffered = false;
bool g_rowKeysPressed = false;
// The row the pointer rested on, which keeps its faint keycap until the pointer leaves it.
ImGuiID g_rowRested = 0;
// The keycaps the pointer is on, in a row that is one control and has the press first.
struct {
    ImGuiID id = 0;
    ImRect box;
} g_keysPointed;
// What of the last row the pointer is on. See RowPartPointed.
RowPart g_rowPart = RowPart::Rest;
// See ButtonBusy and SliderTyped.
bool g_buttonBusy = false;
const char* g_sliderSeed = nullptr;
const std::function<std::optional<float>(std::string_view)>* g_sliderParse = nullptr;

// Behaviour for a control inside a decorative row, like a slider grab or a
// segment cell. The ItemAdd keeps the id alive. Without it ImGui clears the
// active item next frame, so a press works but a drag never does.
bool SubControl(const ImRect& bb, ImGuiID id, bool* hovered, bool* held,
                ImGuiButtonFlags flags = 0) {
    ImGui::ItemAdd(bb, id);
    return ImGui::ButtonBehavior(bb, id, hovered, held, flags);
}

constexpr float kKeycap = 20.f;
constexpr float kKeycapGap = 3.f;
constexpr float kKeycapTracking = 0.04f;

float KeycapWidth(const std::string& text) {
    return std::max(Px(kKeycap),
                    std::ceil(MeasureTracked(T().type.micro, text.c_str(), kKeycapTracking, false) + Px(10.f)));
}

const std::vector<std::string>& KeysShown() {
    return g_rowKeysWaiting.empty() ? g_rowKeys : g_rowKeysWaiting;
}

float KeysRoom() { return RowKeysRoom(KeysShown()); }

// A press on the keycaps of a row that is one control, which isn't the row's then. By where it
// started, like Toggle's caret.
bool KeysClaim(ImGuiID id) {
    if (g_keysPointed.id != id || !g_keysPointed.box.Contains(ImGui::GetIO().MouseClickedPos[0]))
        return false;
    g_rowKeysPressed = true;
    return true;
}

bool KeysOffered(ImGuiID id, bool hovered) {
    if (!hovered) {
        if (g_rowRested == id) g_rowRested = 0;
    } else if (!ImGui::IsAnyItemActive() &&
               ImGui::GetCurrentContext()->MouseStationaryTimer >= ImGui::GetStyle().HoverStationaryDelay) {
        g_rowRested = id;
    }
    return g_rowKeysOffered && (focus::Shown() ? g_rowFocused : g_rowRested == id);
}

struct KeysSpot {
    float x;        // where the name ends
    float cy;
    float faintX;   // where the faint keycap of a row with no keys goes, and what it has to stay clear of
    float faintEnd;
    float lively;
    bool hovered;
    bool whole;     // the row is one control, so its keycaps take their press through KeysClaim
    bool onAccent = false;
};

// The row's keycaps, or a faint one to set them with. That one takes no room, so it only shows
// where some is free.
void DrawRowKeys(ImDrawList* dl, ImGuiID id, const KeysSpot& at) {
    const Theme& t = T();
    const bool waiting = !g_rowKeysWaiting.empty();
    const std::vector<std::string>& keys = KeysShown();
    const bool faint = keys.empty();
    const float side = Px(kKeycap);
    const float left = std::round((faint ? at.faintX : at.x) + t.space.sm);
    const bool offered = KeysOffered(id, at.hovered) && (!faint || left + side <= at.faintEnd);
    const float showT =
        Ease::OutCubic(Anim::To(SubId(id, 15), !faint || offered ? 1.f : 0.f, t.motion.fast));
    if (faint && showT <= 0.01f) {
        if (g_keysPointed.id == id) g_keysPointed.id = 0;
        return;
    }

    const float width = faint ? side : KeysRoom() - t.space.sm;
    const float top = std::round(at.cy - side * 0.5f);
    const ImRect box(ImVec2(left, top), ImVec2(left + width, top + side));
    bool hovered = false, held = false;
    if (!waiting && (faint ? offered : g_rowKeysOffered)) {
        if (at.whole) {
            hovered = at.hovered && ImGui::IsMouseHoveringRect(box.Min, box.Max);
            if (hovered)
                g_keysPointed = {id, box};
            else if (g_keysPointed.id == id && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
                g_keysPointed.id = 0;
        } else if (SubControl(box, SubId(id, 16), &hovered, &held, ImGuiButtonFlags_MouseButtonLeft)) {
            g_rowKeysPressed = true;
        }
        if (hovered) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            g_rowPart = RowPart::Keys;
        }
    }
    const float hoverT = Ease::OutCubic(Anim::To(SubId(id, 17), hovered ? 1.f : 0.f, t.motion.fast));

    const float radius = Px(4.f);
    const float alpha = (g_lockReason ? 0.6f : 1.f) * (faint ? showT : 1.f);
    const ImU32 plate = at.onAccent ? t.color.onAccent : Col::White();
    if (faint) {
        dl->AddRect(box.Min, box.Max, Col::Alpha(plate, (at.onAccent ? 0.35f : 0.14f + 0.08f * hoverT) * alpha), radius, 0, 1.f);
        const ImU32 ink = at.onAccent ? Col::Alpha(plate, 0.6f + 0.4f * hoverT)
                                      : Col::Mix(t.color.inkFaint, t.color.ink, hoverT);
        DrawIconRef(dl, IconRef(Icon::Keyboard), box.GetCenter(), Px(12.f), Col::Alpha(ink, alpha));
        return;
    }

    const float breath = waiting && Anim::Enabled() ? 0.55f + 0.45f * Anim::Pulse(1.2f) : 1.f;
    const float lively = std::max(at.lively, hoverT);
    float x = left;
    for (const std::string& key : keys) {
        const ImVec2 min(x, top), max(x + KeycapWidth(key), top + side);
        ImU32 ink = Col::Mix(t.color.inkMute, t.color.ink, lively);
        if (waiting) {
            // Dark under the accent, or it's lost on a primary button.
            if (at.onAccent) dl->AddRectFilled(min, max, t.color.surface, radius);
            dl->AddRectFilled(min, max, Col::Alpha(t.color.accent, 0.12f * breath * alpha), radius);
            dl->AddRect(min, max, Col::Alpha(t.color.accent, 0.55f * breath * alpha), radius, 0, 1.f);
            ink = Col::Alpha(t.color.ink, breath);
        } else {
            dl->AddRectFilled(min, max, Col::Alpha(plate, (at.onAccent ? 0.10f : 0.06f) * alpha), radius);
            // A keycap's face stands over its bottom lip, so it reads as a key and not a tag.
            dl->AddRectFilled(min + ImVec2(1.f, 1.f), max - ImVec2(1.f, 1.f + Px(2.f)),
                              Col::Alpha(plate, 0.04f * alpha), Px(3.f));
            dl->AddRect(min, max, Col::Alpha(plate, (at.onAccent ? 0.35f : 0.14f + 0.08f * lively) * alpha), radius, 0, 1.f);
            if (at.onAccent) ink = plate;
        }
        const float textW = MeasureTracked(t.type.micro, key.c_str(), kKeycapTracking, false);
        DrawTracked(dl, t.type.micro,
                    ImVec2((min.x + max.x - textW) * 0.5f,
                           TextTopForCentre(t.type.micro, (min.y + max.y) * 0.5f, TextWeight::Semibold)),
                    Col::Alpha(ink, alpha), key.c_str(), kKeycapTracking, false);
        x = max.x + Px(kKeycapGap);
    }
}

// The picture is a little taller than the text it leads.
float RowIconSide(float size) { return std::round(size * 1.4f); }

// How wide an icon is at a size. A wide game picture takes up to half as much again.
float IconWidth(const IconRef& ref, float size) {
    return std::clamp(xt::ui::icons::Extent(ref.game, size).x, size, std::round(size * 1.5f));
}

// DrawIconRef, with a wide game picture shrunk to stay inside `width`.
void DrawIconWithin(ImDrawList* dl, const IconRef& ref, ImVec2 centre, float size, float width,
                    ImU32 col, float weight = 1.f) {
    if (ref.game && xt::ui::icons::Has(ref.game)) {
        xt::ui::icons::Draw(ref.game, centre, size, col, width, dl);
    } else {
        DrawIconRef(dl, ref, centre, size, col, weight);
    }
}

void MarkLockDim(ImDrawList* dl) {
    if (g_lockReason && g_lockDimFrom < 0) g_lockDimFrom = dl->VtxBuffer.Size;
}

// The lock and the reason, on the line a row's help would take.
void DrawLockLine(ImDrawList* dl, ImVec2 pos, float width) {
    const Theme& t = T();
    const float glyph = t.type.small;
    const float cy = pos.y + t.type.small * kDescLeading * 0.5f;
    DrawIconRef(dl, icons::Lock, ImVec2(pos.x + glyph * 0.5f, cy), glyph, t.color.inkMute);
    const float x = pos.x + glyph + t.space.xs;
    const float room = std::max(pos.x + width - x, 0.f);
    g_lockCut = MeasureText(t.type.small, Tr(g_lockReason)).x > room;
    DrawStringClipped(dl, t.type.small, ImVec2(x, TextTopForCentre(t.type.small, cy)),
                      t.color.inkMute, Tr(g_lockReason), room);
}

// The gap a stacked control claims below itself, less the ItemSpacing ImGui
// adds anyway, so every control stands one row gap off the next.
float RowGapExtra() { return std::max(T().space.md - ImGui::GetStyle().ItemSpacing.y, 0.f); }

// A locked row always has a help line, since that is where its reason goes.
float RowHeight(bool description) {
    const Theme& t = T();
    const float label = t.type.h2 * 1.4f;
    const float desc =
        (description || g_lockReason) ? t.space.xs + t.type.small * kDescLeading : 0.f;
    return t.space.md * 2.f + label + desc;
}

// The same row with its description wrapped instead of clipped. The end of a
// description is often where the caveats are, so it is worth the extra height.
// `textWidth` is the description column. The caller works it out before the row
// exists, since the height is needed to open it.
float RowHeightWrapped(const char* description, float textWidth) {
    const Theme& t = T();
    if (g_lockReason) return RowHeight(true);
    const float label = t.type.h2 * 1.4f;
    const float desc =
        description
            ? t.space.xs + WrappedTextHeight(description, t.type.small, textWidth, kDescLeading)
            : 0.f;
    return t.space.md * 2.f + label + desc;
}

// The height of a row whose label RowLabel draws, and in `help` what goes under that label.
// The help only shows when it takes two lines or fewer beside a control `controlWidth` wide.
// In a narrower column it would stand as a stack of syllables, so the row stays one line and
// the caller's tooltip has it.
float HelpedRowHeight(float controlWidth, const char*& help) {
    const Theme& t = T();
    help = nullptr;
    if (g_lockReason || !g_rowHelp) return RowHeight(false);

    const char* text = Tr(g_rowHelp);
    const float width = ImGui::GetContentRegionAvail().x - t.space.lg * 2.f - controlWidth -
                        t.space.sm - RowIconRoom(t.type.h2);
    if (width < Px(24.f)) return RowHeight(false);
    const float oneLine = WrappedTextHeight(text, t.type.small, FLT_MAX, kDescLeading);
    if (WrappedTextHeight(text, t.type.small, width, kDescLeading) > oneLine * 2.f + 0.5f)
        return RowHeight(false);

    help = text;
    g_rowHelpShown = true;
    return RowHeightWrapped(text, width);
}

// The room the button a row ends with takes, gap included. See RowActionBegin.
float RowActionRoom() { return g_rowAction.Empty() ? 0.f : FieldHeight() + T().space.sm; }

bool BeginRow(const char* label, float height, float controlWidth, Row& out,
              bool clickableRow) {
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    g_rowFocused = false;
    const bool lit = g_rowLit;
    const bool paired = g_rowPaired;
    const float natural = height;
    height = std::max(height, g_rowLeast);
    g_rowLit = false;
    g_rowPaired = false;
    g_rowLeast = 0.f;
    g_rowNatural = natural;
    g_rowPart = RowPart::Rest;
    if (w->SkipItems) return false;

    out.id = w->GetID(label);
    const ImVec2 size(ImGui::GetContentRegionAvail().x, height);
    out.bb = ImRect(w->DC.CursorPos, w->DC.CursorPos + size);

    // The gap is in the cursor advance, not the row rect. It is declared to the
    // card so the last row's gap doesn't add to the card's padding. See
    // NoteTrailingGap.
    ImGui::ItemSize(ImVec2(size.x, height + RowGapExtra()));
    NoteTrailingGap(t.space.md);
    // A switch beside another row leaves Left and Right to the ring, which moves between the two.
    g_rowFocused = focus::Item(out.id, out.bb.Min, out.bb.Max,
                               clickableRow && paired ? focus::Kind::Body : focus::Kind::Value);
    if (!ImGui::ItemAdd(out.bb, out.id)) return false;

    if (clickableRow) {
        // The row is the control, as in Toggle.
        out.pressed = ImGui::ButtonBehavior(out.bb, out.id, &out.hovered, &out.held);
        if (out.pressed && KeysClaim(out.id)) out.pressed = false;
        if (!out.pressed && focus::Pressed(out.id)) out.pressed = out.keyed = true;
    } else {
        // The row is decoration and must stay out of hit testing. ItemHoverable
        // would claim g.HoveredId, and then the control's own sub-id inside the
        // row could never be hovered or dragged. A plain rect test claims nothing.
        // SetNextItemAllowOverlap would also work but lags the wash a frame.
        const ImGuiContext& g = *ImGui::GetCurrentContext();
        out.hovered = g.HoveredWindow == w && ImGui::IsMouseHoveringRect(out.bb.Min, out.bb.Max);
    }

    // One that waits for its hotkey stays lit wherever the pointer goes.
    out.hoverT = Anim::To(SubId(out.id, 0), out.hovered || !g_rowKeysWaiting.empty() ? 1.f : 0.f, t.motion.fast);
    out.dl = w->DrawList;

    const float e = Ease::OutCubic(out.hoverT);
    const float litT = Ease::OutCubic(Anim::ToSnapFirst(SubId(out.id, 60), lit ? 1.f : 0.f, t.motion.base));
    out.lively = std::max({e, litT, g_rowFocused ? 1.f : 0.f});
    const float heldT = Anim::To(SubId(out.id, 61), out.held ? 1.f : 0.f, t.motion.fast);
    // One that's on is lit from its name towards its control.
    const ImU32 calm = Col::White(0.035f + e * 0.035f + heldT * (0.025f - 0.07f));
    const ImU32 left = Col::Mix(calm, Col::Alpha(t.color.accent, 0.10f + e * 0.04f), litT);
    const ImU32 right = Col::Mix(calm, Col::Alpha(t.color.accent, 0.045f + e * 0.03f), litT);
    const int first = out.dl->VtxBuffer.Size;
    out.dl->AddRectFilled(out.bb.Min, out.bb.Max, left, t.radius.md);
    if (litT > 0.f)
        GradientPaint(out.dl, first, out.bb.Min, ImVec2(out.bb.Max.x, out.bb.Min.y), left, right);
    out.dl->AddRect(out.bb.Min, out.bb.Max,
                    Col::Mix(Col::Mix(t.color.strokeSoft, Col::White(0.14f), e),
                             Col::Alpha(t.color.accent, 0.30f + e * 0.14f), litT),
                    t.radius.md, 0, 1.f);

    // A row stretched to the one beside it keeps what it holds together in its middle.
    const float slack = std::round((height - natural) * 0.5f);
    out.bb.Min.y += slack;
    out.bb.Max.y = out.bb.Min.y + natural;

    out.controlLeft = out.bb.Max.x - controlWidth - t.space.lg;
    return true;
}

// What the arrow after a row's name takes, gap included.
float ResetRoom() { return T().space.xs + Px(20.f); }

// The arrow that puts a row back to its default, right after a name that ends at `x`. True when
// it was pressed. Only there to press while `off`, so one that fades can't eat a click.
bool DrawReset(ImDrawList* dl, ImGuiID id, float x, float cy, bool off) {
    const Theme& t = T();
    const float showT = Ease::OutCubic(Anim::To(SubId(id, 12), off ? 1.f : 0.f, t.motion.fast));
    if (showT <= 0.01f) return false;
    const float half = Px(10.f);
    const ImVec2 c(x + t.space.xs + half, cy);
    const ImRect box(c - ImVec2(half, half), c + ImVec2(half, half));
    bool hovered = false, held = false, pressed = false;
    if (off) {
        pressed = SubControl(box, SubId(id, 13), &hovered, &held, ImGuiButtonFlags_MouseButtonLeft);
        if (hovered) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            g_rowPart = RowPart::Reset;
        }
    }
    const float hoverT =
        Ease::OutCubic(Anim::To(SubId(id, 14), hovered ? 1.f : 0.f, t.motion.fast));
    dl->AddRectFilled(box.Min, box.Max, Col::White(0.08f * hoverT), Px(6.f));
    DrawIconRef(dl, icons::Refresh, c, Px(13.f),
                Col::Alpha(Col::Mix(t.color.inkFaint, t.color.ink, hoverT), showT), 1.1f);
    return pressed;
}

// Draw a row label, clipped so it can never run underneath its own control.
// A locked row puts its label at the top with the lock line under it. `off` ends it with the
// arrow, and true comes back when that was pressed.
bool RowLabel(const Row& r, const char* label, bool off = false) {
    const Theme& t = T();
    const float left = r.bb.Min.x + t.space.lg;
    const float x = left + RowIconRoom(t.type.h2);
    const float limit = std::max(r.controlLeft - x - t.space.sm, Px(24.f));
    const float keysRoom = KeysRoom();
    const float resetRoom = off ? ResetRoom() : 0.f;
    const float nameLimit = std::max(limit - keysRoom - resetRoom, Px(24.f));
    const auto keys = [&](float end, float cy) {
        DrawRowKeys(r.dl, r.id, {end, cy, end + (g_lockReason ? 0.f : resetRoom), x + limit, r.lively, r.hovered, false});
    };

    // TrLabel cuts the "##id" suffix before the clip measures it.
    const std::string visible = TrLabel(label);

    if (g_lockReason) {
        const float top = r.bb.Min.y + t.space.md;
        const float used = DrawStringClipped(r.dl, t.type.h2, ImVec2(x, top), t.color.inkFaint,
                                             visible.c_str(), nameLimit, TextWeight::Medium);
        keys(x + used, top + t.type.h2 * 0.5f);
        DrawLockLine(r.dl, ImVec2(x, top + t.type.h2 * 1.4f + t.space.xs), limit);
        MarkLockDim(r.dl);
        DrawRowIcon(r.dl, ImVec2(left, r.bb.GetCenter().y), t.type.h2, t.color.inkFaint);
        return false;
    }

    const float cy = r.bb.GetCenter().y;
    const ImU32 ink = t.color.ink;
    DrawRowIcon(r.dl, ImVec2(left, cy), t.type.h2, ink);
    if (r.help) {
        // Top-aligned with the help under it, the way Toggle lays out its description.
        const float top = r.bb.Min.y + t.space.md;
        const float used = DrawStringClipped(r.dl, t.type.h2, ImVec2(x, top), ink,
                                             visible.c_str(), nameLimit, TextWeight::Medium);
        keys(x + used, top + t.type.h2 * 0.5f);
        WrappedText(r.dl, r.help, t.type.small, ImVec2(x, top + t.type.h2 * 1.4f + t.space.xs),
                    limit, t.color.inkFaint, TextWeight::Regular, kDescLeading);
        return DrawReset(r.dl, r.id, x + used + keysRoom, top + t.type.h2 * 0.5f, off);
    }
    const float used = DrawStringClipped(
        r.dl, t.type.h2, ImVec2(x, TextTopForCentre(t.type.h2, cy, TextWeight::Medium)), ink,
        visible.c_str(), nameLimit, TextWeight::Medium);
    keys(x + used, cy);
    return DrawReset(r.dl, r.id, x + used + keysRoom, cy, off);
}

// How long a press shows on what was pressed.
constexpr float kPressPulse = 0.7f;

void DrawPressPulse(ImDrawList* dl, ImVec2 min, ImVec2 max, float since, bool failed) {
    if (!(since >= 0.f) || since >= kPressPulse) return;
    const Theme& t = T();
    const float k = 1.f - Ease::OutCubic(since / kPressPulse);
    dl->AddRectFilled(min, max, Col::White(0.16f * k), t.radius.md);
    dl->AddRect(min, max, Col::Alpha(failed ? t.color.warn : t.color.accent, 0.9f * k), t.radius.md, 0,
                1.f + Px(0.6f));
}

// The lit line along a plate's top, inset from the corners.
void DrawLitEdge(ImDrawList* dl, ImVec2 min, ImVec2 max, float white) {
    const float inset = T().radius.md * 0.8f;
    if (max.x - min.x > inset * 2.f)
        dl->AddLine(ImVec2(min.x + inset, min.y + 1.f), ImVec2(max.x - inset, min.y + 1.f),
                    Col::White(white), 1.f);
}

// What the main action sits on, in a button and at the end of a row.
void DrawPrimaryPlate(ImDrawList* dl, ImVec2 min, ImVec2 max, float hoverT) {
    const Theme& t = T();
    GradientRect(dl, min, max, Col::Lighten(t.color.accent, hoverT * 0.12f),
                 Col::Lighten(t.color.accentDeep, hoverT * 0.12f), t.radius.md);
    DrawLitEdge(dl, min, max, 0.45f);
}

// What a plain button and a link sit on. Held it goes flat.
void DrawPlainPlate(ImDrawList* dl, ImVec2 min, ImVec2 max, float hoverT, float heldT) {
    const float radius = T().radius.md;
    const ImU32 held = Col::White(0.05f);
    GradientRect(dl, min, max, Col::Mix(Col::White(0.085f + 0.045f * hoverT), held, heldT),
                 Col::Mix(Col::White(0.045f + 0.03f * hoverT), held, heldT), radius);
    dl->AddRect(min, max, Col::White(0.10f + 0.06f * hoverT * (1.f - heldT)), radius, 0, 1.f);
    DrawLitEdge(dl, min, max, 0.09f * (1.f - heldT));
}

// The button a row ends with, centred on `cy`. Enter on the row presses it too, so the row
// must leave that key alone. Drawn after the label, so a locked row dims it with the control.
void DrawRowAction(const Row& r, float cy) {
    if (g_rowAction.Empty()) return;
    const Theme& t = T();
    const float side = FieldHeight();
    const ImRect bb(ImVec2(r.bb.Max.x - t.space.md - side, cy - side * 0.5f),
                    ImVec2(r.bb.Max.x - t.space.md, cy + side * 0.5f));

    bool hovered = false, held = false;
    const bool pressed = (SubControl(bb, SubId(r.id, 90), &hovered, &held) ||
                          (g_rowFocused && focus::Pressed(r.id))) &&
                         !g_rowActionBusy;
    g_rowActionPressed = g_rowActionPressed || pressed;

    // Filled like a primary button, since it's the one thing on the row that acts.
    const float hoverT =
        Ease::OutCubic(Anim::To(SubId(r.id, 91), hovered ? 1.f : 0.f, t.motion.fast));
    const ImVec2 inset(held ? Px(1.f) : 0.f, held ? Px(1.f) : 0.f);
    DrawPrimaryPlate(r.dl, bb.Min + inset, bb.Max - inset, hoverT);
    if (g_rowActionBusy)
        DrawSpinner(r.dl, bb.GetCenter(), side * 0.25f, t.color.onAccent);
    else
        DrawIconRef(r.dl, g_rowAction, bb.GetCenter(), side * 0.5f, t.color.onAccent, 1.1f);
    DrawPressPulse(r.dl, bb.Min, bb.Max, g_rowActionSince, g_rowActionFailed);

    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        g_rowPart = RowPart::Action;
        if (g_rowActionTip) Tooltip(g_rowActionTip);
    }
}

// Field chrome for Dropdown and TextField. A low white wash, not
// `well`, since near-black in a glass card reads as a hole. The border takes the
// accent with focus.
void DrawField(ImDrawList* dl, ImRect box, float focusT, float hoverT) {
    const Theme& t = T();
    dl->AddRectFilled(box.Min, box.Max, Col::White(0.04f + hoverT * 0.03f), t.radius.md);
    dl->AddRect(box.Min, box.Max,
                Col::Mix(Col::Mix(t.color.strokeSoft, Col::White(0.16f), hoverT),
                         Col::Alpha(t.color.accent, 0.85f), focusT),
                t.radius.md, 0, 1.f + focusT * Px(0.6f));
}

// The box a number sits in, at rest too, so it reads as something to click and type in.
void DrawValueBox(ImDrawList* dl, const ImRect& box, float hoverT, bool editing) {
    const Theme& t = T();
    dl->AddRectFilled(box.Min, box.Max,
                      editing ? Col::Alpha(t.color.accent, 0.10f) : Col::White(0.04f + 0.04f * hoverT),
                      t.radius.sm);
    dl->AddRect(box.Min, box.Max,
                editing ? Col::Alpha(t.color.accent, 0.85f)
                        : Col::Mix(t.color.strokeSoft, Col::White(0.18f), hoverT),
                t.radius.sm, 0, 1.f);
}

}  // namespace

void DrawPicked(ImDrawList* dl, ImVec2 min, ImVec2 max, float radius) {
    const Theme& t = T();
    dl->AddRectFilled(min, max, t.color.accentWash, radius);
    dl->AddRect(min, max, Col::Alpha(t.color.accent, 0.55f), radius, 0, 1.f);
}

// Button
namespace {

// Shared by Button and ButtonWidth so the two can't drift. `visible` is the
// label with its "##id" suffix already cut.
float ButtonLabelWidth(const char* visible) {
    return MeasureText(T().type.small, visible, nullptr, TextWeight::Semibold).x;
}

float ButtonGlyphWidth(bool hasIcon) { return hasIcon ? Px(16.f) + T().space.sm : 0.f; }

}  // namespace

float ButtonWidth(const char* label, ButtonStyle, bool hasIcon) {
    // TrLabel, not LabelEnd. Callers reserve space with this, so it has to
    // measure the translation Button draws.
    const std::string visible = TrLabel(label);
    return ButtonLabelWidth(visible.c_str()) +
           ButtonGlyphWidth(hasIcon) + Px(16.f) * 2.f;
}

bool Button(const char* label, ButtonStyle style, ImVec2 size, IconRef icon, const char* value) {
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    g_rowFocused = false;
    g_rowPart = RowPart::Rest;
    const bool busy = g_buttonBusy;
    g_buttonBusy = false;
    if (w->SkipItems) return false;

    // The id comes from the raw label. See TrLabel in widgets.h.
    const ImGuiID id = w->GetID(label);

    // Small type with 16px of side padding.
    const float labelSize = t.type.small;

    // Cut the "##id" suffix up front. The draw paths below run to the NUL and
    // take no end pointer.
    const std::string visible = TrLabel(label);
    const char* text = visible.c_str();

    // An icon with no label is laid out like an IconButton. No gap after the
    // glyph, or it sits off-centre, and the glyph is sized from the plate so it
    // matches IconButtons beside it.
    const bool labelled = !visible.empty();
    const float textW = labelled ? ButtonLabelWidth(text) : 0.f;

    const float labelGlyph = icon.Empty() ? 0.f : IconWidth(icon, Px(16.f));
    const float iconGap = (icon.Empty() || !labelled) ? 0.f : t.space.sm;

    // Zero width measures the label. Negative stretches, as in ImGui. -1 fills
    // the region and -N leaves N-1 behind.
    // Height first, so an icon-only button with no width comes out square.
    ImVec2 actual = size;
    if (actual.y <= 0.f) actual.y = ControlHeight();
    if (actual.x < 0.f)
        actual.x = std::max(ImGui::GetContentRegionAvail().x + actual.x + 1.f, Px(24.f));
    else if (actual.x == 0.f)
        actual.x = labelled ? textW + labelGlyph + iconGap + Px(16.f) * 2.f : actual.y;

    // From the shorter side, so a wide icon-only button keeps a glyph that fits.
    const float iconSize = icon.Empty() ? 0.f
                           : labelled   ? Px(16.f)
                                        : std::min(actual.x, actual.y) * 0.55f;
    const float iconW = labelled ? labelGlyph : iconSize;

    const ImRect bb(w->DC.CursorPos, w->DC.CursorPos + actual);
    ImGui::ItemSize(actual);
    g_rowFocused = focus::Item(id, bb.Min, bb.Max, focus::Kind::Body);
    if (!ImGui::ItemAdd(bb, id)) return false;

    bool hovered = false, held = false;
    const bool clicked = ImGui::ButtonBehavior(bb, id, &hovered, &held);
    const bool pressed = (clicked && !KeysClaim(id)) || focus::Pressed(id);

    const bool lit = hovered || !g_rowKeysWaiting.empty();
    const float hoverT = Ease::OutCubic(Anim::To(SubId(id, 0), lit ? 1.f : 0.f, t.motion.fast));
    const float pressT = Anim::To(SubId(id, 1), held ? 1.f : 0.f, t.motion.fast);

    ImDrawList* dl = w->DrawList;

    // Held presses inset slightly so the button feels physical.
    const float inset = pressT * Px(1.f);
    const ImVec2 min = bb.Min + ImVec2(inset, inset);
    const ImVec2 max = bb.Max - ImVec2(inset, inset);

    // Only Primary uses the accent, so the primary action stands out without
    // being bigger.
    ImU32 labelCol = 0;
    // A value is only read, so it's quieter than the name.
    ImU32 valueCol = t.color.inkMute;
    switch (style) {
        case ButtonStyle::Primary:
            DrawPrimaryPlate(dl, min, max, hoverT);
            // onAccent so a theme can change the accent and keep label contrast.
            labelCol = t.color.onAccent;
            valueCol = Col::Alpha(labelCol, 0.7f);
            break;
        case ButtonStyle::Danger:
            GradientRect(dl, min, max, Col::Alpha(t.color.danger, 0.15f + 0.09f * hoverT),
                         Col::Alpha(t.color.danger, 0.09f + 0.07f * hoverT), t.radius.md);
            dl->AddRect(min, max, Col::Alpha(t.color.danger, 0.34f + 0.16f * hoverT), t.radius.md, 0, 1.f);
            labelCol = Col::Mix(t.color.danger, Col::White(), 0.45f + 0.27f * hoverT);
            valueCol = Col::Alpha(labelCol, 0.7f);
            break;
        case ButtonStyle::Ghost:
            dl->AddRectFilled(min, max, Col::White(hoverT * 0.05f), t.radius.md);
            labelCol = Col::Mix(t.color.inkFaint, t.color.ink, hoverT);
            break;
        default:  // Secondary and Subtle
            DrawPlainPlate(dl, min, max, hoverT, pressT);
            labelCol = Col::Mix(t.color.inkMute, t.color.ink, 0.6f + 0.4f * hoverT);
            break;
    }

    // The keycaps sit at the right end, and everything else lays out in what's left.
    const float keysW = KeysRoom();
    const float inner = actual.x - keysW;

    // Clipped, since a stretched button in a grid can be narrower than its text.
    // Measured from `actual`, not `max.x - min.x`. Subtracting screen coordinates
    // loses a hair of float precision, and the corners are inset while held.
    // Either one can truncate a label that fits exactly.
    // The label comes first. A value only shows when both fit whole.
    const float valueNeeds =
        value && *value ? MeasureText(labelSize, value, nullptr, TextWeight::Medium).x : 0.f;
    const bool valued = valueNeeds > 0.f &&
                        textW + labelGlyph + iconGap + valueNeeds + t.space.md + Px(16.f) * 2.f <= inner;
    const float valueW = valued ? valueNeeds : 0.f;
    const float room = std::max(inner - Px(16.f) * 2.f - (valued ? valueW + t.space.md : 0.f), Px(8.f));
    const float drawTextW = std::min(textW, std::max(room - iconW - iconGap, 0.f));

    const float contentW = drawTextW + iconW + iconGap;
    float x = valued ? min.x + Px(16.f) : min.x + ((max.x - min.x) - keysW - contentW) * 0.5f;
    const float cy = (min.y + max.y) * 0.5f;

    if (!icon.Empty()) {
        DrawIconWithin(dl, icon, ImVec2(x + iconW * 0.5f, cy), iconSize, iconW, labelCol, 1.1f);
        x += iconW + iconGap;
    }

    // The spinner sits where a value would. A label that reaches it is cut there and not moved.
    float labelRoom = drawTextW;
    if (busy && labelled) {
        const float r = Px(7.f);
        const float left = max.x - keysW - Px(16.f) - r * 2.f;
        labelRoom = std::min(labelRoom, std::max(left - t.space.sm - x, 0.f));
        DrawSpinner(dl, ImVec2(left + r, cy), r, labelCol);
    }

    // Centred on the ink so it lines up with the icon. See TextTopForCentre.
    const float textTop = TextTopForCentre(labelSize, cy, TextWeight::Semibold);
    DrawStringClipped(dl, labelSize, ImVec2(x, textTop), labelCol, text, labelRoom, TextWeight::Semibold);
    if (valued && !busy) {
        DrawStringClipped(dl, labelSize,
                          ImVec2(max.x - keysW - Px(16.f) - valueW, TextTopForCentre(labelSize, cy, TextWeight::Medium)),
                          valueCol, value, valueW, TextWeight::Medium);
    }

    const float taken = valued && !busy ? Px(16.f) + valueW + t.space.sm
                        : busy          ? Px(16.f) + Px(14.f) + t.space.sm
                                        : t.space.md;
    const float faintX = max.x - taken - Px(kKeycap) - t.space.sm;
    // With no room left of there it ends before it starts, and isn't drawn.
    const bool faintFits = labelled && faintX >= x + labelRoom;
    DrawRowKeys(dl, id, {max.x - t.space.md - keysW, cy, faintX, faintFits ? max.x : min.x,
                         std::max(hoverT, g_rowFocused ? 1.f : 0.f), hovered, true, style == ButtonStyle::Primary});

    return pressed;
}

bool LinkButton(const char* label, const char* help, IconRef icon) {
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    g_rowFocused = false;
    g_rowPart = RowPart::Rest;
    if (w->SkipItems) return false;

    const ImGuiID id = w->GetID(label);
    const ImVec2 size(ImGui::GetContentRegionAvail().x, Px(54.f));
    const ImRect bb(w->DC.CursorPos, w->DC.CursorPos + size);
    ImGui::ItemSize(size);
    g_rowFocused = focus::Item(id, bb.Min, bb.Max, focus::Kind::Body);
    if (!ImGui::ItemAdd(bb, id)) return false;

    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held) || focus::Pressed(id);
    const float hoverT = Ease::OutCubic(Anim::To(SubId(id, 0), hovered ? 1.f : 0.f, t.motion.fast));
    const float pressT = Anim::To(SubId(id, 1), held ? 1.f : 0.f, t.motion.fast);
    const ImVec2 inset(pressT * Px(1.f), pressT * Px(1.f));

    ImDrawList* dl = w->DrawList;
    DrawPlainPlate(dl, bb.Min + inset, bb.Max - inset, hoverT, pressT);

    const float cy = bb.GetCenter().y;
    const float glyph = Px(18.f);
    const float arrow = Px(15.f);
    DrawIconRef(dl, icon, ImVec2(bb.Min.x + t.space.lg + glyph * 0.5f, cy), glyph,
                Col::Mix(t.color.inkMute, t.color.ink, hoverT));
    DrawIconRef(dl, IconRef(Icon::ArrowRight), ImVec2(bb.Max.x - t.space.lg - arrow * 0.5f, cy), arrow,
                Col::Mix(t.color.inkFaint, t.color.accent, hoverT), 1.1f);

    const float x = bb.Min.x + t.space.lg + glyph + t.space.md;
    const float room = std::max(bb.Max.x - t.space.lg - arrow - t.space.md - x, Px(24.f));
    const std::string visible = TrLabel(label);
    const bool helped = help && *help;
    const float labelY = helped ? cy - Px(9.5f) : cy;
    DrawStringClipped(dl, t.type.body, ImVec2(x, TextTopForCentre(t.type.body, labelY, TextWeight::Semibold)),
                      t.color.ink, visible.c_str(), room, TextWeight::Semibold);
    if (helped)
        DrawStringClipped(dl, t.type.small, ImVec2(x, TextTopForCentre(t.type.small, cy + Px(9.5f))),
                          t.color.inkFaint, Tr(help), room);
    return pressed;
}

namespace {

// A `tint` of 0 uses the normal hover ink. Anything else is drawn flat, as for
// CopyButton's tick.
bool IconButtonImpl(const char* id, IconRef icon, const char* tooltip, float size, ImU32 tint) {
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return false;

    const float side = size > 0.f ? size : ControlHeight();
    const ImGuiID gid = w->GetID(id);
    const ImRect bb(w->DC.CursorPos, w->DC.CursorPos + ImVec2(side, side));

    ImGui::ItemSize(ImVec2(side, side));
    focus::Item(gid, bb.Min, bb.Max, focus::Kind::Body);
    if (!ImGui::ItemAdd(bb, gid)) return false;

    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, gid, &hovered, &held) || focus::Pressed(gid);
    const float hoverT = Ease::OutCubic(Anim::To(SubId(gid, 0), hovered ? 1.f : 0.f, t.motion.fast));

    ImDrawList* dl = w->DrawList;
    if (hoverT > 0.01f) {
        dl->AddRectFilled(bb.Min, bb.Max, Col::White(hoverT * 0.06f), t.radius.md);
    }

    DrawIconRef(dl, icon, bb.GetCenter(), side * 0.55f,
                tint ? tint : Col::Mix(t.color.inkFaint, t.color.ink, hoverT));

    if (hovered && tooltip) Tooltip(tooltip);
    return pressed;
}

}  // namespace

bool IconButton(const char* id, IconRef icon, const char* tooltip, float size, ImU32 tint) {
    return IconButtonImpl(id, icon, tooltip, size, tint);
}

// Copy feedback. See widgets.h for why this is a latch rather than a widget.
namespace {

// Long enough to be seen, short enough to be gone before a second copy.
constexpr double kCopyFlashSeconds = 1.1;

ImGuiID gCopiedId = 0;
double gCopiedUntil = 0.0;

}  // namespace

void CopyFlash(ImGuiID id) {
    gCopiedId = id;
    gCopiedUntil = ImGui::GetTime() + kCopyFlashSeconds;
}

bool CopyFlashing(ImGuiID id) {
    if (id == 0 || id != gCopiedId) return false;
    // Released here rather than on a timer, so a control that stops drawing
    // mid-tick leaves nothing behind.
    if (ImGui::GetTime() >= gCopiedUntil) {
        gCopiedId = 0;
        return false;
    }
    return true;
}

bool CopyButton(const char* id, const char* text, const char* tooltip, float size) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (!w) return false;

    // The same id IconButtonImpl derives, so the tick belongs to this button.
    const ImGuiID gid = w->GetID(id);
    const bool done = CopyFlashing(gid);

    const bool pressed = IconButtonImpl(id, done ? icons::Success : icons::Copy,
                                        done ? "Copied" : tooltip, size,
                                        done ? T().color.ok : 0u);
    if (pressed && text) {
        ImGui::SetClipboardText(text);
        CopyFlash(gid);
    }
    return pressed;
}

// Toggle. The thumb overshoots on its way across. A linear slide reads as a
// round checkbox.
bool Toggle(const char* label, bool* value, const char* description, bool* expanded) {
    const Theme& t = T();

    // Translated up front because the row height depends on how the
    // translated text wraps.
    description = description && !g_lockReason ? Tr(description) : nullptr;

    const float trackH = Px(26.f);
    const float trackW = Px(46.f);

    // The disclosure caret sits between label and switch in its own square, so
    // it is easy to hit.
    const float chevW = expanded ? Px(20.f) : 0.f;
    const float chevGap = expanded ? t.space.sm : 0.f;
    const float controlW = trackW + chevW + chevGap;

    // Worked out before the row opens, since the height depends on the wrap.
    const float avail = ImGui::GetContentRegionAvail().x;
    const float iconRoom = RowIconRoom(t.type.h2);
    const float textLimit =
        std::max(avail - t.space.lg * 2.f - controlW - t.space.md - iconRoom, Px(24.f));

    const float height = RowHeightWrapped(description, textLimit);

    Row r;
    if (!BeginRow(label, height, controlW, r, /*clickableRow=*/true)) return false;

    // Both rects up front so the caret can claim its press before the row acts.
    const ImVec2 tp(r.bb.Max.x - trackW - t.space.lg, r.bb.GetCenter().y - trackH * 0.5f);
    const ImVec2 tmax = tp + ImVec2(trackW, trackH);
    const ImRect chev(ImVec2(tp.x - chevGap - chevW, r.bb.Min.y), ImVec2(tp.x - chevGap, r.bb.Max.y));

    // The row is the switch, so the caret claims a click by where the press
    // started. Testing the release point would let a small drag off the caret
    // flip the feature.
    bool changed = false;
    if (r.pressed) {
        if (expanded && !r.keyed && chev.Contains(ImGui::GetIO().MouseClickedPos[0])) {
            *expanded = !*expanded;
        } else {
            *value = !*value;
            changed = true;
        }
    }

    // Colours and thumb run two curves off one value so they stay in step.
    // SnapFirst so a switch shows its value on first draw instead of sliding in.
    // A Disclosure stops submitting rows while shut, so every reopen is a first draw.
    const float raw = Anim::ToSnapFirst(SubId(r.id, 1), *value ? 1.f : 0.f, t.motion.base);
    const float on = Ease::OutCubic(raw);
    const float slide = std::clamp(Ease::OutBack(raw, 1.10f), -0.15f, 1.15f);

    const std::string visible = TrLabel(label);
    const float labelX = r.bb.Min.x + t.space.lg + iconRoom;
    const bool twoLines = description || g_lockReason;
    const float labelY =
        twoLines ? r.bb.Min.y + t.space.md
                 : TextTopForCentre(t.type.h2, r.bb.GetCenter().y, TextWeight::Medium);
    const ImU32 ink = g_lockReason ? t.color.inkFaint
                                   : Col::Mix(t.color.inkMute, t.color.ink,
                                              std::max({on, r.hoverT, 0.55f}));

    // Only the description wraps. A label is a few words and is clipped.
    const float used = DrawStringClipped(r.dl, t.type.h2, ImVec2(labelX, labelY), ink,
                                         visible.c_str(), std::max(textLimit - KeysRoom(), Px(24.f)),
                                         TextWeight::Medium);
    DrawRowKeys(r.dl, r.id, {labelX + used, twoLines ? labelY + t.type.h2 * 0.5f : r.bb.GetCenter().y, labelX + used,
                             labelX + textLimit, r.lively, r.hovered, true});

    const ImVec2 descPos(labelX, labelY + t.type.h2 * 1.4f + t.space.xs);
    if (g_lockReason) {
        DrawLockLine(r.dl, descPos, textLimit);
    } else if (description) {
        WrappedText(r.dl, description, t.type.small, descPos, textLimit, t.color.inkFaint,
                    TextWeight::Regular, kDescLeading);
    }
    MarkLockDim(r.dl);
    DrawRowIcon(r.dl, ImVec2(labelX - iconRoom, r.bb.GetCenter().y), t.type.h2, ink);

    // The caret points down while shut and flips up as it opens. Stroked by hand
    // like Dropdown's, which is crisper than an atlas glyph at this size.
    if (expanded) {
        // SnapFirst for the same reason as the switch. Normal state timing, not
        // the block's open ramp, so every caret turns at the same speed.
        const float openT = Ease::OutCubic(
            Anim::ToSnapFirst(SubId(r.id, 2), *expanded ? 1.f : 0.f, t.motion.base));
        const bool over = r.hovered && ImGui::IsMouseHoveringRect(chev.Min, chev.Max);
        if (over) g_rowPart = RowPart::Caret;

        const ImVec2 cc = chev.GetCenter();
        const float a = chevW * 0.26f;
        const float dir = 1.f - 2.f * openT;
        r.dl->PathClear();
        r.dl->PathLineTo(ImVec2(cc.x - a, cc.y - a * 0.5f * dir));
        r.dl->PathLineTo(ImVec2(cc.x, cc.y + a * 0.55f * dir));
        r.dl->PathLineTo(ImVec2(cc.x + a, cc.y - a * 0.5f * dir));
        r.dl->PathStroke(Col::Mix(t.color.inkFaint, t.color.ink,
                                  std::max(over ? 1.f : 0.f, openT * 0.5f)),
                         0, Px(1.6f));
    }

    DrawSwitch(r.dl, tp, tmax, on, slide, r.hoverT);

    return changed;
}

bool DisclosureRow(const char* label, bool* open, const char* description, const char* value) {
    const Theme& t = T();

    description = description && *description && !g_lockReason ? Tr(description) : nullptr;
    value = value && *value ? Tr(value) : nullptr;

    const float chevW = Px(20.f);
    const float avail = ImGui::GetContentRegionAvail().x;
    const float iconRoom = RowIconRoom(t.type.h2);
    const std::string visible = TrLabel(label);

    // The value takes what the label leaves and never less than two fifths of the row, so a long
    // name and a long value both show where they start.
    const float room =
        std::max(avail - t.space.lg * 2.f - iconRoom - chevW - t.space.sm, Px(24.f));
    const float labelW = MeasureText(t.type.h2, visible.c_str(), nullptr, TextWeight::Medium).x;
    const float valueFull =
        value ? MeasureText(t.type.small, value, nullptr, TextWeight::Medium).x : 0.f;
    const float valueW = std::min(valueFull, std::max(room - labelW - t.space.md, room * 0.4f));
    const float valueRoom = valueW > 0.f ? valueW + t.space.md : 0.f;
    const float textLimit = std::max(room - valueRoom, Px(24.f));

    const float height = RowHeightWrapped(description, textLimit);

    Row r;
    if (!BeginRow(label, height, chevW + valueRoom, r, /*clickableRow=*/true)) return false;

    // Left shuts and Right opens from the focus ring, like a tree.
    const bool before = *open;
    if (r.pressed) *open = !*open;
    if (g_rowFocused) {
        if (const int step = focus::Step()) *open = step > 0;
    }

    const float openT =
        Ease::OutCubic(Anim::ToSnapFirst(SubId(r.id, 2), *open ? 1.f : 0.f, t.motion.base));
    const float cy = r.bb.GetCenter().y;
    const float labelX = r.bb.Min.x + t.space.lg + iconRoom;
    const bool twoLines = description || g_lockReason;
    const float labelY =
        twoLines ? r.bb.Min.y + t.space.md : TextTopForCentre(t.type.h2, cy, TextWeight::Medium);
    const ImU32 ink = g_lockReason ? t.color.inkFaint
                                   : Col::Mix(t.color.inkMute, t.color.ink,
                                              std::max({openT, r.hoverT, 0.55f}));

    DrawStringClipped(r.dl, t.type.h2, ImVec2(labelX, labelY), ink, visible.c_str(), textLimit,
                      TextWeight::Medium);
    const ImVec2 descPos(labelX, labelY + t.type.h2 * 1.4f + t.space.xs);
    if (g_lockReason) {
        DrawLockLine(r.dl, descPos, textLimit);
    } else if (description) {
        WrappedText(r.dl, description, t.type.small, descPos, textLimit, t.color.inkFaint,
                    TextWeight::Regular, kDescLeading);
    }
    MarkLockDim(r.dl);
    DrawRowIcon(r.dl, ImVec2(labelX - iconRoom, cy), t.type.h2, ink);

    const float chevLeft = r.bb.Max.x - t.space.lg - chevW;
    if (valueW > 0.f) {
        DrawStringClipped(r.dl, t.type.small,
                          ImVec2(chevLeft - t.space.sm - valueW,
                                 TextTopForCentre(t.type.small, cy, TextWeight::Medium)),
                          t.color.inkMute, value, valueW, TextWeight::Medium);
    }

    // The same caret as a toggle with options.
    const ImVec2 cc(chevLeft + chevW * 0.5f, cy);
    const float a = chevW * 0.26f;
    const float dir = 1.f - 2.f * openT;
    r.dl->PathClear();
    r.dl->PathLineTo(ImVec2(cc.x - a, cc.y - a * 0.5f * dir));
    r.dl->PathLineTo(ImVec2(cc.x, cc.y + a * 0.55f * dir));
    r.dl->PathLineTo(ImVec2(cc.x + a, cc.y - a * 0.5f * dir));
    r.dl->PathStroke(Col::Mix(t.color.inkFaint, t.color.ink, std::max(r.hoverT, openT * 0.5f)), 0,
                     Px(1.6f));

    return *open != before;
}

// The switch itself, shared by the settings row and the list-row switch.
// Off and on differ in surface, not just hue, so the state reads without seeing
// the accent colour.
void DrawSwitch(ImDrawList* dl, ImVec2 min, ImVec2 max, float on, float slide, float hover) {
    const Theme& t = T();
    const float trackW = max.x - min.x;
    const float trackH = max.y - min.y;
    if (trackW <= 0.f || trackH <= 0.f) return;

    {
        const ImU32 off = Col::White(0.08f + 0.05f * hover);
        const ImU32 from = Col::Mix(off, Col::Lighten(t.color.accent, 0.12f * hover), on);
        const ImU32 to = Col::Mix(off, Col::Lighten(t.color.accentDeep, 0.12f * hover), on);
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(min, max, from, trackH * 0.5f);
        GradientPaint(dl, first, min, max, from, to);
    }
    dl->AddRect(min, max,
                Col::Mix(Col::White(0.12f + 0.08f * hover), Col::Alpha(t.color.accent, 0.55f), on),
                trackH * 0.5f, 0, 1.f);

    // Padding scales with the track so a small switch keeps its proportions.
    const float pad = std::max(Px(2.f), trackH * 0.115f);
    const float knobR = (trackH - pad * 2.f) * 0.5f;
    const float knobX = min.x + pad + knobR + slide * (trackW - trackH);
    const ImVec2 knob(knobX, min.y + trackH * 0.5f);

    dl->AddCircleFilled(ImVec2(knob.x, knob.y + Px(2.f)), knobR, Col::Alpha(t.color.shade, 0.55f));
    dl->AddCircleFilled(knob, knobR,
                        Col::Mix(Col::Lighten(t.color.inkMute, 0.55f * hover), Col::White(), on));
}

// Sliders
namespace {

// Whether the slider submitted last is being dragged right now. See SliderHeld
// in widgets.h.
bool g_sliderHeld = false;

// Typed numeric entry. Click the readout to type an exact value, since a track
// only has as many stops as it has pixels. One slot, because only one field can
// have keyboard focus.
ImGuiID g_editId = 0;
char g_editBuf[32] = {};
char g_editSeed[32] = {};   // what the field opened with, so leaving it untouched changes nothing
bool g_editFocus = false;   // the field wants focus on the frame it opens

bool NumberEditing(ImGuiID id) { return g_editId != 0 && g_editId == id; }

// Opens the field over `id`, seeded with the number. Never with `minText`
// ("Off"), which the user would have to clear and which doesn't parse.
void OpenNumberEdit(ImGuiID id, float value, bool integral, const char* fmt) {
    g_editId = id;
    g_editFocus = true;
    if (integral)
        std::snprintf(g_editBuf, sizeof(g_editBuf), "%d", static_cast<int>(value));
    else
        std::snprintf(g_editBuf, sizeof(g_editBuf), (fmt && *fmt) ? fmt : "%.2f", value);
    std::memcpy(g_editSeed, g_editBuf, sizeof(g_editSeed));
}

// The open field, drawn in place of the readout. Returns true on the frame a
// typed value lands in `*value`.
// Enter or a click elsewhere commits. Escape makes ImGui restore the buffer, so
// the commit re-parses the old text and reports no change.
// InputText gives IME, selection, clipboard and undo. Its frame is hidden and
// our own field drawn under it, as in FieldCore.
bool DrawNumberEdit(ImGuiID id, const ImRect& box, float* value, float lo, float hi,
                    bool integral, float size, float align,
                    const std::function<std::optional<float>(std::string_view)>* parse = nullptr) {
    const bool parsed = parse && *parse;
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();

    DrawValueBox(w->DrawList, box, 1.f, true);

    // Aligned like the readout it replaces (0.5 centred, 1 right) so the number
    // doesn't jump when clicked. InputText has no alignment, so it is done with
    // left padding solved from the text each frame.
    // Measured with the SemiBold font that draws it. Fonts::At defaults to Regular.
    ImFont* font = render::Fonts::At(size, render::Weight::SemiBold);
    const float px = FontPixels(size);
    const float textW = font ? font->CalcTextSizeA(px, FLT_MAX, 0.f, g_editBuf).x
                             : MeasureText(size, g_editBuf, nullptr, TextWeight::Semibold).x;

    // Inset on both ends. It also leaves room for the caret, or InputText would
    // scroll the text sideways to keep it visible.
    const float inset = t.space.sm;
    const float padX =
        std::max(inset + (box.GetWidth() - inset * 2.f - textW) * align, t.space.xs);

    // Same half-leading conversion as FieldCore. ImGui pads from its
    // ascent-descent box and TextTopForCentre works in ems.
    const float halfLeading = (FontPixels(size) - size) * 0.5f;
    const float padY =
        std::max(TextTopForCentre(size, box.GetCenter().y) - halfLeading - box.Min.y, 0.f);

    ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, 0);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, 0);
    ImGui::PushStyleColor(ImGuiCol_Text, t.color.ink);
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, Col::Alpha(t.color.accent, 0.35f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padX, padY));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
    ImGui::PushFont(font, px);

    // Placed inside a row that already reserved its space, so the cursor is put
    // back afterwards.
    const ImVec2 savedCursor = w->DC.CursorPos;
    ImGui::SetCursorScreenPos(box.Min);

    const bool justOpened = g_editFocus;
    if (g_editFocus) {
        ImGui::SetKeyboardFocusHere();
        g_editFocus = false;
    }

    ImGui::PushOverrideID(id);
    ImGui::SetNextItemWidth(box.GetWidth());
    // A value with its own reader can be typed as the row shows it, like 14:30.
    const bool submit = ImGui::InputText("##number", g_editBuf, sizeof(g_editBuf),
                                         ImGuiInputTextFlags_EnterReturnsTrue |
                                             ImGuiInputTextFlags_AutoSelectAll |
                                             (parsed ? 0 : ImGuiInputTextFlags_CharsDecimal));

    // `!active` catches a field that lost focus without a visible deactivation,
    // like scrolling out of view. Otherwise it would stay stuck in edit mode.
    const bool active = ImGui::GetActiveID() == ImGui::GetItemID();
    const bool done = submit || ImGui::IsItemDeactivated() || (!justOpened && !active);
    ImGui::PopID();

    w->DC.CursorPos = savedCursor;
    ImGui::PopFont();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);

    if (!done) return false;
    g_editId = 0;
    // The seed is rounded for reading, so parsing it back could move the value by itself.
    if (std::strcmp(g_editBuf, g_editSeed) == 0) return false;

    float typed = 0.f;
    if (parsed) {
        const std::optional<float> read = (*parse)(g_editBuf);
        if (!read) return false;
        typed = *read;
    } else {
        char* end = nullptr;
        typed = std::strtof(g_editBuf, &end);
        if (end == g_editBuf) return false;   // not a number, leave the value alone
    }

    float next = std::clamp(typed, lo, hi);
    if (integral) next = std::round(next);
    if (next == *value) return false;
    *value = next;
    return true;
}

// The most a slider's knob hangs past either end of its track.
float KnobRoom() { return Px(8.5f); }

// A slider's track and knob from `tp`, dragged and drawn, in a row or line `bb` high. Returns true
// when the pointer moved the value.
bool SliderTrack(ImDrawList* dl, ImGuiID id, ImVec2 tp, float trackW, const ImRect& bb, float* value,
                 float lo, float hi, bool integral, float step, const float* def) {
    const Theme& t = T();
    // The grab rect is the full row height. The track alone is too thin to hit.
    const ImRect grab(ImVec2(tp.x - KnobRoom(), bb.Min.y), ImVec2(tp.x + trackW + KnobRoom(), bb.Max.y));

    bool hovered = false, held = false;
    SubControl(grab, SubId(id, 3), &hovered, &held, ImGuiButtonFlags_MouseButtonLeft);

    // For callers that shouldn't act on every value mid-drag. See SliderHeld.
    g_sliderHeld = held;

    bool changed = false;
    // Where the pointer has the knob while it's dragged. The value snaps to its steps but the knob doesn't, so it
    // follows the hand smoothly.
    float dragged = -1.f;
    if (held && hi > lo) {
        const float mx = ImGui::GetIO().MousePos.x;
        float t01 = std::clamp((mx - tp.x) / trackW, 0.f, 1.f);
        dragged = t01;
        float next = lo + t01 * (hi - lo);
        if (integral) next = std::round(next);
        // Snapped here, so the readout never shows a value between steps while it's dragged.
        if (step > 0.f) next = std::clamp(lo + std::round((next - lo) / step) * step, lo, hi);
        if (next != *value) {
            *value = next;
            changed = true;
        }
    }

    // Let go, the knob glides onto the step the value took. A click or a key eases there too.
    const float valueT01 = (hi > lo) ? std::clamp((*value - lo) / (hi - lo), 0.f, 1.f) : 0.f;
    const ImGuiID glide = SubId(id, 31);
    float t01 = Anim::To(glide, dragged >= 0.f ? dragged : valueT01, dragged >= 0.f ? 0.f : t.motion.fast);
    if (dragged >= 0.f) t01 = dragged;
    const float hoverT =
        Ease::OutCubic(Anim::To(SubId(id, 4), (hovered || held) ? 1.f : 0.f, t.motion.fast));

    // The knob grows on hover rather than changing colour. Size reads better at
    // a glance.
    const float thick = Px(6.f);
    dl->AddRectFilled(ImVec2(tp.x, tp.y - thick * 0.5f), ImVec2(tp.x + trackW, tp.y + thick * 0.5f),
                      Col::White(0.09f), thick * 0.5f);

    if (t01 > 0.001f) {
        // The gradient spans the whole track and the fill reveals it, so the
        // colour at the knob shows where in the range it is.
        const ImVec2 fmin(tp.x, tp.y - thick * 0.5f);
        const ImVec2 fmax(tp.x + trackW * t01, tp.y + thick * 0.5f);
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(fmin, fmax, t.color.accent, thick * 0.5f);
        GradientPaint(dl, first, fmin, ImVec2(tp.x + trackW, fmin.y), t.color.accent,
                      t.color.accentDeep);
    }

    // A tick at the default over the filled part too, so it is easy to find again.
    if (def && hi > lo) {
        const float d01 = std::clamp((*def - lo) / (hi - lo), 0.f, 1.f);
        const float dx = std::round(tp.x + trackW * d01);
        const float half = Px(6.f);
        dl->AddRectFilled(ImVec2(dx - Px(1.f), tp.y - half), ImVec2(dx + Px(1.f), tp.y + half),
                          Col::Alpha(t.color.ink, 0.62f), Px(1.f));
    }

    const ImVec2 knob(tp.x + trackW * t01, tp.y);
    const float knobR = Px(7.5f) + (KnobRoom() - Px(7.5f)) * hoverT;
    const float heldT = Anim::To(SubId(id, 32), held ? 1.f : 0.f, t.motion.fast);
    if (heldT > 0.01f)
        dl->AddCircleFilled(knob, knobR + Px(5.f) * heldT, Col::Alpha(t.color.accent, 0.24f * heldT));
    dl->AddCircleFilled(ImVec2(knob.x, knob.y + Px(2.f)), knobR, Col::Alpha(t.color.shade, 0.55f));
    dl->AddCircleFilled(knob, knobR, Col::White());

    return changed;
}

bool SliderCore(const char* label, float* value, float lo, float hi, const char* fmt,
                bool integral, const char* minText, const float* def,
                float step = 0.f) {
    const Theme& t = T();

    // Cleared up front so a culled row doesn't report the previous slider's state.
    g_sliderHeld = false;
    const char* const typedSeed = g_sliderSeed;
    const auto* const typedParse = g_sliderParse;
    g_sliderSeed = nullptr;
    g_sliderParse = nullptr;

    minText = minText ? Tr(minText) : nullptr;

    // The epsilon is relative to the range, since a value loaded from JSON may only be close to
    // `lo` or to its default.
    const float slack = integral ? 0.5f : std::max((hi - lo) * 5e-4f, 1e-6f);
    // At the bottom of the range the readout can be a word instead of a number.
    const auto written = [&] {
        char buf[64];
        if (minText && *minText && *value <= lo + slack) {
            std::snprintf(buf, sizeof(buf), "%s", minText);
        } else if (integral) {
            // An integer format carries its unit too: "%d ms", "%d bytes".
            std::snprintf(buf, sizeof(buf), fmt ? fmt : "%d", static_cast<int>(*value));
        } else {
            std::snprintf(buf, sizeof(buf), fmt ? fmt : "%.2f", *value);
        }
        return std::string(buf);
    };

    // The box is as wide for every value that fits it, so tracks line up down a card. A longer one
    // grows it, and it doesn't shrink again mid-drag, or the track would move under the pointer.
    static ImGuiID draggedId = 0;
    static float draggedW = 0.f;
    const ImGuiID id = ImGui::GetCurrentWindow()->GetID(label);
    float valueW = std::max(Px(64.f), std::ceil(MeasureText(t.type.small, written().c_str(), nullptr,
                                                            TextWeight::Semibold).x) + t.space.sm * 2.f);
    if (ImGui::GetActiveID() == SubId(id, 3)) {
        if (draggedId == id) valueW = std::max(valueW, draggedW);
        draggedId = id;
        draggedW = valueW;
    } else if (draggedId == id) {
        draggedId = 0;
    }

    // Room between track and box for the knob, which hangs half past the track's end.
    const float knobLane = Px(18.f);

    // From the row's width, so sliders in a card line up whatever their label.
    const float lanes = t.space.lg * 2.f + t.space.md + knobLane + valueW;
    float trackW = std::clamp((ImGui::GetContentRegionAvail().x - lanes) * 0.40f, Px(96.f), Px(200.f));

    // BeginRow keeps lg on the right of a control and the box ends md short of the row.
    const float beside = knobLane + valueW - (t.space.lg - t.space.md);
    // One with a hotkey gives its name and keycaps the room they need. The arrow's room is kept even
    // on the default, or the track would move under the pointer as a drag leaves it.
    if (!g_rowKeys.empty()) {
        const float name = MeasureText(t.type.h2, TrLabel(label).c_str(), nullptr, TextWeight::Medium).x;
        const float room = ImGui::GetContentRegionAvail().x - t.space.lg * 2.f - t.space.sm - Px(1.f) - beside -
                           RowIconRoom(t.type.h2) - name - RowKeysRoom(g_rowKeys) - (def ? ResetRoom() : 0.f);
        trackW = std::max(std::min(trackW, room), Px(96.f));
    }
    const char* help = nullptr;
    float height = HelpedRowHeight(trackW + beside, help);
    // In a narrow row the track gives way before the help does.
    if (g_rowHelp && !g_lockReason && !help) {
        const char* kept = nullptr;
        const float shorter = HelpedRowHeight(Px(64.f) + beside, kept);
        if (kept) {
            trackW = Px(64.f);
            help = kept;
            height = shorter;
        }
    }

    Row r;
    if (!BeginRow(label, height, trackW + beside, r, /*clickableRow=*/false)) return false;
    r.help = help;

    const ImVec2 tp(r.controlLeft, r.bb.GetCenter().y);

    // The readout is a button that opens a typed field. It doesn't overlap
    // the track's grab, so the two never fight over the pointer.
    const ImRect valueBox(
        ImVec2(r.bb.Max.x - t.space.md - valueW, r.bb.GetCenter().y - Px(13.f)),
        ImVec2(r.bb.Max.x - t.space.md, r.bb.GetCenter().y + Px(13.f)));

    const bool editing = NumberEditing(r.id);
    bool vHover = false, vHeld = false;
    if (!editing) {
        // Enter on the ringed row types the value too. The seed is the bare number, since the
        // readout's own text can be a name or carry a unit, and neither parses back.
        const bool keyed = g_rowFocused && focus::Pressed(r.id);
        if (SubControl(valueBox, SubId(r.id, 20), &vHover, &vHeld,
                       ImGuiButtonFlags_MouseButtonLeft) || keyed) {
            OpenNumberEdit(r.id, *value, integral, "%g");
            if (typedParse && *typedParse && typedSeed && *typedSeed) {
                std::snprintf(g_editBuf, sizeof(g_editBuf), "%s", typedSeed);
                std::memcpy(g_editSeed, g_editBuf, sizeof(g_editSeed));
            }
        }
        if (vHover) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
            g_rowPart = RowPart::Value;
        }
    }

    const float vHoverT = Ease::OutCubic(
        Anim::To(SubId(r.id, 21), (vHover || editing) ? 1.f : 0.f, t.motion.fast));
    const auto offDefault = [&] { return def && std::fabs(*value - *def) > slack; };
    bool changed = RowLabel(r, label, offDefault());
    if (changed) *value = *def;

    changed |= SliderTrack(r.dl, r.id, tp, trackW, r.bb, value, lo, hi, integral, step, def);

    if (editing) {
        changed |= DrawNumberEdit(r.id, valueBox, value, lo, hi, integral, t.type.small, 0.5f, typedParse);
    } else {
        DrawValueBox(r.dl, valueBox, vHoverT, false);
        const std::string shown = written();
        // In the accent off the default, so what was changed shows down a card.
        const ImVec2 vs = MeasureText(t.type.small, shown.c_str(), nullptr, TextWeight::Semibold);
        DrawString(r.dl, t.type.small,
                   ImVec2(valueBox.GetCenter().x - vs.x * 0.5f,
                          TextTopForCentre(t.type.small, tp.y, TextWeight::Semibold)),
                   offDefault() ? t.color.accent : t.color.ink, shown.c_str(), nullptr,
                   TextWeight::Semibold);
    }

    return changed;
}

}  // namespace

float SettingRowGap() { return T().space.md; }

void RowLit(bool on) { g_rowLit = on; }

void RowPaired(float least) {
    g_rowPaired = true;
    g_rowLeast = least;
}

float RowNaturalHeight() { return g_rowNatural; }

void RowResetBegin(bool off) {
    g_rowOff = off;
    g_rowResetPressed = false;
}

bool RowResetEnd() {
    g_rowOff = false;
    return g_rowResetPressed;
}

void RowLockBegin(const char* reason) {
    g_lockReason = reason && *reason ? reason : nullptr;
    g_lockDimFrom = -1;
    g_lockCut = false;
}

bool RowLockCut() { return g_lockCut; }

void RowLockEnd() {
    if (g_lockDimFrom >= 0) DimEnd(g_lockDimFrom, 0.45f);
    g_lockReason = nullptr;
    g_lockDimFrom = -1;
}

void RowKeysBegin(std::vector<std::string> keys, bool offered, std::vector<std::string> waiting) {
    g_rowKeys = std::move(keys);
    g_rowKeysWaiting = std::move(waiting);
    g_rowKeysOffered = offered;
    g_rowKeysPressed = false;
}

bool RowKeysEnd() {
    g_rowKeys.clear();
    g_rowKeysWaiting.clear();
    g_rowKeysOffered = false;
    return std::exchange(g_rowKeysPressed, false);
}

float RowKeysRoom(const std::vector<std::string>& keys) {
    if (keys.empty()) return 0.f;
    float width = T().space.sm + Px(kKeycapGap) * static_cast<float>(keys.size() - 1);
    for (const std::string& key : keys) width += KeycapWidth(key);
    return width;
}

void RowIconBegin(IconRef icon, bool keepRoom) {
    g_rowIcon = icon;
    g_rowIconRoom = keepRoom || !icon.Empty();
}

void RowIconEnd() {
    g_rowIcon = {};
    g_rowIconRoom = false;
}

float RowIconRoom(float size) {
    return g_rowIconRoom ? RowIconSide(size) + T().space.sm : 0.f;
}

void DrawRowIcon(ImDrawList* dl, ImVec2 pos, float size, ImU32 col) {
    const float side = RowIconSide(size);
    // A coloured picture only takes the tint's alpha, so a locked label's faint ink would leave
    // it bright. A locked row's picture is drawn lit instead and fades with the row's control.
    if (g_lockReason) {
        MarkLockDim(dl);
        col = T().color.ink;
    }
    DrawIconWithin(dl, g_rowIcon, ImVec2(pos.x + side * 0.5f, pos.y), side, side, col);
}

void RowHelpBegin(const char* help) {
    g_rowHelp = help && *help ? help : nullptr;
    g_rowHelpShown = false;
}

bool RowHelpEnd() {
    g_rowHelp = nullptr;
    return g_rowHelpShown;
}

void RowActionBegin(IconRef icon, const char* tooltip, float since, bool failed, bool busy) {
    g_rowAction = icon;
    g_rowActionTip = tooltip;
    g_rowActionSince = since;
    g_rowActionFailed = failed;
    g_rowActionBusy = busy;
    g_rowActionPressed = false;
}

void ButtonBusy() { g_buttonBusy = true; }

void SliderTyped(const char* seed, const std::function<std::optional<float>(std::string_view)>* parse) {
    g_sliderSeed = seed;
    g_sliderParse = parse;
}

void PressPulse(float since, bool failed) {
    DrawPressPulse(ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), since, failed);
}

bool RowActionEnd() {
    g_rowAction = {};
    g_rowActionTip = nullptr;
    return g_rowActionPressed;
}

bool SliderHeld() { return g_sliderHeld; }

RowPart RowPartPointed() { return g_rowPart; }

bool RowFocused() { return g_rowFocused; }

bool RowPointed(ImVec2 min, ImVec2 max) {
    if (focus::Shown()) return g_rowFocused;
    // A held button is still the one being used, even when the pointer slides off it.
    const ImGuiContext& g = *GImGui;
    if (g.ActiveId != 0 && g.IO.MouseDown[0])
        return g.ActiveIdWindow == g.CurrentWindow && ImRect(min, max).Contains(g.IO.MouseClickedPos[0]);
    return ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(min, max);
}

bool SliderFloat(const char* label, float* value, float lo, float hi, const char* fmt,
                 const char* minText, const float* def, float step) {
    return SliderCore(label, value, lo, hi, fmt, false, minText, def, step);
}

bool SliderInt(const char* label, int* value, int lo, int hi, const char* minText,
               const int* def, const char* fmt) {
    float v = static_cast<float>(*value);
    const float defF = def ? static_cast<float>(*def) : 0.f;
    if (!SliderCore(label, &v, static_cast<float>(lo), static_cast<float>(hi), fmt, true,
                    minText, def ? &defF : nullptr)) {
        return false;
    }
    *value = static_cast<int>(v);
    return true;
}

bool CountLine(const char* label, int* value, int lo, int most, const char* top, float width) {
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    g_rowFocused = false;
    g_sliderHeld = false;
    if (w->SkipItems) return false;

    const ImGuiID id = w->GetID(label);
    const ImRect bb(w->DC.CursorPos, w->DC.CursorPos + ImVec2(width, ControlHeight()));
    ImGui::ItemSize(bb.GetSize());
    // The name starts right at the edge, so the ring stands off it.
    const ImVec2 off(Px(6.f), 0.f);
    g_rowFocused = focus::Item(id, bb.Min - off, bb.Max + off, focus::Kind::Value);
    if (!ImGui::ItemAdd(bb, id)) return false;

    ImDrawList* dl = w->DrawList;
    const float cy = bb.GetCenter().y;
    const float half = std::round(Px(14.f));
    const bool topped = top && *top;
    const int hi = topped ? most + 1 : most;
    bool changed = false;

    // The name, the track, the box to type in, then the button for the top. The track has what the
    // others leave.
    float right = bb.Max.x;
    if (topped) {
        const char* text = Tr(top);
        const float textW = MeasureText(t.type.small, text, nullptr, TextWeight::Semibold).x;
        const ImRect at(ImVec2(right - textW - t.space.md * 2.f, cy - half), ImVec2(right, cy + half));
        bool over = false, held = false;
        // What it was before the top, for the press that takes it back.
        ImGuiStorage* store = ImGui::GetStateStorage();
        if (SubControl(at, SubId(id, 40), &over, &held)) {
            if (*value < hi) store->SetInt(SubId(id, 41), *value);
            *value = *value < hi ? hi : std::clamp(store->GetInt(SubId(id, 41), lo), lo, most);
            changed = true;
        }
        const float on = Anim::ToSnapFirst(SubId(id, 42), *value >= hi ? 1.f : 0.f, t.motion.fast);
        const float hoverT = Anim::To(SubId(id, 43), over ? 1.f : 0.f, t.motion.fast);
        dl->AddRectFilled(at.Min, at.Max,
                          Col::Mix(Col::White(0.04f + 0.04f * hoverT), Col::Alpha(t.color.accent, 0.20f), on),
                          t.radius.md);
        dl->AddRect(at.Min, at.Max,
                    Col::Mix(Col::Mix(t.color.strokeSoft, t.color.stroke, hoverT),
                             Col::Alpha(t.color.accent, 0.6f), on),
                    t.radius.md, 0, 1.f);
        DrawString(dl, t.type.small,
                   ImVec2(at.GetCenter().x - textW * 0.5f,
                          TextTopForCentre(t.type.small, cy, TextWeight::Semibold)),
                   Col::Mix(t.color.inkMute, t.color.ink, std::max(on, hoverT)), text, nullptr,
                   TextWeight::Semibold);
        right = at.Min.x - t.space.sm;
    }
    const ImRect box(ImVec2(right - Px(48.f), cy - half), ImVec2(right, cy + half));

    const std::string name = TrLabel(label);
    const float nameW = std::min(MeasureText(t.type.small, name.c_str()).x, width * 0.3f);
    DrawStringClipped(dl, t.type.small, ImVec2(bb.Min.x, TextTopForCentre(t.type.small, cy)),
                      t.color.inkFaint, name.c_str(), nameW);

    // The knob hangs past both ends of the track.
    const ImVec2 tp(bb.Min.x + nameW + t.space.md + KnobRoom(), cy);
    const float trackW = std::max(box.Min.x - t.space.md - KnobRoom() - tp.x, Px(24.f));
    float at = static_cast<float>(*value);
    if (SliderTrack(dl, id, tp, trackW, bb, &at, static_cast<float>(lo), static_cast<float>(hi), true,
                    1.f, nullptr)) {
        *value = static_cast<int>(at);
        changed = true;
    }

    const bool editing = NumberEditing(id);
    bool over = false, held = false;
    if (!editing && (SubControl(box, SubId(id, 20), &over, &held) || (g_rowFocused && focus::Pressed(id))))
        OpenNumberEdit(id, static_cast<float>(std::min(*value, most)), true, nullptr);
    if (over) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    if (editing) {
        // Typing is for a count. The top has its button.
        float typed = static_cast<float>(*value);
        if (DrawNumberEdit(id, box, &typed, static_cast<float>(lo), static_cast<float>(most), true,
                           t.type.small, 0.5f)) {
            *value = static_cast<int>(typed);
            changed = true;
        }
        return changed;
    }
    DrawValueBox(dl, box, Anim::To(SubId(id, 21), over ? 1.f : 0.f, t.motion.fast), false);
    if (topped && *value >= hi) {
        // No number of its own. The button beside it is lit.
        const float dash = std::round(Px(4.f));
        dl->AddLine(ImVec2(box.GetCenter().x - dash, cy), ImVec2(box.GetCenter().x + dash, cy), t.color.inkFaint,
                    std::max(1.f, Px(1.5f)));
        return changed;
    }
    const std::string shown = std::to_string(*value);
    const float shownW = MeasureText(t.type.small, shown.c_str(), nullptr, TextWeight::Semibold).x;
    DrawStringClipped(dl, t.type.small,
                      ImVec2(box.GetCenter().x - std::min(shownW, box.GetWidth()) * 0.5f,
                             TextTopForCentre(t.type.small, cy, TextWeight::Semibold)),
                      g_rowOff ? t.color.accent : t.color.ink, shown.c_str(), box.GetWidth(), TextWeight::Semibold);
    return changed;
}

namespace {

constexpr float kCellSwitchW = 32.f;
constexpr float kCellSwitchH = 18.f;

}  // namespace

float SwitchCellWidth(const char* label) {
    const Theme& t = T();
    return t.space.md * 3.f + MeasureText(t.type.small, TrLabel(label).c_str(), nullptr, TextWeight::Medium).x +
           Px(kCellSwitchW);
}

bool SwitchCell(const char* label, bool* value, float width) {
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    g_rowFocused = false;
    g_rowPart = RowPart::Rest;
    if (w->SkipItems) return false;

    const ImGuiID id = w->GetID(label);
    const ImRect bb(w->DC.CursorPos, w->DC.CursorPos + ImVec2(width, ControlHeight()));
    ImGui::ItemSize(bb.GetSize());
    // Not a Value stop, or Left and Right couldn't move to the cell beside it.
    g_rowFocused = focus::Item(id, bb.Min, bb.Max, focus::Kind::Body);
    if (!ImGui::ItemAdd(bb, id)) return false;

    bool hovered = false, held = false;
    const bool clicked = ImGui::ButtonBehavior(bb, id, &hovered, &held);
    const bool pressed = (clicked && !KeysClaim(id)) || focus::Pressed(id);
    if (pressed) *value = !*value;
    const float hoverT =
        Anim::To(SubId(id, 0), hovered || !g_rowKeysWaiting.empty() ? 1.f : 0.f, t.motion.fast);
    const float raw = Anim::ToSnapFirst(SubId(id, 1), *value ? 1.f : 0.f, t.motion.base);
    const float on = Ease::OutCubic(raw);
    const float slide = std::clamp(Ease::OutBack(raw, 1.10f), -0.15f, 1.15f);

    ImDrawList* dl = w->DrawList;
    const float cy = bb.GetCenter().y;
    DrawField(dl, bb, 0.f, hoverT);
    const ImVec2 track(Px(kCellSwitchW), Px(kCellSwitchH));
    const ImVec2 at(bb.Max.x - t.space.md - track.x, cy - track.y * 0.5f);
    const std::string name = TrLabel(label);
    const float used = DrawStringClipped(
        dl, t.type.small,
        ImVec2(bb.Min.x + t.space.md, TextTopForCentre(t.type.small, cy, TextWeight::Medium)),
        Col::Mix(t.color.inkMute, t.color.ink, std::max(on, hoverT)), name.c_str(),
        at.x - t.space.md - (bb.Min.x + t.space.md) - KeysRoom(), TextWeight::Medium);
    const float end = bb.Min.x + t.space.md + used;
    DrawRowKeys(dl, id, {end, cy, end, at.x - t.space.sm, std::max({on, hoverT, g_rowFocused ? 1.f : 0.f}), hovered, true});
    DrawSwitch(dl, at, at + track, on, slide);
    return pressed;
}

// Number field (unbounded)
bool NumberField(const char* label, float* value, float step, const char* fmt) {
    const Theme& t = T();
    const float fieldW = Px(116.f);
    const float height = RowHeight(false);

    Row r;
    if (!BeginRow(label, height, fieldW, r, /*clickableRow=*/false)) return false;

    RowLabel(r, label);

    const float fieldH = ControlHeight() * 0.86f;
    const ImRect field(ImVec2(r.controlLeft, r.bb.GetCenter().y - fieldH * 0.5f),
                       ImVec2(r.bb.Max.x - t.space.md, r.bb.GetCenter().y + fieldH * 0.5f));

    // A drag surface. A click that didn't pass the drag threshold opens a typed
    // field instead, since an unbounded drag can't land on an exact value.
    const bool editing = NumberEditing(r.id);
    bool hovered = false, held = false, pressed = false;
    if (!editing) pressed = SubControl(field, SubId(r.id, 5), &hovered, &held);

    bool changed = false;
    if (held) {
        const float dx = ImGui::GetIO().MouseDelta.x;
        if (dx != 0.f) {
            // Divided by the scale, or the same drag moves twice as far at 4K.
            *value += (dx / std::max(Scale(), 0.1f)) * step;
            changed = true;
        }
    }
    if (pressed && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left))
        OpenNumberEdit(r.id, *value, false, fmt);
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

    const float hoverT =
        Ease::OutCubic(Anim::To(SubId(r.id, 6), (hovered || held) ? 1.f : 0.f, t.motion.fast));

    if (editing) {
        changed |=
            DrawNumberEdit(r.id, field, value, -FLT_MAX, FLT_MAX, false, t.type.body, 0.5f);
        return changed;
    }

    DrawValueBox(r.dl, field, hoverT, held);

    char buf[64];
    std::snprintf(buf, sizeof(buf), fmt ? fmt : "%.2f", *value);
    const ImVec2 vs = MeasureText(t.type.body, buf, nullptr, TextWeight::Semibold);
    DrawString(r.dl, t.type.body,
               ImVec2(field.GetCenter().x - vs.x * 0.5f, field.GetCenter().y - vs.y * 0.5f),
               t.color.ink, buf, nullptr, TextWeight::Semibold);

    return changed;
}

// Colour preview, and the picker behind it.
// A full-width band of the colour with its hex and opacity on it. Clicking it
// opens a picker. The channel sliders under it stay, since they are the only way
// to move one channel without touching the others.
// The backing is `well`, so a low opacity reads as a faint colour, not a new hue.
namespace {

// The band, shared by the read-only preview and the picker's field. Hover and
// open only change the border. The fill is never tinted, since it is the colour
// being judged.
void DrawColorBand(ImDrawList* dl, const ImRect& bb, ImU32 color, const char* note, float hoverT,
                   float openT) {
    const Theme& t = T();

    dl->AddRectFilled(bb.Min, bb.Max, t.color.well, t.radius.md);
    dl->AddRectFilled(bb.Min, bb.Max, color, t.radius.md);
    dl->AddRect(bb.Min, bb.Max,
                Col::Mix(Col::Mix(t.color.strokeSoft, t.color.stroke, hoverT),
                         Col::Alpha(t.color.accent, 0.9f), openT),
                t.radius.md, 0, 1.f + openT * Px(0.8f));

    // No ink token reads on every user colour, so pick black or white from the
    // luminance of what was painted. Treating `well` as opaque is close enough.
    const int cr = (color >> IM_COL32_R_SHIFT) & 0xFF;
    const int cg = (color >> IM_COL32_G_SHIFT) & 0xFF;
    const int cb = (color >> IM_COL32_B_SHIFT) & 0xFF;
    const int ca = (color >> IM_COL32_A_SHIFT) & 0xFF;

    const ImU32 shown =
        Col::Mix(Col::Opaque(t.color.well), Col::Opaque(color), static_cast<float>(ca) / 255.f);
    const float lum = (0.299f * static_cast<float>((shown >> IM_COL32_R_SHIFT) & 0xFF) +
                       0.587f * static_cast<float>((shown >> IM_COL32_G_SHIFT) & 0xFF) +
                       0.114f * static_cast<float>((shown >> IM_COL32_B_SHIFT) & 0xFF)) /
                      255.f;
    const ImU32 ink = lum > 0.55f ? Col::Black(0.78f) : Col::White(0.92f);

    char text[48];
    std::snprintf(text, sizeof(text), "#%02X%02X%02X \xC2\xB7 %d%%", cr, cg, cb,
                  static_cast<int>(static_cast<float>(ca) / 255.f * 100.f + 0.5f));

    const float cy = bb.GetCenter().y;
    const float pad = t.space.md;
    DrawString(dl, t.type.body,
               ImVec2(bb.Min.x + pad, TextTopForCentre(t.type.body, cy, TextWeight::Semibold)),
               ink, text, nullptr, TextWeight::Semibold);

    if (!note || !*note) return;
    note = Tr(note);
    const float noteW = MeasureTracked(t.type.micro, note);
    DrawTracked(dl, t.type.micro,
                ImVec2(bb.Max.x - pad - noteW,
                       TextTopForCentre(t.type.micro, cy, TextWeight::Semibold)),
                Col::Alpha(ink, 0.75f), note);
}

// Shared so both entry points reserve the same rect.
float BandHeight(float height) { return height > 0.f ? height : Px(56.f); }

}   // namespace

void ColorPreview(ImU32 color, const char* note, float height) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return;

    const float h = BandHeight(height);
    const ImVec2 size(ImGui::GetContentRegionAvail().x, h);
    const ImRect bb(w->DC.CursorPos, w->DC.CursorPos + size);

    // Same trailing gap as a settings row. See NoteTrailingGap.
    ImGui::ItemSize(ImVec2(size.x, h + RowGapExtra()));
    NoteTrailingGap(T().space.md);
    if (!ImGui::ItemAdd(bb, 0)) return;

    DrawColorBand(w->DrawList, bb, color, note, 0.f, 0.f);
}

// The picker
namespace {

// One record, since the picker is a popup and only one can be open.
struct PickerState {
    ImGuiID owner = 0;

    // HSV is kept here because RGB can't carry it back. Every hue is the same
    // grey at S = 0 and every saturation is black at V = 0, so re-deriving from
    // RGB would snap the hue to red.
    float hue = 0.f, sat = 0.f, val = 0.f;

    // The RGB that hue/sat/val were last read from or wrote. A channel slider
    // changing it from outside shows up here. Exact compare is fine since these
    // are the floats we wrote.
    float from[3]{-1.f, -1.f, -1.f};

    // The hex text and the colour it was formatted from. It is only re-formatted
    // when the colour moved some other way, or it would overwrite typing.
    std::string hex;
    ImU32 hexFrom = 0;
};

PickerState& Picker() {
    static PickerState p;
    return p;
}

// The plate's metrics. The window height, the child height and the preset row
// position all have to agree, or the child clips the swatches.
constexpr float kPickerSquareRef = 150.f;    // the saturation/value square
constexpr float kPickerSwatchRef = 24.f;     // one preset
constexpr float kPickerTrackRef = 16.f;      // the hue and opacity tracks
constexpr float kPickerContentRef = 248.f;   // the content column at 1080p

[[nodiscard]] float Clamp01(float v) { return std::clamp(v, 0.f, 1.f); }

[[nodiscard]] ImU32 PackRgba(const float rgba[4], bool hasAlpha) {
    return IM_COL32(static_cast<int>(Clamp01(rgba[0]) * 255.f + 0.5f),
                    static_cast<int>(Clamp01(rgba[1]) * 255.f + 0.5f),
                    static_cast<int>(Clamp01(rgba[2]) * 255.f + 0.5f),
                    hasAlpha ? static_cast<int>(Clamp01(rgba[3]) * 255.f + 0.5f) : 255);
}

[[nodiscard]] ImU32 HueColour(float h) {
    float r = 0.f, g = 0.f, b = 0.f;
    ImGui::ColorConvertHSVtoRGB(h, 1.f, 1.f, r, g, b);
    return IM_COL32(static_cast<int>(r * 255.f + 0.5f), static_cast<int>(g * 255.f + 0.5f),
                    static_cast<int>(b * 255.f + 0.5f), 255);
}

// Takes on a colour the picker didn't write. That is the first frame it opens,
// and any frame a slider or the feature moved the channels.
void AdoptColour(PickerState& p, const float rgba[3]) {
    if (p.from[0] == rgba[0] && p.from[1] == rgba[1] && p.from[2] == rgba[2]) return;

    float h = 0.f, s = 0.f, v = 0.f;
    ImGui::ColorConvertRGBtoHSV(Clamp01(rgba[0]), Clamp01(rgba[1]), Clamp01(rgba[2]), h, s, v);

    // Keep the old hue where RGB can't carry one. See PickerState.
    p.hue = (s > 0.0001f && v > 0.0001f) ? h : p.hue;
    p.sat = s;
    p.val = v;
    p.from[0] = rgba[0];
    p.from[1] = rgba[1];
    p.from[2] = rgba[2];
}

// Every write goes through here, so AdoptColour compares against the exact
// floats handed to the feature.
void WriteHsv(PickerState& p, float rgba[4]) {
    float r = 0.f, g = 0.f, b = 0.f;
    ImGui::ColorConvertHSVtoRGB(p.hue, p.sat, p.val, r, g, b);
    rgba[0] = r;
    rgba[1] = g;
    rgba[2] = b;
    p.from[0] = r;
    p.from[1] = g;
    p.from[2] = b;
}

// Presets are the theme's tile hues, which are known to read on this ground.
// White is added after them. Nitro is left out because the theme reserves it.
constexpr Tile kPresetTones[]{Tile::Blue,   Tile::Emerald, Tile::Amber, Tile::Rose,
                              Tile::Cyan,   Tile::Purple,  Tile::Teal};

// The handle on a vertical hue or opacity track. `pos` is 0 at the top.
void DrawTrackHandle(ImDrawList* dl, const ImRect& track, float pos) {
    const Theme& t = T();
    const float y = track.Min.y + std::clamp(pos, 0.f, 1.f) * track.GetHeight();
    const float half = Px(3.f);
    const ImVec2 min(track.Min.x - Px(3.f), y - half);
    const ImVec2 max(track.Max.x + Px(3.f), y + half);

    // White with a dark shadow so it shows over both light and dark ends.
    dl->AddRectFilled(min + ImVec2(0.f, Px(1.f)), max + ImVec2(0.f, Px(1.f)), Col::Black(0.35f),
                      t.radius.sm);
    dl->AddRectFilled(min, max, Col::White(0.95f), t.radius.sm);
}

// The hue ramp as six two-stop segments, one per span between primaries, since
// GradientRect takes two stops.
void DrawHueTrack(ImDrawList* dl, const ImRect& track) {
    const Theme& t = T();
    constexpr int kSegments = 6;
    for (int i = 0; i < kSegments; ++i) {
        const float y0 = track.Min.y + track.GetHeight() * static_cast<float>(i) / kSegments;
        const float y1 = track.Min.y + track.GetHeight() * static_cast<float>(i + 1) / kSegments;

        ImDrawFlags corners = ImDrawFlags_RoundCornersNone;
        if (i == 0) corners = ImDrawFlags_RoundCornersTop;
        else if (i == kSegments - 1) corners = ImDrawFlags_RoundCornersBottom;

        // Half a pixel of overlap, or the two AA edges show as a line across.
        const float bleed = i + 1 < kSegments ? Px(0.5f) : 0.f;
        GradientRect(dl, ImVec2(track.Min.x, y0), ImVec2(track.Max.x, y1 + bleed),
                     HueColour(static_cast<float>(i) / kSegments),
                     HueColour(static_cast<float>(i + 1) / kSegments), t.radius.sm, corners);
    }
}

// Everything inside the plate. Returns true on frames the colour moved.
bool DrawPickerBody(PickerState& p, float rgba[4], bool hasAlpha, float contentW) {
    const Theme& t = T();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float gap = t.space.sm;
    const float trackW = Px(kPickerTrackRef);
    const int tracks = hasAlpha ? 2 : 1;
    const float svW = contentW - static_cast<float>(tracks) * (trackW + gap);
    const float svH = Px(kPickerSquareRef);

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImRect sv(origin, origin + ImVec2(svW, svH));
    const ImRect hue(ImVec2(sv.Max.x + gap, sv.Min.y), ImVec2(sv.Max.x + gap + trackW, sv.Max.y));
    const ImRect alpha(ImVec2(hue.Max.x + gap, sv.Min.y), ImVec2(hue.Max.x + gap + trackW, sv.Max.y));

    bool changed = false;

    // Behaviour before drawing. Real items, so a drag that leaves the popup keeps
    // tracking, and the colour drawn below is this frame's.
    ImGui::SetCursorScreenPos(sv.Min);
    ImGui::InvisibleButton("##sv", sv.GetSize());
    if (ImGui::IsItemActive()) {
        const ImVec2 m = ImGui::GetIO().MousePos;
        p.sat = Clamp01((m.x - sv.Min.x) / std::max(sv.GetWidth(), 1.f));
        p.val = 1.f - Clamp01((m.y - sv.Min.y) / std::max(sv.GetHeight(), 1.f));
        WriteHsv(p, rgba);
        changed = true;
    }

    ImGui::SetCursorScreenPos(hue.Min);
    ImGui::InvisibleButton("##hue", hue.GetSize());
    if (ImGui::IsItemActive()) {
        p.hue = Clamp01((ImGui::GetIO().MousePos.y - hue.Min.y) / std::max(hue.GetHeight(), 1.f));
        WriteHsv(p, rgba);
        changed = true;
    }

    if (hasAlpha) {
        ImGui::SetCursorScreenPos(alpha.Min);
        ImGui::InvisibleButton("##alpha", alpha.GetSize());
        if (ImGui::IsItemActive()) {
            rgba[3] = 1.f - Clamp01((ImGui::GetIO().MousePos.y - alpha.Min.y) /
                                    std::max(alpha.GetHeight(), 1.f));
            changed = true;
        }
    }

    const ImU32 solid = HueColour(p.hue);
    const ImU32 current = PackRgba(rgba, /*hasAlpha=*/false);

    // The saturation/value square. White to hue across, then clear to black down.
    // Rounded fills repainted per vertex, since AddRectFilledMultiColor can't round.
    // The black pass runs bottom to top from opaque black, because GradientPaint
    // reads AA coverage from the base alpha.
    {
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(sv.Min, sv.Max, Col::White(), t.radius.sm);
        GradientPaint(dl, first, ImVec2(sv.Min.x, sv.Min.y), ImVec2(sv.Max.x, sv.Min.y),
                      Col::White(), solid);
    }
    {
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(sv.Min, sv.Max, Col::Black(), t.radius.sm);
        GradientPaint(dl, first, ImVec2(sv.Min.x, sv.Max.y), ImVec2(sv.Min.x, sv.Min.y),
                      Col::Black(1.f), Col::Black(0.f));
    }
    dl->AddRect(sv.Min, sv.Max, t.color.strokeSoft, t.radius.sm, 0, 1.f);

    // Filled with the colour and ringed white over black, so it shows in both
    // pale and dark corners.
    {
        const ImVec2 c(sv.Min.x + p.sat * sv.GetWidth(), sv.Min.y + (1.f - p.val) * sv.GetHeight());
        const float r = Px(7.f);
        dl->AddCircleFilled(c, r, Col::Opaque(current), 24);
        dl->AddCircle(c, r, Col::White(0.95f), 24, Px(2.f));
        dl->AddCircle(c, r + Px(1.2f), Col::Black(0.35f), 24, 1.f);
    }

    DrawHueTrack(dl, hue);
    dl->AddRect(hue.Min, hue.Max, t.color.strokeSoft, t.radius.sm, 0, 1.f);
    DrawTrackHandle(dl, hue, p.hue);

    if (hasAlpha) {
        // Over `well`, not a checkerboard, to match how the band shows opacity.
        dl->AddRectFilled(alpha.Min, alpha.Max, t.color.well, t.radius.sm);
        GradientRect(dl, alpha.Min, alpha.Max, Col::Opaque(current), Col::Alpha(current, 0.f),
                     t.radius.sm);
        dl->AddRect(alpha.Min, alpha.Max, t.color.strokeSoft, t.radius.sm, 0, 1.f);
        DrawTrackHandle(dl, alpha, 1.f - Clamp01(rgba[3]));
    }

    // Hex commits through the same HSV record, so the square and tracks follow a
    // pasted colour.
    ImGui::SetCursorScreenPos(ImVec2(origin.x, sv.Max.y + t.space.md));
    if (p.hexFrom != current) {
        p.hex = Col::FormatHex(current);
        p.hexFrom = current;
    }
    if (TextField("##hex", &p.hex, "#RRGGBB")) {
        if (const std::optional<ImU32> parsed = Col::ParseHex(p.hex)) {
            const float r = static_cast<float>((*parsed >> IM_COL32_R_SHIFT) & 0xFF) / 255.f;
            const float g = static_cast<float>((*parsed >> IM_COL32_G_SHIFT) & 0xFF) / 255.f;
            const float b = static_cast<float>((*parsed >> IM_COL32_B_SHIFT) & 0xFF) / 255.f;
            const float typed[3]{r, g, b};
            AdoptColour(p, typed);
            WriteHsv(p, rgba);
            changed = true;
            // The field wrote this, so don't re-format it under the caret.
            p.hexFrom = PackRgba(rgba, /*hasAlpha=*/false);
        }
    }

    // Presets are placed by the same sum PickerPlateHeight uses, not from the
    // cursor. The cursor includes ItemSpacing the plate height doesn't.
    const float swatchH = Px(kPickerSwatchRef);
    const int count = static_cast<int>(std::size(kPresetTones)) + 1;   // plus white
    const float swatchGap = t.space.xs;
    const float swatchW =
        (contentW - swatchGap * static_cast<float>(count - 1)) / static_cast<float>(count);

    const float swatchTop = sv.Max.y + t.space.md + ControlHeight() + t.space.sm;
    for (int i = 0; i < count; ++i) {
        const ImU32 preset = i < static_cast<int>(std::size(kPresetTones))
                                 ? Col::Opaque(Tone(kPresetTones[i]).from)
                                 : Col::White();
        const ImVec2 min(origin.x + (swatchW + swatchGap) * static_cast<float>(i), swatchTop);
        const ImVec2 max(min.x + swatchW, min.y + swatchH);

        ImGui::SetCursorScreenPos(min);
        ImGui::PushID(i);
        const bool pressed = ImGui::InvisibleButton("##preset", ImVec2(swatchW, swatchH));
        const bool over = ImGui::IsItemHovered();
        ImGui::PopID();

        dl->AddRectFilled(min, max, preset, t.radius.sm);
        dl->AddRect(min, max, over ? Col::White(0.55f) : t.color.strokeSoft, t.radius.sm, 0,
                    1.f);

        if (pressed) {
            const float picked[3]{
                static_cast<float>((preset >> IM_COL32_R_SHIFT) & 0xFF) / 255.f,
                static_cast<float>((preset >> IM_COL32_G_SHIFT) & 0xFF) / 255.f,
                static_cast<float>((preset >> IM_COL32_B_SHIFT) & 0xFF) / 255.f};
            AdoptColour(p, picked);
            WriteHsv(p, rgba);
            changed = true;
        }
    }

    ImGui::SetCursorScreenPos(ImVec2(origin.x, swatchTop + swatchH));
    return changed;
}

// The plate height, shared by the window, the child and the body.
float PickerPlateHeight() {
    const Theme& t = T();
    // The trailing Px(2) keeps the swatches' bottom AA edge from being clipped.
    return t.space.md * 2.f + Px(kPickerSquareRef) + t.space.md + ControlHeight() + t.space.sm +
           Px(kPickerSwatchRef) + Px(2.f);
}

}   // namespace

bool ColorPicker(const char* id, float rgba[4], bool hasAlpha, const char* note, float height) {
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems || !rgba || !id) return false;

    const float h = BandHeight(height);
    const ImVec2 size(ImGui::GetContentRegionAvail().x, h);
    const ImRect bb(w->DC.CursorPos, w->DC.CursorPos + size);

    ImGui::ItemSize(ImVec2(size.x, h + RowGapExtra()));
    NoteTrailingGap(T().space.md);

    // From the caller's string, never the colour, or two bands of the same colour
    // would share an id.
    const ImGuiID bandId = w->GetID(id);
    if (!ImGui::ItemAdd(bb, bandId)) return false;

    bool hovered = false, held = false;
    const bool clicked = ImGui::ButtonBehavior(bb, bandId, &hovered, &held);
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    char popupName[24];
    std::snprintf(popupName, sizeof(popupName), "##cp%08X", static_cast<unsigned>(bandId));

    // Opens, never toggles. A click on the band while open is an outside click,
    // so ImGui has already closed it. See DropdownAt.
    bool open = ImGui::IsPopupOpen(popupName);
    if (clicked && !open) {
        ImGui::OpenPopup(popupName);
        open = true;
        PickerState& p = Picker();
        if (p.owner != bandId) {
            // A different band starts fresh, hue included.
            p = PickerState{};
            p.owner = bandId;
        }
    }

    const float hoverT = Ease::OutCubic(Anim::To(SubId(bandId, 0), hovered ? 1.f : 0.f, t.motion.fast));
    const float openT = Ease::OutCubic(Anim::To(SubId(bandId, 1), open ? 1.f : 0.f, t.motion.fast));

    DrawColorBand(w->DrawList, bb, PackRgba(rgba, hasAlpha), note, std::max(hoverT, held ? 1.f : 0.f),
                  openT);

    if (!open) return false;

    PickerState& p = Picker();
    p.owner = bandId;
    AdoptColour(p, rgba);

    const float pad = t.space.md;
    // Has a floor because ImGui asserts on an item of negative size.
    const float contentW =
        std::max(Px(180.f), std::min(Px(kPickerContentRef), size.x - pad * 2.f));
    const float plateW = contentW + pad * 2.f;
    const float plateH = PickerPlateHeight();

    // The window has a margin around the plate for the shadow, since a popup
    // clips to its own rect.
    const float margin = Px(14.f);
    const float screenH = ImGui::GetIO().DisplaySize.y;
    const bool below = bb.Max.y + Px(6.f) + plateH < screenH;
    const float plateTop = below ? bb.Max.y + Px(6.f) : bb.Min.y - Px(6.f) - plateH;

    // Left-aligned to the band, then pulled back onto the screen.
    const float plateLeft =
        std::min(bb.Min.x, std::max(Px(4.f), ImGui::GetIO().DisplaySize.x - plateW - Px(4.f)));
    ImGui::SetNextWindowPos(ImVec2(plateLeft - margin, plateTop - margin));
    ImGui::SetNextWindowSize(ImVec2(plateW + margin * 2.f, plateH + margin * 2.f));

    // ImGui's popup chrome is off and we draw our own. PopupBorderSize, not
    // WindowBorderSize. See DropdownAt.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, 0);

    const bool begun = ImGui::BeginPopup(popupName, ImGuiWindowFlags_NoMove |
                                                        ImGuiWindowFlags_NoResize |
                                                        ImGuiWindowFlags_NoSavedSettings |
                                                        ImGuiWindowFlags_NoScrollbar |
                                                        ImGuiWindowFlags_NoScrollWithMouse);

    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    bool changed = false;
    if (begun) {
        ImDrawList* pdl = ImGui::GetWindowDrawList();
        const ImVec2 plateMin = ImGui::GetWindowPos() + ImVec2(margin, margin);
        const ImVec2 plateMax = plateMin + ImVec2(plateW, plateH);

        // Opaque. Stacked translucent layers over the game turn to mud.
        DropShadow(pdl, plateMin, plateMax, t.radius.md, t.elev.modal);
        GradientRect(pdl, plateMin, plateMax, t.color.card, t.color.cardAlt, t.radius.md);
        pdl->AddRect(plateMin, plateMax, t.color.stroke, t.radius.md, 0, 1.f);

        // A child so the hex field sizes to the content column, not the popup
        // with its shadow margins.
        ImGui::SetCursorScreenPos(plateMin + ImVec2(pad, pad));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
        ImGui::BeginChild("##cpbody", ImVec2(contentW, plateH - pad * 2.f), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        changed = DrawPickerBody(p, rgba, hasAlpha, contentW);
        ImGui::EndChild();
        ImGui::PopStyleVar();

        ImGui::EndPopup();
    }

    return changed;
}

// Segmented control
namespace {

// One option's name in its cell. A picked one that's `off` its default is in the accent.
void DrawSegment(ImDrawList* dl, const ImRect& cell, const char* name, bool active, bool off, float hoverT) {
    const Theme& t = T();
    const TextWeight weight = active ? TextWeight::Semibold : TextWeight::Regular;
    if (!active && hoverT > 0.01f) {
        const ImVec2 inset(Px(3.f), Px(3.f));
        dl->AddRectFilled(cell.Min + inset, cell.Max - inset, Col::White(0.05f * hoverT), t.radius.md - Px(2.f));
    }
    const ImVec2 centre = cell.GetCenter();
    const float width = MeasureText(t.type.small, name, nullptr, weight).x;
    DrawString(dl, t.type.small,
               ImVec2(centre.x - width * 0.5f, TextTopForCentre(t.type.small, centre.y, weight)),
               !active ? Col::Mix(t.color.inkFaint, t.color.inkMute, hoverT)
               : off   ? t.color.accent
                       : t.color.ink,
               name, nullptr, weight);
}

// An option list, translated once so the measure and the draw use the same text.
// The pointers are the catalog's (good for the frame, see core/i18n.h) or the
// caller's own.
std::vector<const char*> TrOptions(const char* const* names, int count) {
    std::vector<const char*> out;
    if (count <= 0) return out;
    out.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) out.push_back(Tr(names[i]));
    return out;
}

}  // namespace

bool Segmented(const char* label, int* value, const char* const* names, int count,
               const char* description) {
    const Theme& t = T();
    if (count <= 0) return false;

    const std::vector<const char*> translated = TrOptions(names, count);
    names = translated.data();   // count > 0, checked above

    float widest = 0.f;
    for (int i = 0; i < count; ++i) {
        widest = std::max(widest, MeasureText(t.type.small, names[i], nullptr, TextWeight::Semibold).x);
    }
    // With no label shown, like under a heading of its own, the group fills the row.
    const bool bare = TrLabel(label).empty();
    float cellW = widest + t.space.lg * 1.4f;
    const float rowW = ImGui::GetContentRegionAvail().x;
    const float actionRoom = RowActionRoom();
    const float filled = (rowW - t.space.md * 2.f - actionRoom) / static_cast<float>(count);

    // The description goes inside the row. Drawn after it, it would read as a
    // label for the row below. Translated up front since the height depends on
    // the wrap.
    description = (description && *description && !g_lockReason) ? Tr(description) : nullptr;
    const float iconRoom = RowIconRoom(t.type.h2);
    // The group goes under the text when it leaves too little room beside it,
    // like four long options in a narrow card. There it fills the row.
    const float beside =
        rowW - t.space.lg * 2.f - cellW * count - t.space.md - iconRoom - actionRoom;
    // With its keycaps even while they're not shown, so the group stays put as the row waits for a key.
    const float labelW = MeasureText(t.type.h2, TrLabel(label).c_str(), nullptr, TextWeight::Medium).x +
                         RowKeysRoom(g_rowKeys);
    const bool under = !bare && beside < std::max(labelW, description ? Px(160.f) : 0.f);
    if (bare) cellW = std::max(cellW, filled);
    if (under) cellW = filled;
    const float groupW = cellW * count;

    const float groupH = ControlHeight() * 0.92f;
    const float textLimit =
        under ? rowW - t.space.lg * 2.f - iconRoom : std::max(beside, Px(24.f));
    float height = description ? RowHeightWrapped(description, textLimit) : RowHeight(false);
    if (under) height += t.space.sm + groupH;

    Row r;
    if (!BeginRow(label, height, groupW + actionRoom, r, /*clickableRow=*/false)) return false;

    // With the focus ring on it, Left and Right pick and Enter moves on, wrapping round. A row
    // that ends with a button leaves Enter to it.
    bool changed = false;
    if (g_rowFocused) {
        const int before = *value;
        if (const int step = focus::Step())
            *value = std::clamp(*value + step, 0, count - 1);
        if (g_rowAction.Empty() && (r.keyed || focus::Pressed(r.id)))
            *value = (*value + 1) % count;
        changed = *value != before;
    }

    if (description) {
        // Top-aligned here. RowLabel centres, which only suits one line.
        const std::string visible = TrLabel(label);
        const float labelX = r.bb.Min.x + t.space.lg + iconRoom;
        const float labelY = r.bb.Min.y + t.space.md;
        // The picture sits in the middle of the text, which is the whole row unless the group is under it.
        const float textCentre =
            under ? (r.bb.Min.y + r.bb.Max.y - t.space.sm - groupH) * 0.5f : r.bb.GetCenter().y;
        DrawRowIcon(r.dl, ImVec2(labelX - iconRoom, textCentre), t.type.h2, t.color.ink);
        const float keysRoom = KeysRoom();
        const float nameLimit = std::max(textLimit - keysRoom - (g_rowOff ? ResetRoom() : 0.f), Px(24.f));
        const float used = DrawStringClipped(r.dl, t.type.h2, ImVec2(labelX, labelY), t.color.ink,
                                             visible.c_str(), nameLimit, TextWeight::Medium);
        DrawRowKeys(r.dl, r.id, {labelX + used, labelY + t.type.h2 * 0.5f,
                                 labelX + used + (g_rowOff ? ResetRoom() : 0.f), labelX + textLimit, r.lively, r.hovered, false});
        if (DrawReset(r.dl, r.id, labelX + used + keysRoom, labelY + t.type.h2 * 0.5f, g_rowOff)) g_rowResetPressed = true;
        WrappedText(r.dl, description, t.type.small,
                    ImVec2(labelX, labelY + t.type.h2 * 1.4f + t.space.xs), textLimit,
                    t.color.inkFaint, TextWeight::Regular, kDescLeading);
    } else if (under) {
        // The label keeps the top line and the whole width. RowLabel does the rest in a row of
        // its usual height, which is what's left above the group.
        Row text = r;
        text.bb.Max.y = r.bb.Max.y - t.space.sm - groupH;
        text.controlLeft = r.bb.Max.x - t.space.md;
        g_rowResetPressed |= RowLabel(text, label, g_rowOff);
    } else {
        g_rowResetPressed |= RowLabel(r, label, g_rowOff);
    }

    // Filling the row, the well keeps the same inset on both sides.
    const float groupY = under ? r.bb.Max.y - t.space.md - groupH * 0.5f : r.bb.GetCenter().y;
    const float groupRight = r.bb.Max.x - t.space.md - actionRoom;
    const float groupLeft =
        (under || bare) ? std::min(r.bb.Min.x + t.space.md, groupRight) : r.controlLeft;
    const ImRect group(ImVec2(groupLeft, groupY - groupH * 0.5f),
                       ImVec2(groupRight, groupY + groupH * 0.5f));
    // The cells share out the well itself, which ends a little short of the row's own padding.
    cellW = group.GetWidth() / static_cast<float>(count);

    // A recessed well holding a plate in the accent.
    r.dl->AddRectFilled(group.Min, group.Max, t.color.well, t.radius.md);
    r.dl->AddRect(group.Min, group.Max, t.color.strokeSoft, t.radius.md, 0, 1.f);

    // A value outside [0, count) means no selection and draws no pill. The game
    // state may not match any listed option. It is kept out of the animation, so
    // the pill appears in place when a real value comes back.
    const bool hasSelection = *value >= 0 && *value < count;
    if (hasSelection) {
        // The pill slides between cells.
        const float sel =
            Anim::ToSnapFirst(SubId(r.id, 7), static_cast<float>(*value), t.motion.base);
        const float pad = Px(3.f);
        const ImVec2 pillMin(group.Min.x + sel * cellW + pad, group.Min.y + pad);
        const ImVec2 pillMax(pillMin.x + cellW - pad * 2.f, group.Max.y - pad);

        DrawPicked(r.dl, pillMin, pillMax, t.radius.md - Px(2.f));
    }

    for (int i = 0; i < count; ++i) {
        const ImRect cell(ImVec2(group.Min.x + cellW * i, group.Min.y),
                          ImVec2(group.Min.x + cellW * (i + 1), group.Max.y));
        bool hovered = false, held = false;
        if (SubControl(cell, SubId(r.id, 20u + static_cast<unsigned>(i)), &hovered, &held) &&
            *value != i) {
            *value = i;
            changed = true;
        }

        const float cellHoverT = Anim::To(SubId(r.id, 40u + static_cast<unsigned>(i)),
                                          hovered ? 1.f : 0.f, t.motion.fast);
        const bool active = (*value == i);
        DrawSegment(r.dl, cell, names[i], active, g_rowOff, cellHoverT);
    }

    DrawRowAction(r, groupY);
    return changed;
}

bool SegmentedFits(const char* const* names, int count) {
    const Theme& t = T();
    if (count <= 0 || !names) return false;
    float widest = 0.f;
    for (int i = 0; i < count; ++i) {
        widest = std::max(widest,
                          MeasureText(t.type.small, Tr(names[i]), nullptr, TextWeight::Semibold).x);
    }
    const float cell = (ImGui::GetContentRegionAvail().x - t.space.md * 2.f - RowActionRoom()) /
                       static_cast<float>(count);
    return widest + t.space.md <= cell;
}

float SegmentedFieldWidth(const char* const* names, int count) {
    const Theme& t = T();
    float widest = 0.f;
    for (int i = 0; i < count; ++i)
        widest = std::max(widest, MeasureText(t.type.small, names[i], nullptr, TextWeight::Semibold).x);
    return (widest + t.space.md * 1.4f) * static_cast<float>(count);
}

bool SegmentedField(const char* id, int* value, const char* const* names, int count) {
    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    g_rowFocused = false;
    if (w->SkipItems || count <= 0) return false;

    const ImGuiID gid = w->GetID(id);
    const float width = SegmentedFieldWidth(names, count);
    const float cellW = width / static_cast<float>(count);
    const ImVec2 size(width, ControlHeight() * 0.84f);
    const ImRect group(w->DC.CursorPos, w->DC.CursorPos + size);
    ImGui::ItemSize(size);
    g_rowFocused = focus::Item(gid, group.Min, group.Max, focus::Kind::Value);
    if (!ImGui::ItemAdd(group, gid)) return false;

    bool changed = false;
    const int before = *value;
    if (g_rowFocused) {
        if (const int step = focus::Step()) *value = std::clamp(*value + step, 0, count - 1);
        if (focus::Pressed(gid)) *value = (*value + 1) % count;
    }

    ImDrawList* dl = w->DrawList;
    dl->AddRectFilled(group.Min, group.Max, t.color.well, t.radius.md);
    dl->AddRect(group.Min, group.Max, t.color.strokeSoft, t.radius.md, 0, 1.f);
    if (*value >= 0 && *value < count) {
        const float sel = Anim::ToSnapFirst(SubId(gid, 7), static_cast<float>(*value), t.motion.base);
        const float pad = Px(3.f);
        const ImVec2 pillMin(group.Min.x + sel * cellW + pad, group.Min.y + pad);
        const ImVec2 pillMax(pillMin.x + cellW - pad * 2.f, group.Max.y - pad);
        DrawPicked(dl, pillMin, pillMax, t.radius.md - Px(2.f));
    }
    for (int i = 0; i < count; ++i) {
        const ImRect cell(ImVec2(group.Min.x + cellW * i, group.Min.y), ImVec2(group.Min.x + cellW * (i + 1), group.Max.y));
        bool hovered = false, held = false;
        if (SubControl(cell, SubId(gid, 20u + static_cast<unsigned>(i)), &hovered, &held)) *value = i;
        const float cellHoverT =
            Anim::To(SubId(gid, 40u + static_cast<unsigned>(i)), hovered ? 1.f : 0.f, t.motion.fast);
        DrawSegment(dl, cell, names[i], *value == i, g_rowOff, cellHoverT);
    }
    changed = *value != before;
    return changed;
}

// Dropdown
namespace {

// The field and its popup, in a rect the caller already reserved. Shared by the
// settings-row Dropdown and the bare DropdownField.
// The room a field's leading glyph takes, gap included.
float DropdownIconWidth() {
    const Theme& t = T();
    return t.type.body * 1.1f + t.space.sm;
}

// `keyOpens` false leaves Enter on the focus ring to the caller, like a row that ends with a
// button.
bool DropdownAt(ImGuiID id, ImDrawList* dl, const ImRect& field, int* value,
                const char* const* names, int count, const char* tooltip, IconRef icon = {},
                ImU32 iconTint = 0, bool keyOpens = true, const char* says = nullptr) {
    // The clamp below is UB with count == 0, and names[0] is read after it.
    if (count <= 0 || !names || !value) return false;

    const Theme& t = T();

    // Translated once, since the popup measures every entry. The popup's name
    // comes from `id`, not the entries.
    const std::vector<const char*> translated = TrOptions(names, count);
    if (count > 0) names = translated.data();

    bool hovered = false, held = false;
    const bool clicked =
        SubControl(field, SubId(id, 8), &hovered, &held) ||
        (keyOpens ? focus::Pressed(id) : g_rowFocused && focus::OptionsPressed());

    // `hovered`, not IsItemHovered. The open popup submits its own items after
    // this, which changes the last item.
    // A cut name shows whole there.
    const int shown = std::clamp(*value, 0, count - 1);
    if (!says) says = names[shown];
    const bool bare = !*says;
    const float chevW = t.type.body * 1.2f;
    const float iconW = icon.Empty() ? 0.f : DropdownIconWidth();
    const float textRoom = field.GetWidth() - t.space.md - iconW - t.space.sm - chevW;
    // Below zero nothing is picked, and what it says instead isn't a value.
    const TextWeight weight = *value >= 0 ? TextWeight::Semibold : TextWeight::Regular;
    if (hovered && MeasureText(t.type.body, says, nullptr, weight).x > textRoom + 1.f) tooltip = names[shown];
    if (tooltip && hovered) Tooltip(tooltip);

    // A real ImGui popup. Being its own window, it blocks hover and clicks on
    // items behind it, even ones submitted later in the frame. It also closes on
    // an outside click.
    char popupName[24];
    std::snprintf(popupName, sizeof(popupName), "##dd%08X", static_cast<unsigned>(id));

    // Only opens, never toggles, like BeginCombo. A click on the field while open
    // is an outside click, so ImGui already closes it. Toggling here could reopen
    // it at once.
    bool open = ImGui::IsPopupOpen(popupName);
    if (clicked && !open) {
        ImGui::OpenPopup(popupName);
        open = true;
    }

    const float hoverT =
        Ease::OutCubic(Anim::To(SubId(id, 10), hovered ? 1.f : 0.f, t.motion.fast));
    const float openT = Anim::To(SubId(id, 11), open ? 1.f : 0.f, t.motion.fast);
    DrawField(dl, field, openT, hoverT);

    if (!icon.Empty()) {
        const float glyph = t.type.body * 1.1f;
        const float x = bare ? field.GetCenter().x : field.Min.x + t.space.md + glyph * 0.5f;
        DrawIconRef(dl, icon, ImVec2(x, field.GetCenter().y), glyph,
                    iconTint ? iconTint : Col::Mix(t.color.inkFaint, t.color.inkMute, hoverT), 1.15f);
    }
    DrawStringClipped(dl, t.type.body,
                      ImVec2(field.Min.x + t.space.md + iconW, field.GetCenter().y - t.type.body * 0.5f),
                      g_rowOff ? t.color.accent : t.color.ink, says, textRoom, weight);

    // The chevron flips with the open animation. Stroked by hand, which is
    // crisper than an atlas glyph at this size.
    const ImVec2 cc(field.Max.x - t.space.sm - chevW * 0.5f, field.GetCenter().y);
    const float rot = Ease::OutCubic(openT);
    if (!bare) {
        const float a = chevW * 0.30f;
        const float dir = 1.f - 2.f * rot;
        dl->PathClear();
        dl->PathLineTo(ImVec2(cc.x - a, cc.y - a * 0.5f * dir));
        dl->PathLineTo(ImVec2(cc.x, cc.y + a * 0.55f * dir));
        dl->PathLineTo(ImVec2(cc.x + a, cc.y - a * 0.5f * dir));
        dl->PathStroke(Col::Mix(Col::Mix(t.color.inkFaint, t.color.ink, hoverT), t.color.accent, rot), 0,
                       Px(1.6f));
    }

    bool changed = false;
    if (open) {
        const float rowH = t.type.body + t.space.sm * 1.9f;
        const float screenW = ImGui::GetIO().DisplaySize.x;
        const float edge = Px(6.f);

        // At least as wide as the longest entry, so names aren't cut. It may
        // outgrow the field but never the screen.
        float widest = 0.f;
        for (int i = 0; i < count; ++i)
            widest = std::max(widest, MeasureText(t.type.body, names[i], nullptr, TextWeight::Semibold).x);
        const float plateW = std::min(
            std::max(field.GetWidth(), std::ceil(widest + t.space.sm * 2.f + t.space.xs + t.type.body + Px(8.f))),
            screenW - edge * 2.f);
        const float plateLeft = std::clamp(field.Min.x, edge, std::max(edge, screenW - edge - plateW));

        // The plate is capped and long lists scroll inside it. The cap is a share
        // of the viewport, rounded down to a whole row so it never ends mid-entry.
        const float contentH = rowH * static_cast<float>(count) + t.space.xs * 2.f;
        const float maxH = std::max(ImGui::GetIO().DisplaySize.y * 0.45f, rowH * 4.f);
        const float plateH =
            contentH <= maxH
                ? contentH
                : std::floor((maxH - t.space.xs * 2.f) / rowH) * rowH + t.space.xs * 2.f;
        const bool scrolls = plateH < contentH;

        // A margin around the plate for the shadow, since a popup clips to its rect.
        const float margin = Px(14.f);

        // Flip above the field when there is no room below.
        const float screenH = ImGui::GetIO().DisplaySize.y;
        const bool below = field.Max.y + Px(6.f) + plateH < screenH;
        const float plateTop = below ? field.Max.y + Px(6.f) : field.Min.y - Px(6.f) - plateH;

        ImGui::SetNextWindowPos(ImVec2(plateLeft - margin, plateTop - margin));
        ImGui::SetNextWindowSize(ImVec2(plateW + margin * 2.f, plateH + margin * 2.f));

        // ImGui's popup chrome is off and we draw our own. PopupBorderSize, not
        // WindowBorderSize, which a popup never reads. The wrong one leaves a
        // grey square box around the plate.
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.f);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, 0);

        const bool begun = ImGui::BeginPopup(
            popupName, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                           ImGuiWindowFlags_NoScrollWithMouse);

        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        if (begun) {
            // `pdl`, not `dl`. The popup has its own draw list.
            ImDrawList* pdl = ImGui::GetWindowDrawList();
            const ImVec2 listMin = ImGui::GetWindowPos() + ImVec2(margin, margin);
            const ImVec2 listMax = listMin + ImVec2(plateW, plateH);

            // Opaque. Stacked translucent layers over the game turn to mud.
            DropShadow(pdl, listMin, listMax, t.radius.md, t.elev.modal);
            GradientRect(pdl, listMin, listMax, t.color.card, t.color.cardAlt, t.radius.md);
            pdl->AddRect(listMin, listMax, t.color.stroke, t.radius.md, 0, 1.f);

            // A capped list puts its rows in a child for the clip, wheel and
            // scroll. Rows are placed from the child's cursor, which moves with
            // the scroll.
            if (scrolls) {
                ImGui::SetCursorScreenPos(listMin + ImVec2(0.f, t.space.xs));
                ImGui::BeginChild("##ddscroll", ImVec2(plateW, plateH - t.space.xs * 2.f),
                                  ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
                pdl = ImGui::GetWindowDrawList();
                // Rows are pitched exactly, so no ItemSpacing on top.
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 0.f));
            }

            const ImVec2 rowsOrigin =
                scrolls ? ImGui::GetCursorScreenPos() : listMin + ImVec2(0.f, t.space.xs);
            const float rowLeft = listMin.x + Px(4.f);
            const float rowRight = listMax.x - Px(4.f);

            for (int i = 0; i < count; ++i) {
                const ImVec2 rowMin(rowLeft, rowsOrigin.y + rowH * i);
                const ImVec2 rowMax(rowRight, rowsOrigin.y + rowH * (i + 1));

                // A real item, so the click is consumed here and doesn't land
                // behind the popup.
                ImGui::SetCursorScreenPos(rowMin);
                ImGui::PushID(i);
                const ImGuiID optId = ImGui::GetID("##opt");
                focus::Item(optId, rowMin, rowMax, focus::Kind::Body, i == shown);
                const bool pressed =
                    ImGui::InvisibleButton("##opt", rowMax - rowMin) || focus::Pressed(optId);
                const bool over = ImGui::IsItemHovered();
                ImGui::PopID();

                // Below zero nothing is picked yet, and the field says something of its own.
                const bool isCurrent = i == shown && *value >= 0;
                if (over) pdl->AddRectFilled(rowMin, rowMax, Col::White(0.06f), t.radius.sm);

                const ImVec2 rowCentre((rowMin.x + rowMax.x) * 0.5f, (rowMin.y + rowMax.y) * 0.5f);
                DrawStringClipped(pdl, t.type.body,
                                  ImVec2(rowMin.x + t.space.sm,
                                         TextTopForCentre(t.type.body, rowCentre.y)),
                                  isCurrent ? t.color.ink : t.color.inkMute, names[i],
                                  (rowMax.x - rowMin.x) - t.space.sm * 2.f - t.space.xs - t.type.body,
                                  isCurrent ? TextWeight::Semibold : TextWeight::Regular);

                if (isCurrent) {
                    DrawIconCentred(pdl, Icon::Check,
                                    ImVec2(rowMax.x - t.space.sm - t.type.body * 0.5f,
                                           rowCentre.y),
                                    t.type.body, t.color.accent, 1.2f);
                }

                if (pressed) {
                    if (*value != i) {
                        *value = i;
                        changed = true;
                    }
                    ImGui::CloseCurrentPopup();
                }

                // Scroll to the current entry, only on the frame it appears or it
                // fights the wheel.
                if (isCurrent && scrolls && ImGui::IsWindowAppearing())
                    ImGui::SetScrollHereY(0.5f);
            }

            if (scrolls) {
                ImGui::PopStyleVar();
                // Sits in the plate's 4px inset, the only clear gutter.
                OverlayScrollbar();
                ImGui::EndChild();
            }

            ImGui::EndPopup();
        }
    }

    return changed;
}

}   // namespace

float DropdownFieldWidth(const char* text, bool hasIcon) {
    const Theme& t = T();
    // Matches the text clip in DropdownAt, plus a little air before the chevron.
    return std::ceil(t.space.md + (hasIcon ? DropdownIconWidth() : 0.f) +
                     MeasureText(t.type.body, Tr(text), nullptr, TextWeight::Semibold).x +
                     t.space.xs + t.space.sm + t.type.body * 1.2f);
}

bool Dropdown(const char* label, int* value, const char* const* names, int count) {
    const Theme& t = T();
    if (count <= 0 || !names || !value) return false;

    // Grows to show the whole selection, into any room the label leaves. A long
    // label keeps half the row, and so does a locked one for its reason.
    // BeginRow adds lg and the field ends md short of the row, hence the difference.
    const float rowW = ImGui::GetContentRegionAvail().x;
    const float actionRoom = RowActionRoom();
    const float labelW = RowIconRoom(t.type.h2) + RowKeysRoom(g_rowKeys) +
                         MeasureText(t.type.h2, TrLabel(label).c_str(), nullptr, TextWeight::Medium).x;
    const float room = rowW - labelW - t.space.lg * 2.f - t.space.sm - Px(1.f) - actionRoom;
    const float spare = g_lockReason ? 0.f : room;
    // In a narrow row the label keeps its room and the field takes what's left of it.
    const float least = std::min(Px(180.f), std::max(room, Px(96.f)));
    const float fieldW = std::clamp(
        DropdownFieldWidth(names[std::clamp(*value, 0, count - 1)]) - (t.space.lg - t.space.md), least,
        std::max({least, rowW * 0.5f - actionRoom, spare}));
    const char* help = nullptr;
    const float height = HelpedRowHeight(fieldW + actionRoom, help);

    Row r;
    if (!BeginRow(label, height, fieldW + actionRoom, r, /*clickableRow=*/false)) return false;
    r.help = help;

    g_rowResetPressed |= RowLabel(r, label, g_rowOff);

    const float cy = r.bb.GetCenter().y;
    const float fieldH = ControlHeight() * 0.92f;
    const ImRect field(ImVec2(r.controlLeft, cy - fieldH * 0.5f),
                       ImVec2(r.bb.Max.x - t.space.md - actionRoom, cy + fieldH * 0.5f));

    const bool changed = DropdownAt(r.id, r.dl, field, value, names, count, /*tooltip=*/nullptr, {},
                                    0, /*keyOpens=*/g_rowAction.Empty());
    DrawRowAction(r, cy);
    return changed;
}

bool DropdownField(const char* id, int* value, const char* const* names, int count, float width,
                   const char* tooltip, IconRef icon, ImU32 iconTint, const char* shown) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    g_rowFocused = false;
    if (w->SkipItems || count <= 0) return false;

    const float fieldW = width > 0.f ? width : ImGui::GetContentRegionAvail().x;
    // Same height as the row form's field.
    const float fieldH = FieldHeight();

    const ImRect field(w->DC.CursorPos, w->DC.CursorPos + ImVec2(fieldW, fieldH));
    ImGui::ItemSize(field);
    const ImGuiID gid = w->GetID(id);
    g_rowFocused = focus::Item(gid, field.Min, field.Max, focus::Kind::Body);

    return DropdownAt(gid, w->DrawList, field, value, names, count, tooltip, icon, iconTint, true,
                      shown);
}

bool DropdownField(const char* id, int* value, const std::vector<std::string>& names, float width,
                   const char* tooltip) {
    std::vector<const char*> ptrs;
    ptrs.reserve(names.size());
    for (const auto& s : names) ptrs.push_back(s.c_str());
    return DropdownField(id, value, ptrs.data(), static_cast<int>(ptrs.size()), width, tooltip);
}

bool Dropdown(const char* label, int* value, const std::vector<std::string>& names) {
    std::vector<const char*> ptrs;
    ptrs.reserve(names.size());
    for (const auto& s : names) ptrs.push_back(s.c_str());
    return Dropdown(label, value, ptrs.data(), static_cast<int>(ptrs.size()));
}

// Text field. ImGui::InputText is only used for IME, selection, clipboard and
// undo. Its frame is hidden and every visible pixel is ours.
namespace {

// Extra InputText behaviour on top of the string resize. Lets TextField and
// CommandField share one field body.
struct FieldExtras {
    ImGuiInputTextFlags flags = 0;
    ImGuiInputTextCallback callback = nullptr;
    void* user = nullptr;
    // A clear button at the right end while there is text.
    bool clear = false;
    // What the text found, before the clear button.
    const char* note = nullptr;
    // The label goes inside the field at its left end and the text at its right one, `width` wide.
    bool inside = false;
    float width = 0.f;
};

struct FieldCallbackCtx {
    std::string* value = nullptr;
    ImGuiInputTextCallback forward = nullptr;
    void* user = nullptr;
};

int FieldCallback(ImGuiInputTextCallbackData* d) {
    auto* c = static_cast<FieldCallbackCtx*>(d->UserData);
    if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        c->value->resize(static_cast<size_t>(d->BufTextLen));
        d->Buf = c->value->data();
        return 0;
    }
    if (!c->forward) return 0;

    // The caller's callback expects its own user data, so swap it in and back.
    void* saved = d->UserData;
    d->UserData = c->user;
    const int r = c->forward(d);
    d->UserData = saved;
    return r;
}

bool FieldCore(const char* label, std::string* value, const char* placeholder, bool password,
               IconRef icon, const FieldExtras& extra) {
    const Theme& t = T();
    const float height = ControlHeight();

    ImGuiWindow* w = ImGui::GetCurrentWindow();
    g_rowFocused = false;
    g_rowPart = RowPart::Rest;
    if (w->SkipItems) return false;

    // We draw the label above the field. InputText would draw it to the right of
    // the frame, past the card edge. A "##"-only label draws nothing.
    // LabelEnd returns null when there is no "##", not the terminator.
    const char* suffix = LabelEnd(label);
    const char* visibleEnd = suffix ? suffix : label + std::strlen(label);
    const bool above = visibleEnd != label && !extra.inside;
    const ImGuiID id = w->GetID(label);
    const float rowTop = w->DC.CursorPos.y;
    // A value that was set, not a search or a command.
    const bool set = above || extra.inside;
    if (above) {
        g_rowPaired = false;
        g_rowLeast = 0.f;
        const std::string visible(label, visibleEnd);
        const float iconRoom = RowIconRoom(t.type.small);
        const ImVec2 iconAt = ImGui::GetCursorScreenPos();
        if (iconRoom > 0.f) ImGui::Indent(iconRoom);
        const ImVec2 nameAt = ImGui::GetCursorScreenPos();
        Faint(visible.c_str());
        if (DrawReset(w->DrawList, id, nameAt.x + MeasureText(t.type.small, Tr(visible.c_str())).x,
                      nameAt.y + SmallLineHeight() * 0.5f, g_rowOff))
            g_rowResetPressed = true;
        if (g_lockReason) {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float lineH = t.type.small * kDescLeading;
            DrawLockLine(w->DrawList, at, ImGui::GetContentRegionAvail().x);
            ImGui::Dummy(ImVec2(0.f, lineH));
        }
        if (iconRoom > 0.f) {
            ImGui::Unindent(iconRoom);
            DrawRowIcon(w->DrawList, ImVec2(iconAt.x, iconAt.y + SmallLineHeight() * 0.5f),
                        t.type.small, t.color.inkFaint);
        }
        ImGui::Dummy(ImVec2(0.f, t.space.xs * 0.5f));
    }
    MarkLockDim(w->DrawList);

    const ImVec2 size(extra.inside ? extra.width : ImGui::GetContentRegionAvail().x, height);
    const ImVec2 pos = w->DC.CursorPos;
    ImDrawList* dl = w->DrawList;

    g_rowFocused = focus::Item(id, pos, pos + size, focus::Kind::Field);
    const bool active = ImGui::GetActiveID() == id;
    const float focusT = Ease::OutCubic(Anim::To(SubId(id, 0), active ? 1.f : 0.f, t.motion.fast));
    // Check the hovered window too. A bare rect test says yes when a popup or
    // another panel lies over the field.
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    const bool hovered = g.HoveredWindow == w && ImGui::IsMouseHoveringRect(pos, pos + size);
    const float hoverT = Anim::To(SubId(id, 1), hovered ? 1.f : 0.f, t.motion.fast);

    // Our field, drawn first, under InputText.
    DrawField(dl, ImRect(pos, pos + size), focusT, hoverT);

    const float iconSize = icon.Empty() ? 0.f : t.type.body * 1.3f;
    float textLeft = t.space.md + (icon.Empty() ? 0.f : iconSize + t.space.sm);

    if (!icon.Empty()) {
        // The icon follows the focus colour like the border does.
        DrawIconRef(dl, icon,
                    ImVec2(pos.x + t.space.md + iconSize * 0.5f, pos.y + size.y * 0.5f),
                    iconSize, Col::Mix(t.color.inkFaint, t.color.accent, focusT), 1.15f);
    }

    // Shared by InputText and the placeholder. TextTopForCentre so the text lines
    // up with the icon. Em-box centring sits low.
    const float cy = pos.y + size.y * 0.5f;
    const float textTop = TextTopForCentre(t.type.body, cy);

    if (extra.inside) {
        const std::string name = TrLabel(label);
        const float nameW = MeasureText(t.type.small, name.c_str()).x;
        DrawStringClipped(dl, t.type.small,
                          ImVec2(pos.x + t.space.md, TextTopForCentre(t.type.small, cy)),
                          t.color.inkFaint, name.c_str(), size.x * 0.6f);
        // InputText can't align its text, so the padding does. The spare pixel is the caret's.
        const float textW = MeasureText(t.type.body, value->c_str(), nullptr, TextWeight::Semibold).x;
        textLeft = std::max(size.x - t.space.md - textW - Px(1.f),
                            t.space.md + std::min(nameW, size.x * 0.6f) + t.space.sm);
    }

    ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, 0);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, 0);
    ImGui::PushStyleColor(ImGuiCol_Text, t.color.ink);
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, Col::Alpha(t.color.accent, 0.35f));

    // ImGui lays out a FontPixels(body) box while `textTop` is for a body-tall
    // box. The same half-leading DrawString applies converts between them, so
    // typed text and placeholder land on the same pixel.
    const float halfLeading = (FontPixels(t.type.body) - t.type.body) * 0.5f;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2(textLeft, std::max(textTop - halfLeading - pos.y, 0.f)));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, t.radius.md);

    // InputText draws with the current font, so push the body size.
    ImGui::PushFont(render::Fonts::At(t.type.body, set ? render::Weight::SemiBold : render::Weight::Regular),
                    FontPixels(t.type.body));

    ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackResize | extra.flags;
    if (password) flags |= ImGuiInputTextFlags_Password;

    // Prefixed so ImGui draws no label. Nothing is persisted under this id.
    const std::string inputId = std::string("##") + label;

    FieldCallbackCtx ctx{value, extra.callback, extra.user};

    // Enter on the ring starts typing. The same Enter is gone by the frame the field takes it.
    if (focus::Pressed(id)) ImGui::SetKeyboardFocusHere();
    // The text stops short of the clear button, so a long line never runs under it.
    const bool clears = extra.clear && !password && !value->empty();
    const float noteW = clears && extra.note && *extra.note ? MeasureText(t.type.small, extra.note).x : 0.f;
    const float ends = clears ? size.y + (noteW > 0.f ? noteW + t.space.sm : 0.f) : 0.f;
    ImGui::SetNextItemWidth(std::max(size.x - ends, size.y));
    bool changed = ImGui::InputText(inputId.c_str(), value->data(), value->capacity() + 1,
                                          flags, &FieldCallback, &ctx);

    ImGui::PopFont();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(5);

    if (value->empty() && !active && placeholder && *placeholder) {
        DrawString(dl, t.type.body, ImVec2(pos.x + textLeft, textTop), t.color.inkFaint,
                   Tr(placeholder));
    }

    if (clears) {
        const ImVec2 fmax = pos + size;
        const ImVec2 zmin(fmax.x - size.y, pos.y);
        if (noteW > 0.f)
            DrawString(dl, t.type.small, ImVec2(zmin.x - noteW, TextTopForCentre(t.type.small, cy)),
                       t.color.inkFaint, extra.note);
        const bool over = ImGui::IsMouseHoveringRect(zmin, fmax) &&
                          ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows |
                                                 ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);

        // Stroked by hand like Dropdown's chevron.
        const ImVec2 c(zmin.x + size.y * 0.5f, pos.y + size.y * 0.5f);
        const float arm = size.y * 0.16f;
        const ImU32 ink = over ? t.color.ink : t.color.inkFaint;
        dl->AddLine(ImVec2(c.x - arm, c.y - arm), ImVec2(c.x + arm, c.y + arm), ink, Px(1.4f));
        dl->AddLine(ImVec2(c.x - arm, c.y + arm), ImVec2(c.x + arm, c.y - arm), ink, Px(1.4f));

        if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            value->clear();
            // An active InputText owns a copy of the text and would write it back.
            // Deactivating makes it re-read the string.
            ImGui::ClearActiveID();
            changed = true;
        }
    }

    // A labelled field is a settings row, so it gets the same gap below as
    // BeginRow. ItemSize, not Dummy, so IsItemHovered still means the field.
    // Unlabelled fields are inline ones that lay themselves out, and so are cells.
    if (above) {
        // The help goes under the field, where a form puts it. A locked field shows its reason
        // over the field instead.
        if (g_rowHelp && !g_lockReason) {
            const char* help = Tr(g_rowHelp);
            WrappedText(dl, help, t.type.small, ImVec2(pos.x, w->DC.CursorPos.y), size.x,
                        t.color.inkFaint, TextWeight::Regular, kDescLeading);
            ImGui::ItemSize(
                ImVec2(0.f, WrappedTextHeight(help, t.type.small, size.x, kDescLeading)));
            g_rowHelpShown = true;
        }
        g_rowNatural = w->DC.CursorMaxPos.y - rowTop;
        ImGui::ItemSize(ImVec2(0.f, RowGapExtra()));
        NoteTrailingGap(T().space.md);
    }

    return changed;
}

}  // namespace

bool TextField(const char* label, std::string* value, const char* placeholder, bool password,
               IconRef icon, bool clearable) {
    FieldExtras extra;
    extra.clear = clearable;
    return FieldCore(label, value, placeholder, password, icon, extra);
}

bool TextCell(const char* label, std::string* value, float width) {
    FieldExtras extra;
    extra.flags = ImGuiInputTextFlags_AutoSelectAll;
    extra.inside = true;
    extra.width = width;
    return FieldCore(label, value, "", false, {}, extra);
}

float TextCellWidth(const char* label, const char* value) {
    const Theme& t = T();
    return t.space.md * 2.f + MeasureText(t.type.small, TrLabel(label).c_str()).x + t.space.sm +
           std::max(MeasureText(t.type.body, value, nullptr, TextWeight::Semibold).x, Px(32.f)) + Px(1.f);
}

// The command line. Tab and the arrow keys are handled inside InputText's
// callback. While the field is active ImGui owns a copy of the text, so
// replacing the string from outside would be overwritten next frame.
namespace {

struct CommandFieldCtx {
    const CommandFieldHooks* hooks = nullptr;
};

int CommandFieldCallback(ImGuiInputTextCallbackData* d) {
    auto* c = static_cast<CommandFieldCtx*>(d->UserData);
    if (!c || !c->hooks) return 0;

    const auto replace = [d](const std::string& text) {
        if (static_cast<int>(text.size()) + 1 > d->BufSize) return;
        d->DeleteChars(0, d->BufTextLen);
        if (!text.empty()) d->InsertChars(0, text.c_str());
    };

    if (d->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        if (!c->hooks->complete) return 0;
        const std::string current(d->Buf, static_cast<size_t>(std::max(d->BufTextLen, 0)));
        if (const std::optional<std::string> next = c->hooks->complete(current)) replace(*next);
        return 0;
    }

    if (d->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
        if (!c->hooks->recall) return 0;
        const int direction = d->EventKey == ImGuiKey_UpArrow ? -1 : 1;
        if (const std::optional<std::string> next = c->hooks->recall(direction)) replace(*next);
        return 0;
    }
    return 0;
}

}  // namespace

bool CommandField(const char* id, std::string* value, const char* placeholder,
                  const CommandFieldHooks& hooks, bool focus, IconRef icon) {
    // Before the item. SetKeyboardFocusHere targets the next one submitted.
    if (focus) ImGui::SetKeyboardFocusHere();

    CommandFieldCtx ctx{&hooks};
    FieldExtras extra;
    extra.flags = ImGuiInputTextFlags_EnterReturnsTrue |
                  ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_CallbackHistory;
    extra.callback = &CommandFieldCallback;
    extra.user = &ctx;

    // With EnterReturnsTrue the return means submitted, not changed.
    return FieldCore(id, value, placeholder, /*password=*/false, icon, extra);
}

// An empty card shows only its empty state, unless a filter emptied it and the
// user still needs to clear it. See widgets.h.
bool CardFilter(const char* id, std::string* value, const char* placeholder, bool haveRows) {
    if (!haveRows && value->empty()) return false;
    SearchField(id, value, placeholder);
    return true;
}

bool SearchField(const char* id, std::string* value, const char* placeholder, const char* note) {
    FieldExtras extra;
    extra.clear = true;
    extra.note = note;
    return FieldCore(id, value, placeholder, /*password=*/false, icons::Search, extra);
}

}  // namespace xt::novus
