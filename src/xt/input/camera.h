#pragma once

#include <windows.h>

// The free camera's controls. While they're captured, the keys, mouse and sticks the camera uses are kept from
// the game and collected here. The window procedure and both pad readers run on the game thread, and so does
// the camera, so everything here does too.
namespace xt::input::camera
{
    void SetCaptured(bool on);
    bool Captured();
    // Whether the camera has this key right now, by virtual key. For the readers that don't go through the window.
    bool Takes(UINT key);

    struct Motion
    {
        // -1 to 1.
        float forward = 0;
        float right = 0;
        float up = 0;
        // Degrees from the mouse since the last Take.
        float yaw = 0;
        float pitch = 0;
        // -1 to 1 from the right stick, turned into degrees by the camera.
        float yawRate = 0;
        float pitchRate = 0;
        // From Shift and the mouse wheel.
        float speed = 1;
    };

    // Takes the mouse movement collected since the last call, along with what's held right now.
    Motion Take();

    // True once for each press of T, or Y and Triangle on a pad, since the last call. That moves you to the camera.
    bool TakeTeleport();

    // From the pad readers, for a fresh press of the teleport button.
    void PressTeleport();

    // True when the message is the camera's and the game mustn't see it. Releases always reach the game, so a
    // key held when the camera started doesn't stick there.
    bool OnMessage(UINT message, WPARAM wParam, LPARAM lParam);

    enum class PadReader
    {
        Xbox,
        PlayStation,
    };

    // From the pad readers, already scaled to -1 to 1 and 0 to 1. The readers then clear them for the game.
    void OnPad(PadReader reader, float leftX, float leftY, float rightX, float rightY, float leftTrigger,
        float rightTrigger);
}
