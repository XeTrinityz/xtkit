#pragma once

#include <string_view>

// The menu in whichever layout the input calls for: the keyboard and mouse window, or the controller sheet.
namespace xt::novus::menu
{
    // Render thread, every frame between ImGui::NewFrame and ImGui::Render, open or not, so closing can fade.
    void Frame(bool open);
    // Any thread before the next frame. Puts both layouts on a page's tab, by name. An empty tab is the first one.
    // False when there's no such page or tab.
    bool Show(std::string_view page, std::string_view tab = {});
}
