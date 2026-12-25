#include "xt/render/dx.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <imgui.h>
#include <imgui_impl_dx12.h>

#include "xt/core/hooks.h"
#include "xt/core/log.h"
#include "xt/render/hdr.h"

namespace xt::render
{
    namespace
    {
        using ExecuteCommandListsFn = void(WINAPI*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

        constexpr int ExecuteCommandListsIndex = 10;
        constexpr UINT MaxBuffers = DXGI_MAX_SWAP_CHAIN_BUFFERS;
        constexpr UINT SrvCount = 64;
        constexpr int BandRows = 64;
        constexpr UINT64 NoBlank = ~UINT64{0};
        // A row of the browser's pictures fits, so the usual ones are all this size and get used again.
        constexpr UINT64 UsualStaging = 1u << 20;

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

                D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, MaxBuffers + 1};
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
                space = hdrFailed ? hdr::Space::Sdr : hdr::Of(swapChain, desc);
                const DXGI_FORMAT wanted = space == hdr::Space::Sdr ? desc.BufferDesc.Format : hdr::MenuFormat;
                if (space == hdr::Space::Sdr && menu)
                {
                    WaitIdle();
                    DropPictures();
                }
                if (imguiReady && wanted != format)
                {
                    log::Info("render d3d12 format changed");
                    WaitIdle();
                    DropTextures();
                    ImGui_ImplDX12_Shutdown();
                    imguiReady = false;
                }

                // ImGui uploads its textures through the game's queue, so it can't start before we know it.
                if (!imguiReady && !StartImGui(wanted))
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
                // Before the list is open, since making the pictures can wait for the GPU.
                if (space != hdr::Space::Sdr && !ReadyHdr(target))
                {
                    target->Release();
                    if (!Alive())
                        return false;
                    log::Error("render d3d12 HDR failed, the menu is drawn for SDR");
                    hdrFailed = true;
                    return true;
                }
                D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap->GetCPUDescriptorHandleForHeapStart();
                rtv.ptr += index * rtvStep;
                device->CreateRenderTargetView(target, nullptr, rtv);

                frame.allocator->Reset();
                list->Reset(frame.allocator, nullptr);

                list->SetDescriptorHeaps(1, &srvHeap);
                // A frame with a texture that couldn't be brought up to date isn't drawn. ImGui's backend would try the
                // upload itself, and it can't on a texture it didn't make.
                bool alive = true;
                if (!UpdateTextures())
                {
                    alive = Alive();
                    if (alive && !uploadFailed)
                        log::Error("render d3d12 couldn't upload a texture, the menu isn't drawn until it can");
                    uploadFailed = true;
                }
                else if (space == hdr::Space::Sdr)
                {
                    Turn(target, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
                    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
                    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), list);
                    Turn(target, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
                }
                else
                {
                    DrawHdr(target, rtv);
                    Turn(target, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
                }
                list->Close();

                ID3D12CommandList* lists[] = {list};
                queue->ExecuteCommandLists(1, lists);
                queue->Signal(fence, ++fenceCounter);
                frame.fenceValue = fenceCounter;

                // The swap chain owns the buffer. The submitted work doesn't need our reference.
                target->Release();
                return alive;
            }

            void BeforeResize() override
            {
                WaitIdle();
            }

