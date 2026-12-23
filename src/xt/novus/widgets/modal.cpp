// The modal dialog. See the note above ModalResult in widgets.h.

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <string>
#include <vector>

#include "xt/novus/brand.h"
#include "xt/novus/chrome.h"
#include "xt/novus/color.h"
#include "xt/novus/focus.h"
#include "xt/novus/icons.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus {
namespace {

// Wide enough for two buttons on one line and for a sentence to wrap into two or
// three lines rather than eight.
constexpr float kWidthRef = 380.f;
constexpr float kTileRef = 34.f;

// A stack because nothing stops a dialog being opened from inside a dialog.
struct OpenModal {
    float pad = 0.f;
};

std::vector<OpenModal> g_stack;

// A modal's id is hashed from its string alone, with no window in it.
// ImGui's popup ids depend on the window they are made in, and dialogs here are
// usually opened from one window (a list child, a card header) and drawn in another.
// With ImGui's ids the open and the draw never match and the dialog never shows.
// The popup window is already keyed by name across the context, so this only makes
// the open state agree with it. Ids must be unique per page.
[[nodiscard]] ImGuiID ModalId(const char* id) { return ImHashStr(id ? id : ""); }

}  // namespace

void ModalOpen(const char* id) { ImGui::OpenPopup(ModalId(id)); }

bool ModalIsOpen(const char* id) {
    return ImGui::IsPopupOpen(ModalId(id), ImGuiPopupFlags_None);
}

namespace {
// Set for the one ModalBegin call ModalBeginBranded makes.
bool g_brandHeader = false;
}  // namespace

bool ModalBeginBranded(const char* id, const char* lead, float width) {
    g_brandHeader = true;
    const bool open = ModalBegin(id, lead, {}, Tile::Blue, width);
    g_brandHeader = false;
    return open;
}

bool ModalBegin(const char* id, const char* title, IconRef icon, Tile tone, float width) {
    const Theme& t = T();
    if (width <= 0.f) width = Px(kWidthRef);
    const float pad = t.space.lg;

    // Checked before anything is staged. A SetNextWindowPos left over by a closed
    // dialog would land on whatever window opens next.
    if (!ImGui::IsPopupOpen(ModalId(id), ImGuiPopupFlags_None)) return false;

    // Centred every frame because the dialog can't be dragged and the viewport can
    // resize under it.
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(width, 0.f), ImGuiCond_Always);

    // ImGui's own dim, since it also blocks clicks on what is underneath.
    // Assigned, not pushed. ImGui draws the dim at the end of the frame, after any
    // push has been popped, so a pushed colour never shows.
    ImGui::GetStyle().Colors[ImGuiCol_ModalWindowDimBg] =
        ImGui::ColorConvertU32ToFloat4(Col::Alpha(t.color.veil, 0.72f));

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
    // Popup border size, not window border size. Begin picks by flags, and the wrong
    // one leaves a grey square box around the rounded card.
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, t.radius.lg);

    // Not BeginPopupModal, which would hash the id against the current window again.
    // This is the rest of that function with our id.
    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_Popup | ImGuiWindowFlags_Modal;

    if (!ImGui::Begin(id, nullptr, kFlags)) {
        // Begin has already pushed the popup stack, so this path still owes EndPopup.
        ImGui::EndPopup();
        ImGui::PopStyleVar(3);
        return false;
    }

    // The card is drawn in ModalEnd into channel 0. With AlwaysAutoResize the size
    // isn't known until the content is in, and painting from last frame's size
    // would leave the first frame wrong.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);

    g_stack.push_back(OpenModal{pad});

    const float tile = Px(kTileRef);
    const ImVec2 head = ImGui::GetCursorScreenPos();
    const bool hasIcon = !icon.Empty();
    // The live region, in case ImGui clamps the window narrower than asked.
    const float inner = ImGui::GetContentRegionAvail().x;

    if (g_brandHeader) {
        // The mark, with the lead in small type over the mod's title.
        const float chip = Px(44.f);
        DrawBrandChip(dl, ImVec2(head.x + chip * 0.5f, head.y + chip * 0.5f), chip);
        const float x = head.x + chip + t.space.md;
        DrawString(dl, t.type.small, ImVec2(x, head.y + Px(2.f)), t.color.inkMute, core::Tr(title));
        brand::DrawTitle(dl, ImVec2(x, head.y + chip - t.type.h1 * 0.6f), t.type.h1,
                         std::max(inner - chip - t.space.md, Px(40.f)));
        ImGui::Dummy(ImVec2(inner, chip));
        Spacer(t.space.md);
        return true;
    }

    if (hasIcon)
        DrawIconTile(dl, head, head + ImVec2(tile, tile), tone, icon, t.radius.md);

    const float textX = head.x + (hasIcon ? tile + t.space.sm : 0.f);
    const float textW = std::max(inner - (hasIcon ? tile + t.space.sm : 0.f), Px(40.f));
    {
        DisplayFace face;
        DrawStringClipped(dl, t.type.h1,
                          ImVec2(textX, TextTopForCentre(t.type.h1, head.y + tile * 0.5f,
                                                         TextWeight::Semibold)),
                          t.color.ink, core::Tr(title), textW, TextWeight::Semibold);
    }

    ImGui::Dummy(ImVec2(inner, tile));
    Spacer(t.space.md);
    return true;
}

