#include "gpu.h"

#include <array>
#include <atomic>
#include <cmath>
#include <utility>

#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_4.h>

#include "xt/core/log.h"

namespace sandbox::gpu
{
    namespace
    {
        constexpr UINT Buffers = 2;

        template <class T>
        void Release(T*& object)
        {
            if (object)
                object->Release();
            object = nullptr;
        }

        HWND window = nullptr;
        bool twelve = true;
        std::string hdr;
        std::atomic<bool> resized = false;
        IDXGIFactory2* factory = nullptr;
        IDXGISwapChain1* swapChain = nullptr;

        ID3D11Device* device11 = nullptr;
        ID3D11DeviceContext* context11 = nullptr;
        ID3D11RenderTargetView* target11 = nullptr;

        ID3D12Device* device12 = nullptr;
        ID3D12CommandQueue* queue = nullptr;
        ID3D12DescriptorHeap* heap = nullptr;
        UINT heapStride = 0;
        std::array<ID3D12Resource*, Buffers> buffers{};
        std::array<ID3D12CommandAllocator*, Buffers> allocators{};
        ID3D12GraphicsCommandList* list = nullptr;
        ID3D12Fence* fence = nullptr;
        HANDLE fenceEvent = nullptr;
        UINT64 fenceValue = 0;
        std::array<UINT64, Buffers> frameFence{};

        void WaitIdle()
        {
            if (!queue)
                return;
            queue->Signal(fence, ++fenceValue);
            if (fence->GetCompletedValue() < fenceValue)
            {
                fence->SetEventOnCompletion(fenceValue, fenceEvent);
                WaitForSingleObject(fenceEvent, 2000);
            }
        }

        bool Targets()
        {
            if (!twelve)
            {
                ID3D11Texture2D* back = nullptr;
                if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&back))))
                    return false;
                const HRESULT made = device11->CreateRenderTargetView(back, nullptr, &target11);
                back->Release();
                return SUCCEEDED(made);
            }
            D3D12_CPU_DESCRIPTOR_HANDLE at = heap->GetCPUDescriptorHandleForHeapStart();
            for (UINT i = 0; i < Buffers; ++i)
            {
                if (FAILED(swapChain->GetBuffer(i, IID_PPV_ARGS(&buffers[i]))))
                    return false;
                device12->CreateRenderTargetView(buffers[i], nullptr, at);
                at.ptr += heapStride;
            }
            return true;
        }

        void DropTargets()
        {
            Release(target11);
            for (auto*& buffer : buffers)
                Release(buffer);
        }

        bool Make(IUnknown* presentsWith)
        {
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Format = hdr == "pq"      ? DXGI_FORMAT_R10G10B10A2_UNORM
                          : hdr == "scrgb" ? DXGI_FORMAT_R16G16B16A16_FLOAT
                                           : DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = Buffers;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            if (FAILED(factory->CreateSwapChainForHwnd(presentsWith, window, &desc, nullptr, nullptr, &swapChain)))
                return false;
            if (hdr == "pq")
            {
                IDXGISwapChain3* swap3 = nullptr;
                if (FAILED(swapChain->QueryInterface(IID_PPV_ARGS(&swap3))))
                    return false;
                if (FAILED(swap3->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)))
                    xt::log::Error("sandbox: SetColorSpace1 failed");
                swap3->Release();
            }
            // Alt+Enter would switch to exclusive fullscreen behind the script's back.
            factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
            return Targets();
        }

        bool Start11()
        {
            const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
            return SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &level, 1, D3D11_SDK_VERSION,
                       &device11, nullptr, &context11)) &&
                   Make(device11);
        }

        bool Start12()
        {
            if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device12))))
                return false;
            D3D12_COMMAND_QUEUE_DESC queueDesc{};
            queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
            heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            heapDesc.NumDescriptors = Buffers;
            if (FAILED(device12->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue))) ||
                FAILED(device12->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&heap))))
                return false;
            heapStride = device12->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            for (auto*& allocator : allocators)
                if (FAILED(device12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))))
                    return false;
            if (FAILED(device12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocators[0], nullptr,
                    IID_PPV_ARGS(&list))) ||
                FAILED(list->Close()) || FAILED(device12->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))))
                return false;
            fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            return Make(queue);
        }

        // The background is grey enough that Rec. 2020 or 709 makes no odds. Its white is 200 nits.
        float Encode(float value)
        {
            const float nits = std::pow(value, 2.2f) * 200.0f;
            if (hdr == "scrgb")
                return nits / 80.0f;
            if (hdr != "pq")
                return value;
            const float p = std::pow(nits / 10000.0f, 0.1593017578125f);
            return std::pow((0.8359375f + 18.8515625f * p) / (1.0f + 18.6875f * p), 78.84375f);
        }

        void Resize()
        {
            WaitIdle();
            DropTargets();
            if (FAILED(swapChain->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0)))
                xt::log::Error("sandbox: ResizeBuffers failed");
            Targets();
        }

        void Draw11(const float colour[4])
        {
            context11->OMSetRenderTargets(1, &target11, nullptr);
            context11->ClearRenderTargetView(target11, colour);
        }

        void Draw12(const float colour[4])
        {
            IDXGISwapChain3* swap3 = nullptr;
            if (FAILED(swapChain->QueryInterface(IID_PPV_ARGS(&swap3))))
                return;
            const UINT index = swap3->GetCurrentBackBufferIndex();
            swap3->Release();
            if (fence->GetCompletedValue() < frameFence[index])
            {
                fence->SetEventOnCompletion(frameFence[index], fenceEvent);
                WaitForSingleObject(fenceEvent, 2000);
            }
            allocators[index]->Reset();
            list->Reset(allocators[index], nullptr);
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = buffers[index];
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            list->ResourceBarrier(1, &barrier);
            D3D12_CPU_DESCRIPTOR_HANDLE target = heap->GetCPUDescriptorHandleForHeapStart();
            target.ptr += static_cast<SIZE_T>(index) * heapStride;
            list->ClearRenderTargetView(target, colour, 0, nullptr);
            std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
            list->ResourceBarrier(1, &barrier);
            list->Close();
            ID3D12CommandList* lists[] = {list};
            queue->ExecuteCommandLists(1, lists);
            queue->Signal(fence, ++fenceValue);
            frameFence[index] = fenceValue;
        }
    }

    bool Start(HWND target, const std::string& api, const std::string& space)
    {
        hdr = space;
        window = target;
        twelve = api != "d3d11";
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
            return false;
        const bool ok = twelve ? Start12() : Start11();
        if (!ok)
            xt::log::Error("sandbox: {} didn't start", api);
        return ok;
    }

    void Resized()
    {
        resized = true;
    }

    void Draw(float red, float green, float blue)
    {
        if (!swapChain || IsIconic(window))
            return;
        if (resized.exchange(false))
            Resize();
        const float colour[4] = {Encode(red), Encode(green), Encode(blue), 1.0f};
        if (twelve)
            Draw12(colour);
        else
            Draw11(colour);
        swapChain->Present(1, 0);
    }

    void Stop()
    {
        WaitIdle();
        DropTargets();
        Release(swapChain);
        Release(list);
        for (auto*& allocator : allocators)
            Release(allocator);
        Release(heap);
        Release(fence);
        Release(queue);
        Release(device12);
        Release(context11);
        Release(device11);
        Release(factory);
        if (fenceEvent)
            CloseHandle(fenceEvent);
        fenceEvent = nullptr;
    }
}
