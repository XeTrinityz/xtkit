#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "xt/novus/anim.h"
#include "xt/novus/brand.h"
#include "xt/novus/chrome.h"
#include "xt/novus/color.h"
#include "xt/novus/icons.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus {
namespace {

struct OpenPanel {
    bool scrollable;
};

std::vector<OpenPanel> g_panelStack;
TitlebarState g_titlebar;

// How far each movable panel has been dragged from its home, by window id. The
// panel is placed from this every frame, so it follows a resolution change.
ImGuiStorage g_dragOffsets;

ImVec2 DragOffset(ImGuiID window) {
    return ImVec2(g_dragOffsets.GetFloat(ImHashStr("##offx", 0, window), 0.f),
                  g_dragOffsets.GetFloat(ImHashStr("##offy", 0, window), 0.f));
}

void SetDragOffset(ImGuiID window, ImVec2 offset) {
    g_dragOffsets.SetFloat(ImHashStr("##offx", 0, window), offset.x);
    g_dragOffsets.SetFloat(ImHashStr("##offy", 0, window), offset.y);
}

// A window that fits stays wholly on screen, even after the resolution drops. One that doesn't keeps its title bar
// on screen, since that's the only handle to drag it back with.
ImVec2 ClampOnScreen(ImVec2 pos, ImVec2 size) {
    const ImVec2 vp = ImGui::GetIO().DisplaySize;
    const float grip = Px(120.f);
    const float x = size.x <= vp.x ? std::clamp(pos.x, 0.f, vp.x - size.x)
                                   : std::clamp(pos.x, grip - size.x, std::max(vp.x - grip, grip - size.x));
    const float y = size.y <= vp.y ? std::clamp(pos.y, 0.f, vp.y - size.y)
                                   : std::clamp(pos.y, 0.f, std::max(vp.y - TitlebarHeight(), 0.f));
    return ImVec2(x, y);
}

// NoMove on purpose. With NoTitleBar ImGui drags from anywhere in the window, so the titlebar
// drag is done by hand instead.
constexpr ImGuiWindowFlags kBaseFlags = ImGuiWindowFlags_NoTitleBar |
                                        ImGuiWindowFlags_NoBackground |
                                        ImGuiWindowFlags_NoScrollbar |
                                        ImGuiWindowFlags_NoCollapse |
                                        ImGuiWindowFlags_NoScrollWithMouse |
                                        ImGuiWindowFlags_NoMove;

constexpr float kTitlebarRef = 52.f;
constexpr float kWinButtonWRef = 32.f;
constexpr float kWinButtonHRef = 32.f;

constexpr float kGridPitchRef = 64.f;

constexpr float kShellWRef = 1180.f;
constexpr float kShellHRef = 640.f;

// The room the window keeps off the screen's edges.
constexpr float kShellMarginRef = 48.f;

// The smallest the shell gets on a tiny viewport. Below this it just clips.
constexpr float kShellMinWRef = 420.f;
constexpr float kShellMinHRef = 300.f;

}  // namespace

float TitlebarHeight() { return Px(kTitlebarRef); }

const TitlebarState& Titlebar() { return g_titlebar; }

ImVec2 DefaultPanelSize() {
    const ImVec2 vp = ImGui::GetIO().DisplaySize;
    // A fixed size, not a share of the screen. Px() already follows the display.
    const float margin = Px(kShellMarginRef);
    const float w = std::max(std::min(Px(kShellWRef), vp.x - margin), Px(kShellMinWRef));
    const float h = std::max(std::min(Px(kShellHRef), vp.y - margin), Px(kShellMinHRef));
    return ImVec2(w, h);
}

