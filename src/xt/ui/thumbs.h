#pragma once

#include <cstdint>

#include <imgui.h>

namespace xt
{
    class Browser;
}

// Art for browser entries, loaded only for what's on screen and kept in a small cache of its own. The icon atlas holds
// the few pictures pages and rows use. This holds the thousands a browser can have.
namespace xt::ui::thumbs
{
    // Render thread. Draws the entry's art filling the box when it's loaded, and asks for it when it isn't. False when
    // nothing was drawn, so the caller draws its own stand-in.
    bool Draw(Browser& browser, uint64_t key, ImVec2 min, ImVec2 max, ImU32 tint, ImDrawList* list);

    // Render thread, after Draw returned false. True while the art is still being read, so the caller can show
    // that it's coming and not the stand-in for an entry with none.
    bool Loading(Browser& browser, uint64_t key);

    // Render thread, before ImGui::NewFrame. Copies art the loader finished into the cache's texture.
    void Upload();

    // How many entries have art loaded right now. For the sandbox's checks.
    int Loaded();

    // Stops the art reader and waits for the read it's in. Before the module unloads, never from DllMain.
    void Shutdown();
}
