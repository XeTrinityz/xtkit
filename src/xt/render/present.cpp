#include "xt/render/host.h"

#include <atomic>
#include <string>

#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_4.h>

#include "xt/core/hooks.h"
#include "xt/core/log.h"
#include "xt/mod.h"
#include "xt/render/dx.h"
#include "xt/render/hdr.h"

// The DXGI driver, for D3D11 and D3D12 games. It hooks every way a game presents and resizes a swap chain, and picks
// the backend from the swap chain's device.
namespace xt::render::dxgi
{
    namespace
    {
        using PresentFn = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT);
        using Present1Fn = HRESULT(WINAPI*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
        using ResizeBuffersFn = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
        using ResizeBuffers1Fn = HRESULT(WINAPI*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*,
            IUnknown* const*);
        using SetColorSpace1Fn = HRESULT(WINAPI*)(IDXGISwapChain3*, DXGI_COLOR_SPACE_TYPE);
        using CreateSwapChainFn = HRESULT(WINAPI*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
        using CreateForHwndFn = HRESULT(WINAPI*)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
            const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);

        // Slots in the swap chain's and the factory's tables.
        constexpr int PresentIndex = 8;
        constexpr int ResizeBuffersIndex = 13;
        constexpr int Present1Index = 22;
        constexpr int SetColorSpace1Index = 38;
        constexpr int ResizeBuffers1Index = 39;
        constexpr int CreateSwapChainIndex = 10;
        constexpr int CreateForHwndIndex = 15;

        PresentFn originalPresent = nullptr;
        Present1Fn originalPresent1 = nullptr;
        ResizeBuffersFn originalResizeBuffers = nullptr;
        ResizeBuffers1Fn originalResizeBuffers1 = nullptr;
        SetColorSpace1Fn originalSetColorSpace1 = nullptr;
        CreateSwapChainFn originalCreateSwapChain = nullptr;
        CreateForHwndFn originalCreateForHwnd = nullptr;

        // One present call can run another inside it, in dxgi or in a wrapper around it. Only the outer one draws.
        thread_local int depth = 0;

        struct Nested
        {
            Nested()
            {
                ++depth;
            }
            ~Nested()
            {
                --depth;
            }
        };

        std::unique_ptr<Backend> Make(void* surface)
        {
            auto* swapChain = static_cast<IDXGISwapChain*>(surface);
            ID3D11Device* device11 = nullptr;
            if (SUCCEEDED(swapChain->GetDevice(IID_PPV_ARGS(&device11))))
            {
                device11->Release();
                return MakeDx11(swapChain);
            }

            ID3D12Device* device12 = nullptr;
            if (SUCCEEDED(swapChain->GetDevice(IID_PPV_ARGS(&device12))))
            {
                device12->Release();
                return MakeDx12(swapChain);
            }

            log::Error("render device is neither d3d11 nor d3d12");
            return nullptr;
        }

        void Draw(IDXGISwapChain* swapChain, UINT flags)
        {
            // DXGI_PRESENT_TEST only asks whether presenting would work.
            if (depth > 1 || (flags & DXGI_PRESENT_TEST))
                return;
            DXGI_SWAP_CHAIN_DESC desc{};
            if (SUCCEEDED(swapChain->GetDesc(&desc)))
                host::Present(swapChain, desc.OutputWindow, &Make);
        }

        HRESULT Presented(IDXGISwapChain* swapChain, HRESULT result)
        {
            if (depth == 1 && (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET))
                host::Lost(swapChain);
            return result;
        }

        HRESULT WINAPI PresentDetour(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags)
        {
            hooks::Guard guard;
            Nested nested;
            Draw(swapChain, flags);
            return Presented(swapChain, originalPresent(swapChain, syncInterval, flags));
        }

        HRESULT WINAPI Present1Detour(IDXGISwapChain1* swapChain, UINT syncInterval, UINT flags,
            const DXGI_PRESENT_PARAMETERS* parameters)
        {
            hooks::Guard guard;
            Nested nested;
            Draw(swapChain, flags);
            return Presented(swapChain, originalPresent1(swapChain, syncInterval, flags, parameters));
        }

        HRESULT WINAPI ResizeBuffersDetour(IDXGISwapChain* swapChain, UINT count, UINT width, UINT height,
            DXGI_FORMAT format, UINT flags)
        {
            hooks::Guard guard;
            host::BeforeResize(swapChain);
            return originalResizeBuffers(swapChain, count, width, height, format, flags);
        }

        HRESULT WINAPI ResizeBuffers1Detour(IDXGISwapChain3* swapChain, UINT count, UINT width, UINT height,
            DXGI_FORMAT format, UINT flags, const UINT* nodeMasks, IUnknown* const* queues)
        {
            hooks::Guard guard;
            host::BeforeResize(static_cast<IDXGISwapChain*>(swapChain));
            return originalResizeBuffers1(swapChain, count, width, height, format, flags, nodeMasks, queues);
        }

        HRESULT WINAPI SetColorSpace1Detour(IDXGISwapChain3* swapChain, DXGI_COLOR_SPACE_TYPE space)
        {
            hooks::Guard guard;
            const HRESULT result = originalSetColorSpace1(swapChain, space);
            // Some games set it every frame.
            static std::atomic<int> said = -1;
            if (said.exchange(space) != space)
                log::Info("render the game set colour space {}, {:#x}", static_cast<int>(space), static_cast<unsigned>(result));
            if (SUCCEEDED(result))
                hdr::Note(swapChain, space);
            return result;
        }

        void Made(IDXGISwapChain* swapChain, IUnknown* device)
        {
            NoteDx12Queue(swapChain, device);
            // Its address can be that of one that's gone, which may have been in HDR.
            hdr::Note(swapChain, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
        }

        HRESULT WINAPI CreateSwapChainDetour(IDXGIFactory* factory, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc,
            IDXGISwapChain** swapChain)
        {
            hooks::Guard guard;
            const HRESULT result = originalCreateSwapChain(factory, device, desc, swapChain);
            if (SUCCEEDED(result) && swapChain)
                Made(*swapChain, device);
            return result;
        }

        HRESULT WINAPI CreateForHwndDetour(IDXGIFactory2* factory, IUnknown* device, HWND window,
            const DXGI_SWAP_CHAIN_DESC1* desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen, IDXGIOutput* output,
            IDXGISwapChain1** swapChain)
        {
            hooks::Guard guard;
            const HRESULT result = originalCreateForHwnd(factory, device, window, desc, fullscreen, output, swapChain);
            if (SUCCEEDED(result) && swapChain)
                Made(*swapChain, device);
            return result;
        }

        struct Targets
        {
            void* present = nullptr;
            void* resizeBuffers = nullptr;
            // Null on a system whose swap chains or factories don't have them.
            void* present1 = nullptr;
            void* resizeBuffers1 = nullptr;
            void* setColorSpace1 = nullptr;
            void* createSwapChain = nullptr;
            void* createForHwnd = nullptr;
        };

        void** Table(IUnknown* object)
        {
            return *reinterpret_cast<void***>(object);
        }

        // Every swap chain shares the same tables in dxgi.dll, and so does every factory, so a throwaway swap chain
        // tells us where to hook.
        bool Find(Targets& found)
        {
            WNDCLASSEXW type{sizeof(type)};
            type.lpfnWndProc = DefWindowProcW;
            type.hInstance = GetModuleHandleW(nullptr);
            const std::wstring className = mod::WideId() + L"Dummy";
            type.lpszClassName = className.c_str();
            RegisterClassExW(&type);
            const HWND hwnd = CreateWindowExW(0, type.lpszClassName, L"", WS_OVERLAPPED, 0, 0, 8, 8, nullptr,
                nullptr, type.hInstance, nullptr);

            DXGI_SWAP_CHAIN_DESC desc{};
            desc.BufferCount = 1;
            desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.OutputWindow = hwnd;
            desc.SampleDesc.Count = 1;
            desc.Windowed = TRUE;
            desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

            IDXGISwapChain* swapChain = nullptr;
            ID3D11Device* device = nullptr;
            ID3D11DeviceContext* context = nullptr;
            HRESULT result = E_FAIL;
            for (const auto driver : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
            {
                result = D3D11CreateDeviceAndSwapChain(nullptr, driver, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                    &desc, &swapChain, &device, nullptr, &context);
                if (SUCCEEDED(result))
                    break;
            }

            if (SUCCEEDED(result))
            {
                found.present = Table(swapChain)[PresentIndex];
                found.resizeBuffers = Table(swapChain)[ResizeBuffersIndex];

                IDXGISwapChain1* swapChain1 = nullptr;
                if (SUCCEEDED(swapChain->QueryInterface(IID_PPV_ARGS(&swapChain1))))
                {
                    found.present1 = Table(swapChain1)[Present1Index];
                    swapChain1->Release();
                }
                IDXGISwapChain3* swapChain3 = nullptr;
                if (SUCCEEDED(swapChain->QueryInterface(IID_PPV_ARGS(&swapChain3))))
                {
                    found.resizeBuffers1 = Table(swapChain3)[ResizeBuffers1Index];
                    found.setColorSpace1 = Table(swapChain3)[SetColorSpace1Index];
                    swapChain3->Release();
                }
                IDXGIFactory2* factory = nullptr;
                if (SUCCEEDED(swapChain->GetParent(IID_PPV_ARGS(&factory))))
                {
                    found.createSwapChain = Table(factory)[CreateSwapChainIndex];
                    found.createForHwnd = Table(factory)[CreateForHwndIndex];
                    factory->Release();
                }

                swapChain->Release();
                device->Release();
                context->Release();
            }
            else
            {
                log::Error("render dummy swap chain failed: {:#x}", static_cast<unsigned>(result));
            }

            DestroyWindow(hwnd);
            UnregisterClassW(type.lpszClassName, type.hInstance);
            return SUCCEEDED(result);
        }
    }

    bool Install()
    {
        Targets found;
        if (!Find(found))
            return false;

        HookDx12Queue();
        // Only a help for D3D12, which falls back to the queue it catches. So these may fail.
        if (found.createSwapChain)
            hooks::Create("CreateSwapChain", found.createSwapChain, &CreateSwapChainDetour, &originalCreateSwapChain);
        if (found.createForHwnd)
            hooks::Create("CreateSwapChainForHwnd", found.createForHwnd, &CreateForHwndDetour, &originalCreateForHwnd);

        // Without it a 10-bit game counts as SDR, unless the HDR setting says otherwise.
        if (found.setColorSpace1)
            hooks::Create("SetColorSpace1", found.setColorSpace1, &SetColorSpace1Detour, &originalSetColorSpace1);

        // The resizes first. Alone they do nothing, where a present alone would draw with no resize handling.
        if (!hooks::Create("ResizeBuffers", found.resizeBuffers, &ResizeBuffersDetour, &originalResizeBuffers))
            return false;
        if (found.resizeBuffers1)
            hooks::Create("ResizeBuffers1", found.resizeBuffers1, &ResizeBuffers1Detour, &originalResizeBuffers1);
        if (!hooks::Create("Present", found.present, &PresentDetour, &originalPresent))
            return false;
        if (found.present1)
            hooks::Create("Present1", found.present1, &Present1Detour, &originalPresent1);
        return true;
    }

    void Shutdown()
    {
        ReleaseDx12Queue();
    }
}
