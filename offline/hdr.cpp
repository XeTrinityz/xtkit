#include "scene.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <string>
#include <vector>

#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <imgui.h>

#include "stage.h"
#include "xt/core/hooks.h"
#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/render/dx.h"
#include "xt/render/hdr.h"
#include "xt/render/host.h"

// The real D3D11 and D3D12 backends on swap chains with no window, in SDR, HDR10 and scRGB. A few patches are drawn over
// a known colour and the pixels read back.
namespace offline
{
    using stage::Check;

    namespace
    {
        using namespace xt::render;

        constexpr float White = 200.0f;
        using Colour = std::array<float, 4>;

        float Pq(float nits)
        {
            const float p = std::pow(nits / 10000.0f, 0.1593017578125f);
            return std::pow((0.8359375f + 18.8515625f * p) / (1.0f + 18.6875f * p), 78.84375f);
        }

        float Linear(float c)
        {
            return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }

        float Half(uint16_t bits)
        {
            const int exponent = (bits >> 10) & 31;
            const float part = static_cast<float>(bits & 1023);
            const float size = exponent ? std::ldexp(1.0f + part / 1024.0f, exponent - 15) : std::ldexp(part, -24);
            return bits & 0x8000 ? -size : size;
        }

        Colour Decode(const uint8_t* at, DXGI_FORMAT format)
        {
            if (format == DXGI_FORMAT_R16G16B16A16_FLOAT)
            {
                std::array<uint16_t, 4> raw{};
                std::memcpy(raw.data(), at, sizeof(raw));
                return {Half(raw[0]), Half(raw[1]), Half(raw[2]), Half(raw[3])};
            }
            uint32_t raw = 0;
            std::memcpy(&raw, at, sizeof(raw));
            if (format == DXGI_FORMAT_R10G10B10A2_UNORM)
                return {static_cast<float>(raw & 1023) / 1023.0f, static_cast<float>((raw >> 10) & 1023) / 1023.0f,
                    static_cast<float>((raw >> 20) & 1023) / 1023.0f, 1.0f};
            return {static_cast<float>(raw & 255) / 255.0f, static_cast<float>((raw >> 8) & 255) / 255.0f,
                static_cast<float>((raw >> 16) & 255) / 255.0f, 1.0f};
        }

        // The game's half: a device, a swap chain and one clear a frame.
        struct Game
        {
            bool twelve = false;
            DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
            IDXGIFactory2* factory = nullptr;
            IDXGISwapChain1* chain1 = nullptr;
            IDXGISwapChain3* chain = nullptr;
            ID3D11Device* device11 = nullptr;
            ID3D11DeviceContext* context = nullptr;
            ID3D12Device* device12 = nullptr;
            ID3D12CommandQueue* queue = nullptr;
            ID3D12CommandAllocator* allocator = nullptr;
            ID3D12GraphicsCommandList* list = nullptr;
            ID3D12DescriptorHeap* heap = nullptr;
            ID3D12Fence* fence = nullptr;
            UINT64 done = 0;

