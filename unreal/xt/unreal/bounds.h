#pragma once

#include <optional>

#include "xt/unreal/ue.h"

// Where a thing is really seen. Physics moves the mesh of a body or a dropped gun and leaves its actor behind.
namespace xt::unreal::bounds
{
    struct Box
    {
        ue::FVector middle;
        // From the middle to each side.
        ue::FVector half;
    };

    // The box around a component, like a mesh, in the world. Null when it has no size, like a mesh that isn't set. Game thread.
    std::optional<Box> Of(ue::UObject* component);
}
