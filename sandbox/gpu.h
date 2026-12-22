#pragma once

#include <windows.h>

#include <string>

// The game's own drawing: a swap chain on the window, cleared to a colour each frame and presented. The kit draws the
// menu in its Present hook, as it does in a real game.
namespace sandbox::gpu
{
    bool Start(HWND window, const std::string& api);
    // Picks up a new window size before the next frame.
    void Resized();
    void Draw(float red, float green, float blue);
    void Stop();
}
