#pragma once

#include "xt/unreal/ue.h"

// Where a world position lands on screen, by the game's own camera.
namespace xt::unreal::camera
{
    // Game thread, on every tick markers show. The PlayerCameraManager to look through, or null for none. False when this
    // game keeps its camera some other way.
    bool Follow(ue::UObject* manager);

    // Render thread. For markers::SetProjector.
    bool Project(const float* position, float& x, float& y);

    // Game thread, on every call the ProcessEvent hook sees. The hook calls it.
    void Catch();
}
