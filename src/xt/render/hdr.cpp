#include "xt/render/hdr.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>

#include <d3dcompiler.h>
#include <windows.h>

#include "xt/core/log.h"
#include "xt/features/catalog.h"
#include "xt/render/dx.h"

namespace xt::render::hdr
{
    namespace
    {
        // The mix is done on gamma values like in an SDR game, so see-through parts and the edges of text look the same.
        constexpr char Source[] = R"(
Texture2D<float4> menu : register(t0);
Texture2D<float4> game : register(t1);
cbuffer Constants : register(b0) { float white; uint pq; };

static const float3x3 To2020 = {
    0.6274039, 0.3292830, 0.0433131,
    0.0690973, 0.9195404, 0.0113623,
    0.0163914, 0.0880133, 0.8955953 };

float3 FromSrgb(float3 c) { return c <= 0.04045 ? c / 12.92 : pow(abs((c + 0.055) / 1.055), 2.4); }
float3 ToGamma(float3 c) { return sign(c) * pow(abs(c), 1.0 / 2.2); }
float3 FromGamma(float3 c) { return sign(c) * pow(abs(c), 2.2); }

float3 PqToNits(float3 c)
{
    float3 p = pow(saturate(c), 1.0 / 78.84375);
    return 10000.0 * pow(max(p - 0.8359375, 0.0) / (18.8515625 - 18.6875 * p), 1.0 / 0.1593017578125);
}
float3 NitsToPq(float3 nits)
{
    float3 p = pow(saturate(nits / 10000.0), 0.1593017578125);
    return pow((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p), 78.84375);
}

float4 vs(uint id : SV_VertexID) : SV_Position
{
    return float4(id == 1 ? 3.0 : -1.0, id == 2 ? -3.0 : 1.0, 0.0, 1.0);
}

float4 ps(float4 at : SV_Position) : SV_Target
{
    int3 texel = int3(at.xy, 0);
    float4 over = menu.Load(texel);
    if (!any(over))
        discard;
    float4 under = game.Load(texel);
    float3 colour = FromSrgb(over.a > 0.0 ? saturate(over.rgb / over.a) : 0.0);
    if (pq)
        colour = mul(To2020, colour);
    float3 behind = pq ? PqToNits(under.rgb) / white : under.rgb * 80.0 / white;
    float3 mixed = FromGamma(ToGamma(colour) * over.a + ToGamma(behind) * (1.0 - over.a)) * white;
    return float4(pq ? NitsToPq(mixed) : mixed / 80.0, under.a);
}
)";

        struct Known
        {
            IDXGISwapChain* swapChain = nullptr;
            DXGI_COLOR_SPACE_TYPE space = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        };
        std::mutex lock;
        // Only the last few, as a game makes one or two.
        std::array<Known, 4> known{};
        size_t next = 0;

        std::atomic<bool> possible = false;
        std::atomic<bool> active = false;

        // On an SDR screen Windows shows scRGB's 1.0 as plain white, so there's no room above it.
        bool ScreenIsHdr(IDXGISwapChain* swapChain)
        {
            static IDXGISwapChain* asked = nullptr;
            static ULONGLONG askedAt = 0;
            static bool answer = true;
            const ULONGLONG now = GetTickCount64();
            if (asked == swapChain && now - askedAt < 2000)
                return answer;
            asked = swapChain;
            askedAt = now;
            answer = true;
            IDXGIOutput* output = nullptr;
            if (FAILED(swapChain->GetContainingOutput(&output)))
                return answer;
            IDXGIOutput6* output6 = nullptr;
            DXGI_OUTPUT_DESC1 desc{};
            if (SUCCEEDED(output->QueryInterface(IID_PPV_ARGS(&output6))) && SUCCEEDED(output6->GetDesc1(&desc)))
                answer = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            Release(output6);
            Release(output);
            return answer;
        }
    }

    Space Of(IDXGISwapChain* swapChain, const DXGI_SWAP_CHAIN_DESC& desc)
    {
        const DXGI_FORMAT format = desc.BufferDesc.Format;
        const bool wide = format == DXGI_FORMAT_R16G16B16A16_FLOAT;
        const bool ten = format == DXGI_FORMAT_R10G10B10A2_UNORM;
        // The copy under the menu can't be read with several samples to a pixel.
        possible = (wide || ten) && desc.SampleDesc.Count <= 1;

        static const auto setting = dynamic_cast<const Choice*>(catalog::Find("settings.menu.hdr"));
        const int pick = setting ? setting->Index() : 0;
        Space space = Space::Sdr;
        if (possible && pick != 2)
        {
            if (wide)
                space = Space::ScRgb;
            else if (pick == 1)
                space = Space::Pq;
            else
            {
                std::scoped_lock held(lock);
                const auto at = std::ranges::find(known, swapChain, &Known::swapChain);
                static bool told = false;
                if (at != known.end() && at->space == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)
                    space = Space::Pq;
                // It may have gone HDR before our hooks went in, and there's no telling now.
                else if (at == known.end() && !told)
                {
                    told = true;
                    log::Info("render 10-bit swap chain is older than our hooks, taken for SDR. In HDR, set HDR to On in Settings");
                }
            }
        }
        active = space != Space::Sdr;

        static Space said = Space::Sdr;
        if (space != said)
            log::Info("render menu drawn for {}", space == Space::Pq ? "HDR10" : space == Space::ScRgb ? "scRGB HDR" : "SDR");
        said = space;
        return space;
    }

    Constants For(IDXGISwapChain* swapChain, Space space)
    {
        static const auto brightness = dynamic_cast<const Slider*>(catalog::Find("settings.menu.hdrwhite"));
        const bool pq = space == Space::Pq;
        const float white = brightness ? brightness->Value() : 200.0f;
        return {pq || ScreenIsHdr(swapChain) ? white : 80.0f, pq ? 1u : 0u};
    }

    void Note(IDXGISwapChain* swapChain, DXGI_COLOR_SPACE_TYPE space)
    {
        std::scoped_lock held(lock);
        for (Known& entry : known)
            if (entry.swapChain == swapChain)
            {
                entry.space = space;
                return;
            }
        known[next++ % known.size()] = {swapChain, space};
    }

    bool Possible()
    {
        return possible;
    }

    bool Active()
    {
        return active;
    }

    ID3DBlob* Compile(const char* entry)
    {
        ID3DBlob* code = nullptr;
        ID3DBlob* errors = nullptr;
        const HRESULT result = D3DCompile(Source, sizeof(Source) - 1, nullptr, nullptr, nullptr, entry,
            std::strcmp(entry, "vs") == 0 ? "vs_4_0" : "ps_4_0", 0, 0, &code, &errors);
        if (FAILED(result))
        {
            log::Error("render HDR shader {}: {}", entry, errors ? static_cast<const char*>(errors->GetBufferPointer()) : "no message");
            Release(code);
        }
        Release(errors);
        return code;
    }
}
