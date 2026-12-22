#include "xt/render/dx.h"

#include <array>
#include <atomic>
#include <mutex>
#include <vector>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <imgui.h>
#include <imgui_impl_dx12.h>

#include "xt/core/hooks.h"
#include "xt/core/log.h"

namespace xt::render
{
    namespace
    {
        using ExecuteCommandListsFn = void(WINAPI*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

        constexpr int ExecuteCommandListsIndex = 10;
        constexpr UINT MaxBuffers = DXGI_MAX_SWAP_CHAIN_BUFFERS;
        constexpr UINT SrvCount = 64;

        ExecuteCommandListsFn originalExecute = nullptr;
        std::atomic<ID3D12CommandQueue*> gameQueue = nullptr;
        std::atomic<ID3D12Device*> wantedDevice = nullptr;
        std::atomic<bool> capturing = true;

        // The queue each swap chain was made with, from the factory hooks. Only the last few are kept, as a game
        // makes one or two.
        struct Made
        {
            IDXGISwapChain* swapChain = nullptr;
            ID3D12CommandQueue* queue = nullptr;
        };
        std::mutex madeLock;
        std::array<Made, 4> made{};
        size_t nextMade = 0;

        // The queue the swap chain was made with, with a reference for the caller, or null when it was made before
        // our hooks went in.
        ID3D12CommandQueue* MadeWith(IDXGISwapChain* swapChain, ID3D12Device* device)
        {
            std::scoped_lock held(madeLock);
            for (const Made& entry : made)
            {
                if (entry.swapChain != swapChain || !entry.queue)
                    continue;
                // The address alone could be a later swap chain's, so the queue has to be on its device too.
                ID3D12Device* owner = nullptr;
                if (FAILED(entry.queue->GetDevice(IID_PPV_ARGS(&owner))))
                    return nullptr;
                const bool same = owner == device;
                owner->Release();
                if (!same)
                    return nullptr;
                entry.queue->AddRef();
                return entry.queue;
            }
            return nullptr;
        }

        // The swap chain doesn't say which queue presents it, so take the first direct queue on its device.
        void WINAPI ExecuteDetour(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists)
        {
            hooks::Guard guard;
            ID3D12Device* wanted = wantedDevice.load(std::memory_order_relaxed);
            if (wanted && capturing.load(std::memory_order_relaxed) && !gameQueue.load(std::memory_order_relaxed) &&
                queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT)
            {
                ID3D12Device* device = nullptr;
                if (SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&device))))
                {
                    const bool same = device == wanted;
                    device->Release();
                    ID3D12CommandQueue* expected = nullptr;
                    if (same)
                    {
                        queue->AddRef();
                        if (gameQueue.compare_exchange_strong(expected, queue))
                        {
                            log::Info("render d3d12 queue captured");
                            // Shutdown may have run between the check above and the store.
                            ID3D12CommandQueue* stored = queue;
                            if (!capturing.load() && gameQueue.compare_exchange_strong(stored, nullptr))
                                queue->Release();
                        }
                        else
                            queue->Release();
                    }
                }
            }
            originalExecute(queue, count, lists);
        }

        class Dx12 final : public Backend
        {
        public:
            bool Init(IDXGISwapChain* target)
            {
                swapChain = target;
                if (FAILED(swapChain->GetDevice(IID_PPV_ARGS(&device))))
                    return false;

                // A queue caught for an earlier device is no use on this one, so the catch starts again.
                if (ID3D12CommandQueue* caught = gameQueue.load())
                {
                    ID3D12Device* owner = nullptr;
                    const bool same = SUCCEEDED(caught->GetDevice(IID_PPV_ARGS(&owner))) && owner == device;
                    Release(owner);
                    if (!same && gameQueue.compare_exchange_strong(caught, nullptr))
                        caught->Release();
                }

                D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, MaxBuffers};
                D3D12_DESCRIPTOR_HEAP_DESC srvDesc{
                    D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, SrvCount, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
                if (FAILED(device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&rtvHeap))) ||
                    FAILED(device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&srvHeap))) ||
                    FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))))
                    return false;

                rtvStep = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
                srvStep = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                for (UINT i = SrvCount; i > 0; --i)
                    freeSrvs.push_back(i - 1);

                event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
                wantedDevice = device;
                return event != nullptr;
            }

            const char* Name() const override
            {
                return "d3d12";
            }

            bool NewFrame() override
            {
                if (failed)
                    return false;

                DXGI_SWAP_CHAIN_DESC desc{};
                if (FAILED(swapChain->GetDesc(&desc)))
                    return false;

                // ImGui's pipeline is built for one target format, so a format change means a fresh start.
                if (imguiReady && desc.BufferDesc.Format != format)
                {
                    log::Info("render d3d12 format changed");
                    WaitIdle();
                    ImGui_ImplDX12_Shutdown();
                    imguiReady = false;
                }

                // ImGui uploads its textures through the game's queue, so it can't start before we know it.
                if (!imguiReady && !StartImGui(desc.BufferDesc.Format))
                    return false;
                ImGui_ImplDX12_NewFrame();
                return true;
            }

            bool Render() override
            {
                IDXGISwapChain3* swapChain3 = nullptr;
                if (FAILED(swapChain->QueryInterface(IID_PPV_ARGS(&swapChain3))))
                    return true;
                const UINT index = swapChain3->GetCurrentBackBufferIndex();
                swapChain3->Release();
                if (index >= MaxBuffers)
                    return true;

                auto& frame = frames[index];
                if (!frame.allocator &&
                    FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&frame.allocator))))
                    return Alive();

                // Skipping a frame is better than resetting an allocator the GPU still reads from.
                if (!WaitFor(frame.fenceValue))
                    return Alive();

                ID3D12Resource* target = nullptr;
                if (FAILED(swapChain->GetBuffer(index, IID_PPV_ARGS(&target))))
                    return Alive();
                D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap->GetCPUDescriptorHandleForHeapStart();
                rtv.ptr += index * rtvStep;
                device->CreateRenderTargetView(target, nullptr, rtv);

                frame.allocator->Reset();
                list->Reset(frame.allocator, nullptr);

                D3D12_RESOURCE_BARRIER barrier{};
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition.pResource = target;
                barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
                barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
                list->ResourceBarrier(1, &barrier);

                list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
                list->SetDescriptorHeaps(1, &srvHeap);
                ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), list);

                std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
                list->ResourceBarrier(1, &barrier);
                list->Close();

                ID3D12CommandList* lists[] = {list};
                queue->ExecuteCommandLists(1, lists);
                queue->Signal(fence, ++fenceCounter);
                frame.fenceValue = fenceCounter;

                // The swap chain owns the buffer. The submitted work doesn't need our reference.
                target->Release();
                return true;
            }

            void BeforeResize() override
            {
                WaitIdle();
            }

            void Shutdown() override
            {
                wantedDevice = nullptr;
                WaitIdle();
                if (imguiReady)
                    ImGui_ImplDX12_Shutdown();
                imguiReady = false;

                for (auto& frame : frames)
                    Release(frame.allocator);
                Release(list);
                Release(fence);
                Release(srvHeap);
                Release(rtvHeap);
                Release(queue);
                Release(device);
                if (event)
                    CloseHandle(event);
                event = nullptr;
            }

        private:
            struct Frame
            {
                ID3D12CommandAllocator* allocator = nullptr;
                UINT64 fenceValue = 0;
            };

            bool StartImGui(DXGI_FORMAT targetFormat)
            {
                if (!queue)
                {
                    queue = MadeWith(swapChain, device);
                    if (queue)
                        log::Info("render d3d12 queue is the one the swap chain was made with");
                }
                if (!queue)
                {
                    ID3D12CommandQueue* captured = gameQueue.load();
                    if (!captured)
                        return false;
                    captured->AddRef();
                    queue = captured;
                }

                if (!list)
                {
                    auto& first = frames[0];
                    if ((!first.allocator && FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                    IID_PPV_ARGS(&first.allocator)))) ||
                        FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, first.allocator, nullptr,
                            IID_PPV_ARGS(&list))))
                    {
                        log::Error("render d3d12 command list failed, menu off");
                        failed = true;
                        return false;
                    }
                    list->Close();
                }

                ImGui_ImplDX12_InitInfo info;
                info.Device = device;
                info.CommandQueue = queue;
                // As many as a swap chain can have, so ImGui never reuses a buffer the GPU still reads.
                info.NumFramesInFlight = MaxBuffers;
                info.RTVFormat = targetFormat;
                info.DSVFormat = DXGI_FORMAT_UNKNOWN;
                info.UserData = this;
                info.SrvDescriptorHeap = srvHeap;
                info.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* cpu,
                                                D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
                    static_cast<Dx12*>(info->UserData)->AllocSrv(cpu, gpu);
                };
                info.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE cpu,
                                               D3D12_GPU_DESCRIPTOR_HANDLE) {
                    static_cast<Dx12*>(info->UserData)->FreeSrv(cpu);
                };

                imguiReady = ImGui_ImplDX12_Init(&info);
                if (!imguiReady)
                {
                    log::Error("render d3d12 ImGui init failed, menu off");
                    failed = true;
                    return false;
                }
                format = targetFormat;
                return true;
            }

            void AllocSrv(D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu)
            {
                // A slot freed while frames were still in flight comes back only once the GPU is past them.
                const UINT64 done = fence ? fence->GetCompletedValue() : ~UINT64{0};
                std::erase_if(pendingSrvs, [&](const PendingSrv& pending) {
                    if (pending.after > done)
                        return false;
                    freeSrvs.push_back(pending.slot);
                    return true;
                });
                if (freeSrvs.empty())
                {
                    log::Error("render d3d12 out of SRV descriptors");
                    *cpu = {};
                    *gpu = {};
                    return;
                }
                const UINT slot = freeSrvs.back();
                freeSrvs.pop_back();
                cpu->ptr = srvHeap->GetCPUDescriptorHandleForHeapStart().ptr + slot * srvStep;
                gpu->ptr = srvHeap->GetGPUDescriptorHandleForHeapStart().ptr + slot * srvStep;
            }

            void FreeSrv(D3D12_CPU_DESCRIPTOR_HANDLE cpu)
            {
                const auto start = srvHeap->GetCPUDescriptorHandleForHeapStart().ptr;
                pendingSrvs.push_back({static_cast<UINT>((cpu.ptr - start) / srvStep), fenceCounter});
            }

            // Nothing made on a removed device works again, so the whole backend starts over on the game's new one.
            bool Alive()
            {
                if (!lost && device->GetDeviceRemovedReason() != S_OK)
                {
                    lost = true;
                    log::Warn("render d3d12 device removed");
                }
                return !lost;
            }

            bool WaitFor(UINT64 value)
            {
                if (!Alive())
                    return false;
                if (fence->GetCompletedValue() >= value)
                    return true;
                fence->SetEventOnCompletion(value, event);
                if (WaitForSingleObject(event, 2000) == WAIT_OBJECT_0)
                    return true;
                // On a removed device the work never finishes, and each later wait would stall the game again.
                if (Alive())
                    log::Warn("render d3d12 GPU wait timed out");
                return false;
            }

            void WaitIdle()
            {
                if (!queue || !fence || !Alive())
                    return;
                queue->Signal(fence, ++fenceCounter);
                WaitFor(fenceCounter);
            }

            IDXGISwapChain* swapChain = nullptr;
            ID3D12Device* device = nullptr;
            ID3D12CommandQueue* queue = nullptr;
            ID3D12DescriptorHeap* rtvHeap = nullptr;
            ID3D12DescriptorHeap* srvHeap = nullptr;
            ID3D12GraphicsCommandList* list = nullptr;
            ID3D12Fence* fence = nullptr;
            HANDLE event = nullptr;
            UINT64 fenceCounter = 0;
            UINT rtvStep = 0;
            UINT srvStep = 0;
            DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
            bool imguiReady = false;
            bool failed = false;
            bool lost = false;
            std::array<Frame, MaxBuffers> frames{};
            std::vector<UINT> freeSrvs;
            struct PendingSrv
            {
                UINT slot;
                // The last frame that could still read it.
                UINT64 after;
            };
            std::vector<PendingSrv> pendingSrvs;
        };
    }

    std::unique_ptr<Backend> MakeDx12(IDXGISwapChain* swapChain)
    {
        auto backend = std::make_unique<Dx12>();
        if (backend->Init(swapChain))
            return backend;
        backend->Shutdown();
        return nullptr;
    }

    void NoteDx12Queue(IDXGISwapChain* swapChain, IUnknown* device)
    {
        ID3D12CommandQueue* queue = nullptr;
        if (!swapChain || !device || FAILED(device->QueryInterface(IID_PPV_ARGS(&queue))))
            return;
        std::scoped_lock held(madeLock);
        Made* slot = nullptr;
        for (Made& entry : made)
            if (entry.swapChain == swapChain)
                slot = &entry;
        if (!slot)
            slot = &made[nextMade++ % made.size()];
        Release(slot->queue);
        *slot = {swapChain, queue};
    }

    // A throwaway queue tells us where ExecuteCommandLists lives. All queues share one vtable.
    void HookDx12Queue()
    {
        ID3D12Device* device = nullptr;
        if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
        {
            log::Warn("render d3d12 not available, skipping queue hook");
            return;
        }

        D3D12_COMMAND_QUEUE_DESC desc{D3D12_COMMAND_LIST_TYPE_DIRECT};
        ID3D12CommandQueue* queue = nullptr;
        if (SUCCEEDED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue))))
        {
            void** vtable = *reinterpret_cast<void***>(queue);
            hooks::Create("ExecuteCommandLists", vtable[ExecuteCommandListsIndex], reinterpret_cast<void*>(&ExecuteDetour),
                reinterpret_cast<void**>(&originalExecute));
            queue->Release();
        }
        device->Release();
    }

    void ReleaseDx12Queue()
    {
        capturing = false;
        if (auto queue = gameQueue.exchange(nullptr))
            queue->Release();
        std::scoped_lock held(madeLock);
        for (Made& entry : made)
        {
            Release(entry.queue);
            entry.swapChain = nullptr;
        }
    }
}
