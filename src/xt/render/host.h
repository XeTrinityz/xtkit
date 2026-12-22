#pragma once

#include <memory>
#include <windows.h>

#include "xt/render/backend.h"

// The part of the renderer that knows no graphics API: the ImGui context, the frame and the menu. A driver hooks one
// API's present call and hands every frame here.
namespace xt::render::host
{
    // Makes the backend for a surface. Null when it can't be drawn on.
    using Maker = std::unique_ptr<Backend> (*)(void* surface);

    // From a driver, as the game presents and before its own present runs. The surface is whatever the driver presents
    // to, like a swap chain. It is only compared here and handed back to `make`. Only the surface on the game window
    // gets drawn on.
    void Present(void* surface, HWND window, Maker make);

    // From a driver, when the game's own present says the device is gone.
    void Lost(void* surface);

    // From a driver, before the game resizes the surface's buffers.
    void BeforeResize(void* surface);
}

namespace xt::render::dxgi
{
    // Hooks the swap chain calls. False when the menu can't draw through DXGI.
    bool Install();

    // Lets go of what the hooks kept. With the render lock held.
    void Shutdown();
}