namespace {

// A radial gradient lit from above the top edge with a faint grid over it.

void DrawShellSurface(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding) {
    const Theme& t = T();

    // Opaque, since game art moving behind the shell reads as an unfinished window.
    const ColorStop stops[] = {
        {0.f, Col::Opaque(t.color.surface)},
        {0.55f, Col::Opaque(t.color.surfaceAlt)},
        {1.f, Col::Opaque(t.color.veil)},
    };
    RadialGradientRect(dl, min, max, ImVec2(0.5f, -0.1f), ImVec2(1.2f, 1.2f), stops,
                       IM_ARRAYSIZE(stops), rounding);

    // The grid is inset past the corner radius, since ImGui cannot clip to a
    // rounded path. Its lines stay one pixel at any scale.
    if (t.fx.grid > 0.01f) {
        const float pitch = Px(kGridPitchRef);
        const ImVec2 gmin(min.x + rounding, min.y + rounding);
        const ImVec2 gmax(max.x - rounding, max.y - rounding);
        if (gmax.x > gmin.x && gmax.y > gmin.y && pitch > 2.f) {
            const ImU32 line = Col::Alpha(t.color.grid, t.fx.grid);
            dl->PushClipRect(gmin, gmax, true);
            for (float x = min.x + pitch; x < gmax.x; x += pitch) {
                dl->AddLine(ImVec2(std::round(x), gmin.y), ImVec2(std::round(x), gmax.y), line,
                            1.f);
            }
            for (float y = min.y + pitch; y < gmax.y; y += pitch) {
                dl->AddLine(ImVec2(gmin.x, std::round(y)), ImVec2(gmax.x, std::round(y)), line,
                            1.f);
            }
            dl->PopClipRect();
        }
    }

    // The shell's own edge keeps it from bleeding into a dark scene behind it.
    dl->AddRect(min, max, t.color.strokeSoft, rounding, 0, 1.f);
}

// No window shadow on purpose. Over moving game art a wide soft shadow reads as a smudge. The
// shell separates by its edge and fill, and so do toasts. Cards keep DropShadow since they sit on
// a known ground, and a toast takes one when it has to go over the menu.

// Returns the x of the leftmost window button, so the drag region can stop
// before it instead of guessing at a fixed inset.
float DrawWindowButtons(ImDrawList* dl, ImVec2 min, ImVec2 max, float barH, bool* open,
                        bool minimisable, bool* collapsed) {
    const Theme& t = T();
    const float bw = Px(kWinButtonWRef);
    const float bh = Px(kWinButtonHRef);
    const float gap = t.space.xs;

    float right = max.x - t.space.md;
    const ImVec2 mouse = ImGui::GetIO().MousePos;

    // Inert while a modal is up. They are hit-tested by hand, so ImGui's modal blocking doesn't
    // reach them. They still draw.
    const bool interactive = ImGui::GetTopMostPopupModal() == nullptr;
    const bool clicked = interactive && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    float leftmost = max.x;

    // `glyph` is per button because the atlas close X has baked margin and needs a bigger box to
    // match the drawn minus.
    auto glyphButton = [&](unsigned salt, const IconRef& icon, float glyph, bool destructive) {
        const ImRect hit(ImVec2(right - bw, min.y + (barH - bh) * 0.5f),
                         ImVec2(right, min.y + (barH + bh) * 0.5f));
        const bool over = interactive && hit.Contains(mouse);

        const ImGuiID id = ImGui::GetCurrentWindow()->GetID(static_cast<int>(salt));
        const float hoverT = Ease::OutCubic(Anim::To(id, over ? 1.f : 0.f, t.motion.fast));
        if (hoverT > 0.01f) {
            // Close fills with rose on hover, the one warning before the click.
            dl->AddRectFilled(hit.Min, hit.Max,
                              destructive ? Col::Alpha(t.color.danger, 0.85f * hoverT)
                                          : Col::White(0.06f * hoverT),
                              t.radius.sm);
        }
        // A little brighter than inkFaint, so the buttons read as live at rest.
        const ImU32 rest = Col::Mix(t.color.inkFaint, t.color.inkMute, 0.45f);
        DrawIconRef(dl, icon, hit.GetCenter(), glyph,
                    destructive ? Col::Mix(t.color.inkMute, Col::White(), hoverT)
                                : Col::Mix(rest, Col::Mix(t.color.inkMute, t.color.ink, 0.28f),
                                           hoverT),
                    1.2f);

        leftmost = std::min(leftmost, hit.Min.x);
        right -= bw + gap;
        return over && clicked;
    };

    if (open && glyphButton(0xC105E, icons::Close, Px(17.f), /*destructive=*/true)) {
        *open = false;
    }
    if (minimisable && collapsed && glyphButton(0x31171, icons::Minimise, Px(11.f), false)) {
        *collapsed = !*collapsed;
    }
    return leftmost;
}

float DrawTitlebar(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* title, bool* open,
                   const PanelFlags& flags, bool* collapsed) {
    const Theme& t = T();
    const float barH = TitlebarHeight();
    const ImVec2 barMax(max.x, min.y + barH);

    // The bar has no fill of its own. One hairline separates it from the page.

    // Buttons first, since they bound the drag region and the title's room.
    const float buttonsLeft =
        DrawWindowButtons(dl, min, max, barH, flags.closable ? open : nullptr, flags.minimisable,
                          collapsed);

    float x = min.x + t.space.lg;
    const float cy = min.y + barH * 0.5f;

    if (flags.branded) {
        const float chip = Px(32.f);
        DrawBrandChip(dl, ImVec2(x + chip * 0.5f, cy), chip);
        x += chip + t.space.md;
    }

    const float itemsLeft = buttonsLeft;

    const float titleRoom = std::max(itemsLeft - t.space.md - x, Px(40.f));
    float used = 0.f;
    if (flags.branded) {
        // The mod's title, drawn the same way in both layouts.
        used = brand::DrawTitle(dl, ImVec2(x, cy), t.type.title, titleRoom);
    } else {
        DisplayFace face;
        used = DrawStringClipped(dl, t.type.title,
                                 ImVec2(x, TextTopForCentre(t.type.title, cy, TextWeight::Semibold)),
                                 t.color.ink, title, titleRoom, TextWeight::Semibold);
    }

    g_titlebar = {x + used, false};

    // The caption rides after the title on the same baseline, in faint text.
    // On its own line it would double the bar height for four words.
    if (flags.caption && *flags.caption) {
        const float capX = x + used + t.space.md;
        const float room = itemsLeft - t.space.md - capX;
        if (room > Px(30.f)) {
            g_titlebar.titleEnd =
                capX + DrawStringClipped(dl, t.type.small, ImVec2(capX, TextTopForCentre(t.type.small, cy)),
                              t.color.inkFaint, flags.caption, room);
        }
    }

    // Drag over the bar only, stopping before the buttons so it never eats their clicks.
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (flags.movable) {
        const ImRect dragRect(min, ImVec2(itemsLeft - t.space.xs, barMax.y));
        const ImGuiID dragId = window->GetID("##titledrag");
        ImGui::ItemAdd(dragRect, dragId);

        bool hovered = false, held = false;
        ImGui::ButtonBehavior(dragRect, dragId, &hovered, &held);
        if (held && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f)) {
            const ImVec2 next = ClampOnScreen(window->Pos + ImGui::GetIO().MouseDelta, window->Size);
            SetDragOffset(window->ID, DragOffset(window->ID) + next - window->Pos);

        }
        // One line per drag, so a window that moves when nobody meant it to shows up in the log.
        static ImGuiID draggedWindow = 0;
        static ImVec2 dragFrom;
        if (held && !draggedWindow) {
            draggedWindow = window->ID;
            dragFrom = ImGui::GetIO().MouseClickedPos[0];
        } else if (!held && draggedWindow == window->ID) {
            draggedWindow = 0;
            const ImVec2 offset = DragOffset(window->ID);
            Log::Info(Cat::Ui, "menu: window dragged from {:.0f},{:.0f}, now {:.0f},{:.0f} off centre", dragFrom.x, dragFrom.y,
                      offset.x, offset.y);
        }
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        g_titlebar.hovered = hovered;
    }

