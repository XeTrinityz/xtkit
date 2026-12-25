#pragma once

#include <cstdint>
#include <vector>

#include "xt/unreal/engine.h"
#include "xt/unreal/ue.h"

// Where a world position lands on screen, by the game's own camera.
namespace xt::unreal::camera
{
    // Game thread, on every tick markers show. The PlayerCameraManager to look through, or null for none. False when this
    // game keeps its camera some other way.
    bool Follow(ue::UObject* manager);

    // An actor that moves, and how far over it its marker goes. Its marker's `mover` is Id of the same actor.
    struct Mover
    {
        engine::Weak actor;
        float over = 0;
    };
    uint64_t Id(const ue::UObject* actor);

    // Game thread. Replaces all the actors that are followed. Where each one is gets kept with every frame's camera.
    void Track(std::vector<Mover> movers);

    // Render thread. For markers::SetPlacer.
    void Place(uint64_t mover, float* position);

    // Render thread. For markers::SetProjector.
    bool Project(const float* position, float& x, float& y);

    // Game thread, on every call the ProcessEvent hook sees. The hook calls it.
    void Catch();
}
