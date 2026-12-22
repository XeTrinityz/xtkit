#pragma once

#include <cstdint>
#include <mutex>
#include <windows.h>

struct ImDrawList;
struct ImVec2;

namespace xt::render
{
    // What a mod draws over the game outside the menu, like markers. Every frame on the render thread, after the menu,
    // on a layer under it.
    using Overlay = void (*)(ImDrawList* drawList, const ImVec2& screen);

    // Once at start, before Init.
    void SetOverlay(Overlay frame);

    // Hooks the swap chain. The menu starts drawing on the game's next Present.
    bool Init();

    // Tears down the backend and ImGui. Safe to call while the game isn't presenting.
    void Shutdown();

    // Stops drawing and releases nothing, for when the game itself is closing and owns the teardown.
    void Stop();

    // The game window, once the first frame has been seen.
    HWND Window();

    // True while the menu gets drawn each frame. The menu won't open without it.
    bool Drawing();

    // How many frames the game has presented on its window so far. Any thread.
    uint64_t Frames();

    // Held while ImGui takes input: by the window procedure as it hands ImGui a message, and by the frame as ImGui
    // reads them. They run on different threads. Recursive, because ImGui's capture calls send the window a message
    // while the procedure still holds it.
    std::recursive_mutex& InputLock();
}