            void Shutdown() override
            {
                wantedDevice = nullptr;
                WaitIdle();
                DropTextures();
                if (imguiReady)
                    ImGui_ImplDX12_Shutdown();
                imguiReady = false;

                DropPictures();
                Release(pipeline);
                Release(signature);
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

            void Turn(ID3D12Resource* resource, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
            {
                D3D12_RESOURCE_BARRIER barrier{};
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition.pResource = resource;
                barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                barrier.Transition.StateBefore = from;
                barrier.Transition.StateAfter = to;
                list->ResourceBarrier(1, &barrier);
            }

            // ImGui's textures, like the font atlas and the browser's pictures, are kept here and not by ImGui's backend.
            // That one waits for the GPU each time a texture changes, which holds the game up for a frame or more
            // whenever new letters or pictures come on screen. Here the copy goes on the frame's own list, ahead of what
            // draws with it, and nothing waits. False when one couldn't be brought up to date.
            bool UpdateTextures()
            {
                const UINT64 done = fence->GetCompletedValue();
                std::erase_if(retired, [&](Retired& each) {
                    if (each.after > done)
                        return false;
                    each.resource->Release();
                    return true;
                });
                // A big one was for a whole texture with a lot in it, which is rare, so it isn't kept.
                std::erase_if(staged, [&](Staging& each) {
                    if (each.busyUntil > done || each.size <= UsualStaging)
                        return false;
                    each.buffer->Release();
                    return true;
                });
                bool ok = true;
                for (ImTextureData* texture : ImGui::GetPlatformIO().Textures)
                {
                    if (texture->Status == ImTextureStatus_WantCreate || texture->Status == ImTextureStatus_WantUpdates)
                        ok = Upload(texture, done) && ok;
                    else if (texture->Status == ImTextureStatus_WantDestroy)
                        DropTexture(texture);
                }
                return ok;
            }

            static UINT PitchOf(int width)
            {
                return (static_cast<UINT>(width) * 4 + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) &
                       ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
            }
            static UINT64 PlacedSize(int width, int rows)
            {
                const UINT64 size = static_cast<UINT64>(PitchOf(width)) * static_cast<UINT64>(rows);
                return (size + D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1) & ~UINT64{D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1};
            }
            static bool Blank(const unsigned char* at, size_t count)
            {
                // Zero first, and every byte the same as the one before it.
                return !at[0] && !std::memcmp(at, at + 1, count - 1);
            }

            bool Upload(ImTextureData* texture, UINT64 done)
            {
                if (texture->Format != ImTextureFormat_RGBA32)
                    return false;
                const int width = texture->Width;
                const int height = texture->Height;
                auto found = textures.find(texture);
                // Another texture where one used to be, which went without being asked to. Its copies wouldn't fit.
                if (found != textures.end() && (found->second.width != width || found->second.height != height))
                {
                    Retire(found->second);
                    textures.erase(found);
                    found = textures.end();
                }
                const bool fresh = found == textures.end();

                // What to copy, and where each piece sits in the buffer it goes through.
                pieces.clear();
                UINT64 size = 0;
                UINT64 blankAt = NoBlank;
                const auto add = [&](const ImTextureRect& rect) {
                    if (!rect.w || !rect.h)
                        return;
                    pieces.push_back({rect, size, false});
                    size += PlacedSize(rect.w, rect.h);
                };
                if (fresh || texture->Status == ImTextureStatus_WantCreate)
                {
                    // A new one takes all of its pixels, which also clears it. Empty bands all come from one band of
                    // zeroes, so a big page that's mostly empty doesn't need a buffer of its own size.
                    for (int y = 0; y < height; y += BandRows)
                    {
                        const int rows = std::min(BandRows, height - y);
                        const ImTextureRect band{0, static_cast<unsigned short>(y), static_cast<unsigned short>(width),
                            static_cast<unsigned short>(rows)};
                        if (!Blank(static_cast<const unsigned char*>(texture->GetPixelsAt(0, y)),
                                static_cast<size_t>(width) * 4 * static_cast<size_t>(rows)))
                        {
                            add(band);
                            continue;
                        }
                        if (blankAt == NoBlank)
                        {
                            blankAt = size;
                            size += PlacedSize(width, BandRows);
                        }
                        pieces.push_back({band, blankAt, true});
                    }
                }
                else
                    add(texture->UpdateRect);
                if (pieces.empty())
                {
                    texture->SetStatus(ImTextureStatus_OK);
                    return true;
                }
                Staging* through = Stage(size, done);
                if (!through)
                    return false;

                if (fresh)
                {
                    Texture kept;
                    kept.width = width;
                    kept.height = height;
                    D3D12_HEAP_PROPERTIES heap{};
                    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
                    D3D12_RESOURCE_DESC desc{};
                    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                    desc.Width = static_cast<UINT64>(width);
                    desc.Height = static_cast<UINT>(height);
                    desc.DepthOrArraySize = 1;
                    desc.MipLevels = 1;
                    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                    desc.SampleDesc.Count = 1;
                    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                            nullptr, IID_PPV_ARGS(&kept.resource))))
                        return false;
                    AllocSrv(&kept.srv.cpu, &kept.srv.gpu);
                    if (!kept.srv.cpu.ptr)
                    {
                        kept.resource->Release();
                        return false;
                    }
                    device->CreateShaderResourceView(kept.resource, nullptr, kept.srv.cpu);
                    found = textures.emplace(texture, kept).first;
                }