    // The hairline where the chrome ends and the page begins.
    dl->AddRectFilled(ImVec2(min.x + 1.f, barMax.y), ImVec2(max.x - 1.f, barMax.y + 1.f),
                      t.color.strokeSoft);

    return barMax.y;
}

// The kit's own bottom-right resize grip. ImGui's triangle is hidden in PanelBegin.
void DrawResizeGrip(ImDrawList* dl, ImVec2 max) {
    const Theme& t = T();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float reach = Px(18.f);
    // Not named `near`, which <windef.h> defines as an empty macro.
    const bool overGrip = mouse.x > max.x - reach && mouse.y > max.y - reach;

    const ImGuiID id = ImGui::GetCurrentWindow()->GetID("##gripvis");
    const float vis = Anim::To(id, overGrip ? 1.f : 0.45f, t.motion.fast);

    // Three diagonal ticks of decreasing length.
    for (int i = 1; i <= 3; ++i) {
        const float o = Px(4.f) * static_cast<float>(i) + Px(2.f);
        dl->AddLine(ImVec2(max.x - o, max.y - Px(3.f)), ImVec2(max.x - Px(3.f), max.y - o),
                    Col::Alpha(t.color.inkFaint, vis * (0.75f - 0.16f * static_cast<float>(i))),
                    Px(1.5f));
    }
}

}  // namespace

void DrawBrandChip(ImDrawList* dl, ImVec2 centre, float side) {
    const Theme& t = T();

    const ImVec2 min(centre.x - side * 0.5f, centre.y - side * 0.5f);
    const ImVec2 max(centre.x + side * 0.5f, centre.y + side * 0.5f);
    const float radius = side * 0.30f;

    {
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(min, max, t.color.accent, radius);
        GradientPaint(dl, first, min, max, t.color.accent, t.color.accentDeep);
    }
    dl->AddLine(ImVec2(min.x + radius * 0.7f, min.y + 1.f),
                ImVec2(max.x - radius * 0.7f, min.y + 1.f), Col::White(0.32f), 1.f);

    DrawBrandMark(dl, centre, side * 0.68f, Col::White(0.98f), Col::White(0.80f));
}

