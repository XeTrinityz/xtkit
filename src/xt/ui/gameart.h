#pragma once

#include <imgui.h>

struct ID3D11Device;

// Pictures the game already has on the graphics card, drawn straight from its own texture. Only D3D11 can share
// them, so everywhere else Draw says no and the caller shows its stand-in.
namespace xt::ui::gameart
{
    // Render thread. `texture` is browse::Entry::texture. Draws it centred in the box at its own shape. A one-channel
    // picture is a shape and takes the whole tint. A coloured one keeps its colours and only takes the tint's alpha.
    // False when it can't be drawn.
    bool Draw(void* texture, ImVec2 min, ImVec2 max, ImU32 tint, ImDrawList* list);

    // From the D3D11 backend, with the render lock held.
    void Start(ID3D11Device* device);
    void Stop();
}
