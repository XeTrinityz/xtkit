#pragma once

// Window chrome. Panels open an ImGui window with no title bar, background or scrollbar and draw
// their own shell, titlebar and window buttons. Docking is out because ImGui's tab bars and
// splitters can't be themed this far.

#include <string>

#include <imgui.h>

namespace xt::novus {

struct PanelFlags {
    bool closable = true;
    bool minimisable = false;
    bool movable = true;
    bool resizable = true;
    bool scrollable = true;
    // Panels cast no shadow, so there is no elevation flag.

    // Draw the brand mark and a caption in the titlebar. Only the shell should set this.
    bool branded = false;
    const char* caption = nullptr;


    // Which point of the panel `defaultPos` names, 0..1 on each axis. Only read for an unmovable
    // panel, which is placed every frame so it stays anchored through resizes. (1,0) pins the
    // panel's top-right corner, so it can sit on the right edge without knowing its width.
    ImVec2 pivot{0.f, 0.f};
};

// Begins a floating panel with the kit's chrome. Returns false when closed or collapsed, and then
// don't draw or call PanelEnd. `open` goes false when the close glyph is clicked.
// `defaultPos` is the panel's home in viewport coordinates, zero to centre. A movable panel keeps
// its drag as an offset from that home, so it follows resolution changes.
bool PanelBegin(const char* title, bool* open, const PanelFlags& flags = {},
                ImVec2 defaultSize = ImVec2(0, 0), ImVec2 defaultPos = ImVec2(0, 0));
void PanelEnd();

// Drops the open-panel stack and returns how many entries went. Only ResetFrameStacks in
// shell.cpp should call it.
namespace detail {
int ResetPanelStack();
}  // namespace detail

// The titlebar height at the current scale.
[[nodiscard]] float TitlebarHeight();

// The last panel's titlebar: where its title and caption end, and whether the pointer is where it
// drags the window.
struct TitlebarState {
    float titleEnd = 0.f;
    bool hovered = false;
};
[[nodiscard]] const TitlebarState& Titlebar();

// A default shell size in viewport terms, so it looks the same at 1080p and 4K.
[[nodiscard]] ImVec2 DefaultPanelSize();

// The mark in its accent chip, side by side.
void DrawBrandChip(ImDrawList* dl, ImVec2 centre, float side);

}  // namespace xt::novus