bool PanelBegin(const char* title, bool* open, const PanelFlags& flags, ImVec2 defaultSize,
                ImVec2 defaultPos) {
    if (open && !*open) return false;

    const Theme& t = T();

    ImGuiWindowFlags wflags = kBaseFlags;
    if (!flags.resizable) wflags |= ImGuiWindowFlags_NoResize;

    if (defaultSize.x <= 0.f || defaultSize.y <= 0.f) defaultSize = DefaultPanelSize();

    const ImVec2 vp = ImGui::GetIO().DisplaySize;
    // A fixed panel is sized every frame, or a scale change would grow its contents but not it.
    ImGui::SetNextWindowSize(defaultSize, flags.resizable ? ImGuiCond_FirstUseEver
                                                          : ImGuiCond_Always);
    const bool centred = defaultPos.x == 0.f && defaultPos.y == 0.f;
    const ImVec2 home =
        centred ? ImVec2((vp.x - defaultSize.x) * 0.5f, (vp.y - defaultSize.y) * 0.5f) : defaultPos;
    // Placed every frame. A movable panel keeps its drag as an offset from
    // home, so it stays put relative to the centre when the resolution changes.
    if (flags.movable) {
        const ImVec2 offset = DragOffset(ImHashStr(title));
        ImGui::SetNextWindowPos(ClampOnScreen(home + offset, defaultSize), ImGuiCond_Always);
    } else {
        ImGui::SetNextWindowPos(home, ImGuiCond_Always, flags.pivot);
    }
    if (flags.resizable) {
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(Px(560.f), TitlebarHeight() + Px(240.f)),
            ImVec2(std::max(vp.x, Px(560.f)), std::max(vp.y, Px(320.f))));
    }

    // Zero padding, since everything is placed relative to the drawn chrome.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, t.radius.xl);

    // ImGui still draws resize grips on a NoBackground window. Zeroing their colours hides them
    // and keeps the resize behaviour.
    ImGui::PushStyleColor(ImGuiCol_ResizeGrip, 0);
    ImGui::PushStyleColor(ImGuiCol_ResizeGripHovered, 0);
    ImGui::PushStyleColor(ImGuiCol_ResizeGripActive, 0);

    if (!ImGui::Begin(title, nullptr, wflags)) {
        ImGui::End();
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(3);
        return false;
    }

    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImDrawList* dl = w->DrawList;
    const ImVec2 min = w->Pos;
    const ImVec2 max = w->Pos + w->Size;

    DrawShellSurface(dl, min, max, t.radius.xl);

    ImGuiStorage* store = ImGui::GetStateStorage();
    const ImGuiID collapseId = w->GetID("##collapsed");
    bool collapsed = store->GetBool(collapseId, false);

    const float contentTop = DrawTitlebar(dl, min, max, title, open, flags, &collapsed);
    store->SetBool(collapseId, collapsed);

    if (flags.resizable) DrawResizeGrip(dl, max);

    if (collapsed || (open && !*open)) {
        ImGui::End();
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(3);
        return false;
    }

    // The content runs edge to edge under the bar, inside the window's hairline.
    ImGui::SetCursorScreenPos(ImVec2(min.x + 1.f, contentTop + 1.f));
    const ImVec2 childSize(max.x - min.x - 2.f, max.y - contentTop - 2.f);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
    ImGui::BeginChild("##content", childSize, ImGuiChildFlags_None,
                      flags.scrollable ? ImGuiWindowFlags_NoScrollbar
                                       : ImGuiWindowFlags_NoScrollbar |
                                             ImGuiWindowFlags_NoScrollWithMouse);

    g_panelStack.push_back(OpenPanel{flags.scrollable});
    return true;
}

void PanelEnd() {
    if (g_panelStack.empty()) return;
    const OpenPanel p = g_panelStack.back();
    g_panelStack.pop_back();

    if (p.scrollable) OverlayScrollbar();

    ImGui::EndChild();
    ImGui::PopStyleColor();   // ChildBg
    ImGui::End();
    ImGui::PopStyleColor(3);  // ResizeGrip x3
    ImGui::PopStyleVar(3);
}

int detail::ResetPanelStack() {
    const int left = static_cast<int>(g_panelStack.size());
    g_panelStack.clear();
    return left;
}

}  // namespace xt::novus