                if (blankAt != NoBlank)
                    std::memset(through->mapped + blankAt, 0, static_cast<size_t>(PlacedSize(width, BandRows)));
                for (const Piece& piece : pieces)
                {
                    if (piece.blank)
                        continue;
                    const UINT pitch = PitchOf(piece.rect.w);
                    for (int row = 0; row < piece.rect.h; ++row)
                        std::memcpy(through->mapped + piece.at + static_cast<size_t>(row) * pitch,
                            texture->GetPixelsAt(piece.rect.x, piece.rect.y + row), static_cast<size_t>(piece.rect.w) * 4);
                }
                // The frame this list is for. The buffer is free again once the GPU is past it.
                through->busyUntil = fenceCounter + 1;

                ID3D12Resource* resource = found->second.resource;
                if (!fresh)
                    Turn(resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
                D3D12_TEXTURE_COPY_LOCATION from{};
                from.pResource = through->buffer;
                from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                D3D12_TEXTURE_COPY_LOCATION to{};
                to.pResource = resource;
                to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                for (const Piece& piece : pieces)
                {
                    from.PlacedFootprint.Offset = piece.at;
                    from.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, piece.rect.w, piece.rect.h, 1,
                        PitchOf(piece.rect.w)};
                    list->CopyTextureRegion(&to, piece.rect.x, piece.rect.y, 0, &from, nullptr);
                }
                Turn(resource, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

                texture->SetTexID(static_cast<ImTextureID>(found->second.srv.gpu.ptr));
                texture->SetStatus(ImTextureStatus_OK);
                return true;
            }

