#pragma once

#include <cstdint>

#include <d3dcommon.h>
#include <dxgi1_6.h>

// What an HDR game's picture is made of, and the shader that puts the menu on it. The menu is drawn for SDR into a
// picture of its own, then laid over a copy of the game's in the game's own colours.
namespace xt::render::hdr
{
    enum class Space
    {
        Sdr,
        // Linear, 1.0 is 80 nits. 16-bit float swap chains.
        ScRgb,
        // HDR10, the PQ curve on Rec. 2020. 10-bit swap chains, once the game says so.
        Pq,
    };

    // The shader's constants, in its layout.
    struct Constants
    {
        // What the menu's white is, in nits.
        float white;
        uint32_t pq;
    };

    // The menu's own picture. The bytes are the ones an SDR game would get.
    constexpr DXGI_FORMAT MenuFormat = DXGI_FORMAT_R8G8B8A8_UNORM;

    // The colours a swap chain is in right now. Render thread.
    Space Of(IDXGISwapChain* swapChain, const DXGI_SWAP_CHAIN_DESC& desc);
    Constants For(IDXGISwapChain* swapChain, Space space);

    // From the hooks. DXGI has no way to ask a swap chain for its colour space, so it's kept as the game sets it. A new
    // swap chain starts out in SDR.
    void Note(IDXGISwapChain* swapChain, DXGI_COLOR_SPACE_TYPE space);

    // For the settings rows. Whether the game's format can carry HDR, and whether the menu is drawn for it.
    bool Possible();
    bool Active();

    // `entry` is vs or ps. The menu is t0, the copy of the game's picture t1 and the constants b0. Null after logging.
    ID3DBlob* Compile(const char* entry);
}