void ModalEnd() {
    if (g_stack.empty()) return;
    g_stack.pop_back();

    const Theme& t = T();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImDrawList* dl = w->DrawList;

    const ImVec2 min = w->Pos;
    const ImVec2 max = w->Pos + w->Size;

    dl->ChannelsSetCurrent(0);

    // The shadow falls outside the window rect, so the clip has to be lifted.
    dl->PushClipRectFullScreen();
    DropShadow(dl, min, max, t.radius.lg, t.elev.modal);
    dl->PopClipRect();

    // Opaque, not glass. Glass only reads as a surface over a known ground, and
    // behind a dialog it could be any page.
    GradientRect(dl, min, max, Col::Opaque(t.color.card), Col::Opaque(t.color.cardAlt),
                 t.radius.lg);
    dl->AddRect(min, max, Col::Alpha(t.color.accent, 0.28f), t.radius.lg, 0, Px(1.f));
    dl->AddLine(ImVec2(min.x + t.radius.lg, min.y + Px(1.f)),
                ImVec2(max.x - t.radius.lg, min.y + Px(1.f)), Col::White(0.06f), Px(1.f));

    dl->ChannelsMerge();

    ImGui::EndPopup();
    ImGui::PopStyleVar(3);
}

ModalResult ModalFooter(const char* confirmLabel, bool danger, bool blocked) {
    const Theme& t = T();
    const float gap = t.space.sm;
    const float row = ImGui::GetContentRegionAvail().x;

    // Confirm is the wider button and sits on the right, near where the pointer
    // already is.
    const float confirmW = (row - gap) * 0.58f;
    const float cancelW = row - gap - confirmW;

    ModalResult result = ModalResult::None;

    if (Button("Cancel", ButtonStyle::Subtle, ImVec2(cancelW, 0.f))) result = ModalResult::Cancel;
    ImGui::SameLine(0.f, gap);

    const int first = DimBegin();
    const bool hit = Button(confirmLabel, danger ? ButtonStyle::Danger : ButtonStyle::Primary,
                            ImVec2(confirmW, 0.f), danger ? icons::Warning : icons::Success);
    if (blocked) DimEnd(first, 0.45f);
    if (hit && !blocked) result = ModalResult::Confirm;

    // Enter confirms only while a field is being typed in. Otherwise Enter belongs
    // to the focus ring, and pressing it on Cancel would confirm too.
    // Top-most dialog only. ImGui still submits an outer dialog's content, so with
    // two up both footers would see the press. RootWindow so a footer in a child
    // still counts.
    const ImGuiWindow* w = ImGui::GetCurrentWindow();
    const bool topMost = w && ImGui::GetTopMostPopupModal() == w->RootWindow;
    if (topMost && !blocked && ImGui::GetIO().WantTextInput &&
        (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
         ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
        result = ModalResult::Confirm;
    }
    if (topMost && result == ModalResult::None && focus::TakeBack()) result = ModalResult::Cancel;

    if (result != ModalResult::None) ImGui::CloseCurrentPopup();
    return result;
}

ModalResult ConfirmModal(const char* id, const char* title, const char* body,
                         const char* confirmLabel, bool danger, IconRef icon) {
    const Theme& t = T();
    ModalResult result = ModalResult::None;

    const IconRef mark = icon.Empty() ? (danger ? icons::Warning : icons::Hint) : icon;
    if (!ModalBegin(id, title, mark, danger ? Tile::Rose : Tile::Blue)) return result;

    if (body && body[0]) {
        MutedWrapped(body);
        Spacer(t.space.md);
    }
    result = ModalFooter(confirmLabel, danger);

    ModalEnd();
    return result;
}

ModalResult PromptModal(const char* id, const char* title, const char* body, std::string* value,
                        const char* placeholder, const char* confirmLabel, bool danger,
                        IconRef icon, bool allowEmpty) {
    const Theme& t = T();
    ModalResult result = ModalResult::None;
    if (!value) return result;

    const IconRef mark = icon.Empty() ? icons::Save : icon;
    if (!ModalBegin(id, title, mark, danger ? Tile::Rose : Tile::Blue)) return result;

    if (body && body[0]) {
        MutedWrapped(body);
        Spacer(t.space.sm);
    }

    // Requested before the field is submitted. After it, focus would land on
    // Cancel.
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    TextField("##value", value, placeholder, /*password=*/false, {}, /*clearable=*/true);

    Spacer(t.space.md);
    result = ModalFooter(confirmLabel, danger, /*blocked=*/!allowEmpty && value->empty());

    ModalEnd();
    return result;
}

int detail::ResetModalStack() {
    const int left = static_cast<int>(g_stack.size());
    g_stack.clear();
    return left;
}

}  // namespace xt::novus