            // A mapped buffer the GPU isn't reading, to copy pixels through. Null when one can't be made.
            struct Staging;
            Staging* Stage(UINT64 size, UINT64 done)
            {
                for (Staging& each : staged)
                    if (each.busyUntil <= done && each.size >= size)
                        return &each;

                Staging next;
                next.size = std::max(std::bit_ceil(size), UsualStaging);
                D3D12_HEAP_PROPERTIES heap{};
                heap.Type = D3D12_HEAP_TYPE_UPLOAD;
                D3D12_RESOURCE_DESC desc{};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                desc.Width = next.size;
                desc.Height = 1;
                desc.DepthOrArraySize = 1;
                desc.MipLevels = 1;
                desc.SampleDesc.Count = 1;
                desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
                        nullptr, IID_PPV_ARGS(&next.buffer))))
                    return nullptr;
                void* mapped = nullptr;
                const D3D12_RANGE unread{};
                if (FAILED(next.buffer->Map(0, &unread, &mapped)))
                {
                    next.buffer->Release();
                    return nullptr;
                }
                next.mapped = static_cast<unsigned char*>(mapped);
                return &staged.emplace_back(next);
            }

            // The GPU may still draw the last frame with it, so it's let go once that frame is done.
            struct Texture;
            void Retire(const Texture& kept)
            {
                retired.push_back({kept.resource, fenceCounter + 1});
                FreeSrv(kept.srv.cpu);
            }

            void DropTexture(ImTextureData* texture)
            {
                if (const auto found = textures.find(texture); found != textures.end())
                {
                    Retire(found->second);
                    textures.erase(found);
                }
                texture->SetTexID(ImTextureID_Invalid);
                texture->SetStatus(ImTextureStatus_Destroyed);
            }

            // Every texture at once, with the GPU idle. ImGui asks for each again on the next device.
            void DropTextures()
            {
                if (ImGui::GetCurrentContext())
                    for (ImTextureData* texture : ImGui::GetPlatformIO().Textures)
                        if (textures.contains(texture))
                        {
                            texture->SetTexID(ImTextureID_Invalid);
                            texture->SetStatus(ImTextureStatus_Destroyed);
                        }
                for (auto& [texture, kept] : textures)
                {
                    kept.resource->Release();
                    FreeSrv(kept.srv.cpu);
                }
                textures.clear();
                for (Staging& each : staged)
                    each.buffer->Release();
                staged.clear();
                for (Retired& each : retired)
                    each.resource->Release();
                retired.clear();
            }

            // Only with the GPU past every frame that drew with them.
            void DropPictures()
            {
                Release(menu);
                Release(game);
            }

            bool MakePipeline(DXGI_FORMAT targetFormat)
            {
                Release(pipeline);
                if (!signature)
                {
                    D3D12_DESCRIPTOR_RANGE ranges[2]{};
                    D3D12_ROOT_PARAMETER parameters[3]{};
                    for (UINT i = 0; i < 2; ++i)
                    {
                        ranges[i] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, i, 0, 0};
                        parameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                        parameters[i].DescriptorTable = {1, &ranges[i]};
                        parameters[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                    }
                    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                    parameters[2].Constants = {0, 0, sizeof(hdr::Constants) / 4};
                    parameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                    const D3D12_ROOT_SIGNATURE_DESC desc{3, parameters, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
                    ID3DBlob* bytes = nullptr;
                    const bool ok =
                        SUCCEEDED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &bytes, nullptr)) &&
                        SUCCEEDED(device->CreateRootSignature(0, bytes->GetBufferPointer(), bytes->GetBufferSize(),
                            IID_PPV_ARGS(&signature)));
                    Release(bytes);
                    if (!ok)
                        return false;
                }
                ID3DBlob* vs = hdr::Compile("vs");
                ID3DBlob* ps = hdr::Compile("ps");
                bool ok = false;
                if (vs && ps)
                {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
                    desc.pRootSignature = signature;
                    desc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
                    desc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
                    desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                    desc.SampleMask = UINT_MAX;
                    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                    desc.NumRenderTargets = 1;
                    desc.RTVFormats[0] = targetFormat;
                    desc.SampleDesc.Count = 1;
                    ok = SUCCEEDED(device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline)));
                }
                Release(vs);
                Release(ps);
                return ok;
            }

            bool ReadyHdr(ID3D12Resource* target)
            {
                const D3D12_RESOURCE_DESC want = target->GetDesc();
                if (game && menu)
                {
                    const D3D12_RESOURCE_DESC have = game->GetDesc();
                    if (have.Width == want.Width && have.Height == want.Height && have.Format == want.Format)
                        return true;
                }
                WaitIdle();
                DropPictures();
                if (!menuSrv.cpu.ptr)
                {
                    AllocSrv(&menuSrv.cpu, &menuSrv.gpu);
                    AllocSrv(&gameSrv.cpu, &gameSrv.gpu);
                }
                if (!menuSrv.cpu.ptr || !gameSrv.cpu.ptr)
                    return false;
                if (!pipeline || pipelineFormat != want.Format)
                {
                    if (!MakePipeline(want.Format))
                        return false;
                    pipelineFormat = want.Format;
                }

                D3D12_HEAP_PROPERTIES heap{};
                heap.Type = D3D12_HEAP_TYPE_DEFAULT;
                D3D12_RESOURCE_DESC desc{};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                desc.Width = want.Width;
                desc.Height = want.Height;
                desc.DepthOrArraySize = 1;
                desc.MipLevels = 1;
                desc.Format = want.Format;
                desc.SampleDesc.Count = 1;
                if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&game))))
                    return false;
                desc.Format = hdr::MenuFormat;
                desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
                D3D12_CLEAR_VALUE clear{};
                clear.Format = hdr::MenuFormat;
                if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear, IID_PPV_ARGS(&menu))))
                    return false;
                device->CreateShaderResourceView(menu, nullptr, menuSrv.cpu);
                device->CreateShaderResourceView(game, nullptr, gameSrv.cpu);
                menuRtv = rtvHeap->GetCPUDescriptorHandleForHeapStart();
                menuRtv.ptr += static_cast<SIZE_T>(MaxBuffers) * rtvStep;
                device->CreateRenderTargetView(menu, nullptr, menuRtv);
                return true;
            }

            // Leaves the target ready to draw on, like the SDR path does.
            void DrawHdr(ID3D12Resource* target, D3D12_CPU_DESCRIPTOR_HANDLE rtv)
            {
                Turn(target, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
                Turn(game, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
                Turn(menu, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                list->CopyResource(game, target);
                const float clear[4]{};
                list->ClearRenderTargetView(menuRtv, clear, 0, nullptr);
                list->OMSetRenderTargets(1, &menuRtv, FALSE, nullptr);
                ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), list);

                Turn(target, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                Turn(game, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                Turn(menu, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                const D3D12_RESOURCE_DESC size = target->GetDesc();
                const D3D12_VIEWPORT whole{0, 0, static_cast<float>(size.Width), static_cast<float>(size.Height), 0, 1};
                const D3D12_RECT all{0, 0, static_cast<LONG>(size.Width), static_cast<LONG>(size.Height)};
                const hdr::Constants values = hdr::For(swapChain, space);
                list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
                list->SetGraphicsRootSignature(signature);
                list->SetPipelineState(pipeline);
                list->SetGraphicsRootDescriptorTable(0, menuSrv.gpu);
                list->SetGraphicsRootDescriptorTable(1, gameSrv.gpu);
                list->SetGraphicsRoot32BitConstants(2, sizeof(values) / 4, &values, 0);
                list->RSSetViewports(1, &whole);
                list->RSSetScissorRects(1, &all);
                list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                list->DrawInstanced(3, 1, 0, 0);
            }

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
            struct Srv
            {
                D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
                D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
            };
            struct Texture
            {
                ID3D12Resource* resource = nullptr;
                Srv srv;
                int width = 0;
                int height = 0;
            };
            std::unordered_map<const ImTextureData*, Texture> textures;
            struct Staging
            {
                ID3D12Resource* buffer = nullptr;
                unsigned char* mapped = nullptr;
                UINT64 size = 0;
                // The last frame that copies out of it.
                UINT64 busyUntil = 0;
            };
            std::vector<Staging> staged;
            struct Piece
            {
                ImTextureRect rect;
                // Where its pixels start in the buffer.
                UINT64 at = 0;
                bool blank = false;
            };
            std::vector<Piece> pieces;
            struct Retired
            {
                ID3D12Resource* resource;
                UINT64 after;
            };
            std::vector<Retired> retired;
            bool uploadFailed = false;
            hdr::Space space = hdr::Space::Sdr;
            bool hdrFailed = false;
            // The menu alone, and the game's picture under it. One of each, since our work runs in order on one queue.
            ID3D12Resource* menu = nullptr;
            ID3D12Resource* game = nullptr;
            D3D12_CPU_DESCRIPTOR_HANDLE menuRtv{};
            Srv menuSrv;
            Srv gameSrv;
            ID3D12RootSignature* signature = nullptr;
            ID3D12PipelineState* pipeline = nullptr;
            DXGI_FORMAT pipelineFormat = DXGI_FORMAT_UNKNOWN;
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