            bool Start(UINT width, UINT height)
            {
                if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))))
                    return false;
                IUnknown* with = nullptr;
                if (twelve)
                {
                    const D3D12_COMMAND_QUEUE_DESC queueDesc{D3D12_COMMAND_LIST_TYPE_DIRECT};
                    const D3D12_DESCRIPTOR_HEAP_DESC heapDesc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1};
                    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device12))) ||
                        FAILED(device12->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue))) ||
                        FAILED(device12->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&heap))) ||
                        FAILED(device12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))) ||
                        FAILED(device12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr,
                            IID_PPV_ARGS(&list))) ||
                        FAILED(device12->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))))
                        return false;
                    list->Close();
                    with = queue;
                }
                else
                {
                    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                            &device11, nullptr, &context)))
                        return false;
                    with = device11;
                }
                DXGI_SWAP_CHAIN_DESC1 desc{};
                desc.Width = width;
                desc.Height = height;
                desc.Format = format;
                desc.SampleDesc.Count = 1;
                desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                desc.BufferCount = 2;
                desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
                if (FAILED(factory->CreateSwapChainForComposition(with, &desc, nullptr, &chain1)) ||
                    FAILED(chain1->QueryInterface(IID_PPV_ARGS(&chain))))
                    return false;
                NoteDx12Queue(chain, with);
                return true;
            }

            void Run()
            {
                list->Close();
                ID3D12CommandList* lists[] = {list};
                queue->ExecuteCommandLists(1, lists);
                queue->Signal(fence, ++done);
                // With no event it returns once the value is reached.
                fence->SetEventOnCompletion(done, nullptr);
            }

            void Turn(ID3D12Resource* buffer, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
            {
                D3D12_RESOURCE_BARRIER barrier{};
                barrier.Transition = {buffer, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
                list->ResourceBarrier(1, &barrier);
            }

            ID3D12Resource* Open()
            {
                ID3D12Resource* buffer = nullptr;
                chain->GetBuffer(chain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&buffer));
                allocator->Reset();
                list->Reset(allocator, nullptr);
                return buffer;
            }

            void Clear(const Colour& colour)
            {
                if (!twelve)
                {
                    ID3D11Texture2D* buffer = nullptr;
                    ID3D11RenderTargetView* view = nullptr;
                    chain->GetBuffer(0, IID_PPV_ARGS(&buffer));
                    device11->CreateRenderTargetView(buffer, nullptr, &view);
                    context->ClearRenderTargetView(view, colour.data());
                    // Left bound, as a game would, so the kit has to put it back.
                    context->OMSetRenderTargets(1, &view, nullptr);
                    Release(view);
                    Release(buffer);
                    return;
                }
                ID3D12Resource* buffer = Open();
                const auto view = heap->GetCPUDescriptorHandleForHeapStart();
                device12->CreateRenderTargetView(buffer, nullptr, view);
                Turn(buffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
                list->ClearRenderTargetView(view, colour.data(), 0, nullptr);
                Turn(buffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
                Run();
                Release(buffer);
            }

            // The pixels in the middle of the patches, `count` of them, 40 apart.
            std::vector<Colour> Read(int count)
            {
                std::vector<Colour> found;
                const UINT size = format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4;
                const auto take = [&](const uint8_t* data, size_t pitch) {
                    for (int i = 0; i < count; ++i)
                        found.push_back(Decode(data + 20 * pitch + static_cast<size_t>(20 + 40 * i) * size, format));
                };
                if (!twelve)
                {
                    ID3D11Texture2D* buffer = nullptr;
                    ID3D11Texture2D* copy = nullptr;
                    chain->GetBuffer(0, IID_PPV_ARGS(&buffer));
                    D3D11_TEXTURE2D_DESC desc{};
                    buffer->GetDesc(&desc);
                    desc.Usage = D3D11_USAGE_STAGING;
                    desc.BindFlags = 0;
                    desc.MiscFlags = 0;
                    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                    D3D11_MAPPED_SUBRESOURCE map{};
                    if (SUCCEEDED(device11->CreateTexture2D(&desc, nullptr, &copy)))
                    {
                        context->CopyResource(copy, buffer);
                        if (SUCCEEDED(context->Map(copy, 0, D3D11_MAP_READ, 0, &map)))
                        {
                            take(static_cast<const uint8_t*>(map.pData), map.RowPitch);
                            context->Unmap(copy, 0);
                        }
                    }
                    Release(copy);
                    Release(buffer);
                    return found;
                }
                ID3D12Resource* buffer = Open();
                const D3D12_RESOURCE_DESC desc = buffer->GetDesc();
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT print{};
                UINT64 bytes = 0;
                device12->GetCopyableFootprints(&desc, 0, 1, 0, &print, nullptr, nullptr, &bytes);
                D3D12_HEAP_PROPERTIES readable{};
                readable.Type = D3D12_HEAP_TYPE_READBACK;
                D3D12_RESOURCE_DESC flat{};
                flat.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                flat.Width = bytes;
                flat.Height = 1;
                flat.DepthOrArraySize = 1;
                flat.MipLevels = 1;
                flat.SampleDesc.Count = 1;
                flat.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                ID3D12Resource* copy = nullptr;
                device12->CreateCommittedResource(&readable, D3D12_HEAP_FLAG_NONE, &flat, D3D12_RESOURCE_STATE_COPY_DEST,
                    nullptr, IID_PPV_ARGS(&copy));
                D3D12_TEXTURE_COPY_LOCATION to{};
                to.pResource = copy;
                to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                to.PlacedFootprint = print;
                D3D12_TEXTURE_COPY_LOCATION from{};
                from.pResource = buffer;
                from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                Turn(buffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
                list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
                Turn(buffer, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
                Run();
                void* data = nullptr;
                if (copy && SUCCEEDED(copy->Map(0, nullptr, &data)))
                {
                    take(static_cast<const uint8_t*>(data), print.Footprint.RowPitch);
                    copy->Unmap(0, nullptr);
                }
                Release(copy);
                Release(buffer);
                return found;
            }

            void Stop()
            {
                Release(chain);
                Release(chain1);
                Release(factory);
                Release(context);
                Release(device11);
                Release(list);
                Release(allocator);
                Release(heap);
                Release(fence);
                Release(queue);
                Release(device12);
            }
        };

        // What a patch over the game's picture should come out as. The colours are the menu's own, before HDR.
        Colour Expected(hdr::Space space, const Colour& patch, const Colour& under)
        {
            Colour out = under;
            if (patch[3] <= 0)
                return out;
            Colour colour{};
            for (size_t i = 0; i < 3; ++i)
                colour[i] = Linear(patch[i]);
            if (space == hdr::Space::Pq)
                colour = {0.6274039f * colour[0] + 0.3292830f * colour[1] + 0.0433131f * colour[2],
                    0.0690973f * colour[0] + 0.9195404f * colour[1] + 0.0113623f * colour[2],
                    0.0163914f * colour[0] + 0.0880133f * colour[1] + 0.8955953f * colour[2]};
            for (size_t i = 0; i < 3; ++i)
            {
                if (space == hdr::Space::Sdr)
                {
                    out[i] = patch[i] * patch[3] + under[i] * (1 - patch[3]);
                    continue;
                }
                // The game's picture is 400 nits in both, twice the menu's white.
                const float mixed = std::pow(colour[i], 1 / 2.2f) * patch[3] + std::pow(400.0f / White, 1 / 2.2f) * (1 - patch[3]);
                const float nits = std::pow(mixed, 2.2f) * White;
                out[i] = space == hdr::Space::Pq ? Pq(nits) : nits / 80.0f;
            }
            return out;
        }

        void Round(Game& game, Backend& backend, hdr::Space space, float width, float height, const std::string& name)
        {
            const float level = space == hdr::Space::Pq ? Pq(400.0f) : space == hdr::Space::ScRgb ? 5.0f : 0.8f;
            const Colour under{level, level, level, 1.0f};
            // Solid white, a solid red, half black, half white, and nothing.
            constexpr std::array<Colour, 5> Patches{
                {{1, 1, 1, 1}, {1, 0, 0, 1}, {0, 0, 0, 0.50196f}, {1, 1, 1, 0.50196f}, {0, 0, 0, 0}}};
            game.Clear(under);
            if (!backend.NewFrame())
            {
                Check(false, name + " starts a frame");
                return;
            }
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(width, height);
            io.DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            for (size_t i = 0; i < Patches.size(); ++i)
            {
                const auto& p = Patches[i];
                const float x = 40.0f * static_cast<float>(i);
                ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(x, 0), ImVec2(x + 40, 40),
                    ImGui::ColorConvertFloat4ToU32(ImVec4(p[0], p[1], p[2], p[3])));
            }
            ImGui::Render();
            Check(backend.Render(), name + " draws");
            if (!game.twelve)
            {
                ID3D11RenderTargetView* bound = nullptr;
                game.context->OMGetRenderTargets(1, &bound, nullptr);
                Check(bound != nullptr, name + " leaves the game's target bound");
                Release(bound);
            }
            const auto found = game.Read(static_cast<int>(Patches.size()));
            if (found.size() != Patches.size())
            {
                Check(false, name + " reads back");
                return;
            }
            for (size_t i = 0; i < Patches.size(); ++i)
            {
                const Colour want = Expected(space, Patches[i], under);
                bool close = true;
                for (size_t c = 0; c < 3; ++c)
                    close = close && std::abs(found[i][c] - want[c]) <= 0.004f * std::max(1.0f, want[c]);
                Check(close, std::format("{} patch {} is {:.3f} {:.3f} {:.3f}, got {:.3f} {:.3f} {:.3f}", name, i, want[0], want[1],
                                 want[2], found[i][0], found[i][1], found[i][2]));
            }
            game.chain->Present(0, 0);
        }

        void Play()
        {
            ImGuiContext* stages = ImGui::GetCurrentContext();
            Check(dxgi::Install(), "the swap chain hooks go in");
            xt::hooks::EnableAll();
            auto& setting = dynamic_cast<xt::Choice&>(*xt::catalog::Find("settings.menu.hdr"));
            for (const bool twelve : {false, true})
                for (const auto format : {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R16G16B16A16_FLOAT})
                {
                    const std::string name = std::format("{} {}", twelve ? "d3d12" : "d3d11",
                        format == DXGI_FORMAT_R8G8B8A8_UNORM ? "8-bit" : format == DXGI_FORMAT_R10G10B10A2_UNORM ? "10-bit" : "float");
                    ImGui::SetCurrentContext(ImGui::CreateContext());
                    ImGui::GetIO().IniFilename = nullptr;
                    Game game{.twelve = twelve, .format = format};
                    auto backend = game.Start(256, 64) ? (twelve ? MakeDx12(game.chain) : MakeDx11(game.chain)) : nullptr;
                    Check(backend != nullptr, name + " starts");
                    if (backend)
                    {
                        const bool wide = format == DXGI_FORMAT_R16G16B16A16_FLOAT;
                        const bool ten = format == DXGI_FORMAT_R10G10B10A2_UNORM;
                        Round(game, *backend, wide ? hdr::Space::ScRgb : hdr::Space::Sdr, 256, 64, name + " as made");
                        Check(hdr::Possible() == (wide || ten) && hdr::Active() == wide, name + " shows the right settings");
                        if (ten)
                        {
                            Check(SUCCEEDED(game.chain->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)),
                                name + " goes HDR10");
                            Round(game, *backend, hdr::Space::Pq, 256, 64, name + " HDR10");
                            backend->BeforeResize();
                            Check(SUCCEEDED(game.chain->ResizeBuffers(0, 320, 80, DXGI_FORMAT_UNKNOWN, 0)), name + " resizes");
                            Round(game, *backend, hdr::Space::Pq, 320, 80, name + " HDR10 resized");
                            setting.Pick(2);
                            Round(game, *backend, hdr::Space::Sdr, 320, 80, name + " HDR10 with HDR off");
                            setting.Pick(0);
                            game.chain->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
                            Round(game, *backend, hdr::Space::Sdr, 320, 80, name + " back in SDR");
                            setting.Pick(1);
                            Round(game, *backend, hdr::Space::Pq, 320, 80, name + " with HDR on");
                            setting.Pick(0);
                        }
                        backend->Shutdown();
                    }
                    backend.reset();
                    ReleaseDx12Queue();
                    game.Stop();
                    ImGui::DestroyContext();
                    ImGui::SetCurrentContext(stages);
                }
            Check(xt::hooks::RemoveAll(), "the hooks come out");
        }
    }

    std::span<const Scene> HdrScenes()
    {
        static constexpr Scene Table[] = {{"hdr", [] {}, &Play}};
        return Table;
    }
}
