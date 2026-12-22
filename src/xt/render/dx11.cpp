#include "xt/render/dx.h"

#include <d3d11.h>
#include <dxgi.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>

#include "xt/core/log.h"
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
                backBuffer->Release();
                if (FAILED(result))
                {
                    if (!targetFailed)
                        log::Error("render d3d11 target failed: {:#x}", static_cast<unsigned>(result));
                    targetFailed = true;
                    return Alive();
                }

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
                Release(context);
                Release(device);
            }

        private:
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
