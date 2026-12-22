#pragma once

#include <memory>

#include "xt/render/backend.h"

struct IDXGISwapChain;
struct IUnknown;

// What the DXGI driver and its two backends share.
namespace xt::render
{
    template <class T>
    void Release(T*& object)
    {
        if (object)
        {
            object->Release();
            object = nullptr;
        }
    }

    // Null when the backend couldn't start on the swap chain's device. The swap chain isn't held. It is only used
    // inside its own Present.
    std::unique_ptr<Backend> MakeDx11(IDXGISwapChain* swapChain);
    std::unique_ptr<Backend> MakeDx12(IDXGISwapChain* swapChain);

    // D3D12 needs the queue the game presents with. A swap chain made after our hooks went in gives it away, since
    // it's made with that queue. For one made before, the first direct queue on its device is taken from
    // ExecuteCommandLists.
    void HookDx12Queue();
    void ReleaseDx12Queue();
    // From the factory hooks. `device` is what the game made the swap chain with, a queue under D3D12.
    void NoteDx12Queue(IDXGISwapChain* swapChain, IUnknown* device);
}
