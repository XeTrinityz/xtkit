#pragma once

#include <imgui.h>

// The title every mod's menu carries. The kit owns how it looks, so it reads the same in every game.
namespace xt::novus::brand
{
    // Left edge at `at.x`, centred on `at.y`. Cut to fit the width. Returns the width drawn.
    float DrawTitle(ImDrawList* dl, ImVec2 at, float size, float width);
}
