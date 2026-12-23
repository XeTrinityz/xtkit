#include "xt/render/dx.h"

#include <bit>

#include <d3d11_1.h>
#include <dxgi.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>

#include "xt/core/log.h"
#include "xt/render/hdr.h"
#include "xt/ui/gameart.h"

namespace xt::render
{
    namespace
    {
        class Dx11 final : public Backend
        {
        public:
            bool Init(IDXGISwapChain* target)
            {
                swapChain = target;
                if (FAILED(swapChain->GetDevice(IID_PPV_ARGS(&device))))
                    return false;
                device->GetImmediateContext(&context);
                initialized = ImGui_ImplDX11_Init(device, context);
                if (initialized)
                    ui::gameart::Start(device);
                return initialized;
            }

            const char* Name() const override
            {
                return "d3d11";
            }

            bool NewFrame() override
            {
                ImGui_ImplDX11_NewFrame();
                return true;
            }

            bool Render() override
            {
                ID3D11Texture2D* backBuffer = nullptr;
                ID3D11RenderTargetView* target = nullptr;
                if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer))))
                    return Alive();
                const HRESULT result = device->CreateRenderTargetView(backBuffer, nullptr, &target);
                if (FAILED(result))
                {
                    backBuffer->Release();
                    if (!targetFailed)
                        log::Error("render d3d11 target failed: {:#x}", static_cast<unsigned>(result));
                    targetFailed = true;
                    return Alive();
                }

                DXGI_SWAP_CHAIN_DESC desc{};
                swapChain->GetDesc(&desc);
                const hdr::Space space = hdrFailed ? hdr::Space::Sdr : hdr::Of(swapChain, desc);
                if (space != hdr::Space::Sdr)
                {
                    if (ReadyHdr(backBuffer))
                    {
                        DrawHdr(backBuffer, target, hdr::For(swapChain, space));
                        Release(target);
                        Release(backBuffer);
                        return true;
                    }
                    if (!Alive())
                    {
                        Release(target);
                        Release(backBuffer);
                        return false;
                    }
                    log::Error("render d3d11 HDR failed, the menu is drawn for SDR");
                    hdrFailed = true;
                }
                else
                    DropPictures();
                Release(backBuffer);

                // The ImGui backend puts back the state it changes, except the render targets.
                ID3D11RenderTargetView* savedTargets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
                ID3D11DepthStencilView* savedDepth = nullptr;
                context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, savedTargets, &savedDepth);

                context->OMSetRenderTargets(1, &target, nullptr);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

                context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, savedTargets, savedDepth);
                for (auto& saved : savedTargets)
                    Release(saved);
                Release(savedDepth);
                Release(target);
                return true;
            }

            void BeforeResize() override
            {
            }

            void Shutdown() override
            {
                ui::gameart::Stop();
                if (initialized)
                    ImGui_ImplDX11_Shutdown();
                initialized = false;
                DropPictures();
                Release(constants);
                Release(pixel);
                Release(vertex);
                Release(ourState);
                Release(context1);
                Release(context);
                Release(device);
            }

        private:
            void DropPictures()
            {
                Release(menuView);
                Release(menuTarget);
                Release(menu);
                Release(gameView);
                Release(game);
            }

            // What stays the same whatever the game's size.
            bool ReadyShaders()
            {
                if (ourState)
                    return true;
                ID3D11Device1* device1 = nullptr;
                if (FAILED(device->QueryInterface(IID_PPV_ARGS(&device1))))
                    return false;
                Release(context1);
                Release(vertex);
                Release(pixel);
                Release(constants);
                bool ok = SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(&context1)));
                ID3DBlob* vs = hdr::Compile("vs");
                ID3DBlob* ps = hdr::Compile("ps");
                ok = ok && vs && ps &&
                     SUCCEEDED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vertex)) &&
                     SUCCEEDED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &pixel));
                Release(vs);
                Release(ps);
                const CD3D11_BUFFER_DESC desc(16, D3D11_BIND_CONSTANT_BUFFER);
                ok = ok && SUCCEEDED(device->CreateBuffer(&desc, nullptr, &constants));
                const D3D_FEATURE_LEVEL level = device->GetFeatureLevel();
                const UINT flags = device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED
                                       ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED
                                       : 0;
                ok = ok && SUCCEEDED(device1->CreateDeviceContextState(flags, &level, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device1),
                               nullptr, &ourState));
                Release(device1);
                return ok;
            }

            bool ReadyHdr(ID3D11Texture2D* backBuffer)
            {
                if (!ReadyShaders())
                    return false;
                D3D11_TEXTURE2D_DESC want{};
                backBuffer->GetDesc(&want);
                if (game)
                {
                    D3D11_TEXTURE2D_DESC have{};
                    game->GetDesc(&have);
                    if (have.Width == want.Width && have.Height == want.Height && have.Format == want.Format)
                        return true;
                }
                DropPictures();
                width = static_cast<float>(want.Width);
                height = static_cast<float>(want.Height);
                const CD3D11_TEXTURE2D_DESC gameDesc(want.Format, want.Width, want.Height, 1, 1, D3D11_BIND_SHADER_RESOURCE);
                const CD3D11_TEXTURE2D_DESC menuDesc(hdr::MenuFormat, want.Width, want.Height, 1, 1,
                    D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET);
                if (SUCCEEDED(device->CreateTexture2D(&menuDesc, nullptr, &menu)) &&
                    SUCCEEDED(device->CreateRenderTargetView(menu, nullptr, &menuTarget)) &&
                    SUCCEEDED(device->CreateShaderResourceView(menu, nullptr, &menuView)) &&
                    SUCCEEDED(device->CreateTexture2D(&gameDesc, nullptr, &game)) &&
                    SUCCEEDED(device->CreateShaderResourceView(game, nullptr, &gameView)))
                    return true;
                DropPictures();
                return false;
            }

            // In a state of our own, so whatever the game had bound comes back as it was.
            void DrawHdr(ID3D11Texture2D* backBuffer, ID3D11RenderTargetView* target, const hdr::Constants& values)
            {
                ID3DDeviceContextState* games = nullptr;
                context1->SwapDeviceContextState(ourState, &games);
                context->CopyResource(game, backBuffer);
                const float clear[4]{};
                context->ClearRenderTargetView(menuTarget, clear);
                context->OMSetRenderTargets(1, &menuTarget, nullptr);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

                context->ClearState();
                const float data[4] = {values.white, std::bit_cast<float>(values.pq)};
                context->UpdateSubresource(constants, 0, nullptr, data, 0, 0);
                const D3D11_VIEWPORT whole{0, 0, width, height, 0, 1};
                ID3D11ShaderResourceView* views[] = {menuView, gameView};
                context->RSSetViewports(1, &whole);
                context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                context->VSSetShader(vertex, nullptr, 0);
                context->PSSetShader(pixel, nullptr, 0);
                context->PSSetConstantBuffers(0, 1, &constants);
                context->PSSetShaderResources(0, 2, views);
                context->OMSetRenderTargets(1, &target, nullptr);
                context->Draw(3, 0);
                context->ClearState();
                context1->SwapDeviceContextState(games, nullptr);
                Release(games);
            }

            // Nothing made on a removed device works again, so the whole backend starts over on the game's new one.
            bool Alive() const
            {
                return device->GetDeviceRemovedReason() == S_OK;
            }

            IDXGISwapChain* swapChain = nullptr;
            ID3D11Device* device = nullptr;
            ID3D11DeviceContext* context = nullptr;
            bool initialized = false;
            bool targetFailed = false;
            bool hdrFailed = false;
            ID3D11DeviceContext1* context1 = nullptr;
            ID3DDeviceContextState* ourState = nullptr;
            ID3D11VertexShader* vertex = nullptr;
            ID3D11PixelShader* pixel = nullptr;
            ID3D11Buffer* constants = nullptr;
            // The menu alone, and the game's picture under it.
            ID3D11Texture2D* menu = nullptr;
            ID3D11RenderTargetView* menuTarget = nullptr;
            ID3D11ShaderResourceView* menuView = nullptr;
            ID3D11Texture2D* game = nullptr;
            ID3D11ShaderResourceView* gameView = nullptr;
            float width = 0;
            float height = 0;
        };
    }

    std::unique_ptr<Backend> MakeDx11(IDXGISwapChain* swapChain)
    {
        auto backend = std::make_unique<Dx11>();
        if (backend->Init(swapChain))
            return backend;
        backend->Shutdown();
        return nullptr;
    }
}
