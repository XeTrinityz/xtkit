#include "xt/ui/gameart.h"

#include <algorithm>
#include <unordered_map>

#include <d3d11.h>
#include <d3dcompiler.h>
#include <imgui_impl_dx11.h>

#include "xt/core/log.h"

namespace xt::ui::gameart
{
    namespace
    {
        // The ImGui backend's pixel input. The picture's shape comes from one channel and its colour from the vertex.
        constexpr char Source[] = R"(
struct PS_INPUT { float4 pos : SV_POSITION; float4 col : COLOR0; float2 uv : TEXCOORD0; };
sampler sampler0;
Texture2D texture0;
float4 red(PS_INPUT input) : SV_Target { return float4(input.col.rgb, input.col.a * texture0.Sample(sampler0, input.uv).r); }
float4 alpha(PS_INPUT input) : SV_Target { return float4(input.col.rgb, input.col.a * texture0.Sample(sampler0, input.uv).a); }
)";

        enum class Kind
        {
            Bad,
            Colour,
            Red,
            Alpha,
        };

        struct Known
        {
            Kind kind = Kind::Bad;
            float aspect = 1.0f;
        };

        // Render thread only.
        ID3D11Device* device = nullptr;
        ID3D11PixelShader* fromRed = nullptr;
        ID3D11PixelShader* fromAlpha = nullptr;
        std::unordered_map<void*, Known> known;

        ID3D11PixelShader* Compile(const char* entry)
        {
            ID3DBlob* code = nullptr;
            ID3DBlob* errors = nullptr;
            const HRESULT result =
                D3DCompile(Source, sizeof(Source) - 1, nullptr, nullptr, nullptr, entry, "ps_4_0", 0, 0, &code, &errors);
            if (errors)
            {
                log::Error("game art shader {}: {}", entry, static_cast<const char*>(errors->GetBufferPointer()));
                errors->Release();
            }
            if (FAILED(result) || !code)
                return nullptr;
            ID3D11PixelShader* shader = nullptr;
            device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &shader);
            code->Release();
            return shader;
        }

        Kind KindOf(DXGI_FORMAT format)
        {
            switch (format)
            {
            case DXGI_FORMAT_R8_UNORM:
            case DXGI_FORMAT_R8_TYPELESS:
            case DXGI_FORMAT_R16_UNORM:
            case DXGI_FORMAT_BC4_UNORM:
            case DXGI_FORMAT_BC4_TYPELESS:
                return Kind::Red;
            case DXGI_FORMAT_A8_UNORM:
                return Kind::Alpha;
            default:
                return Kind::Colour;
            }
        }

        // Asked once per view. A view from another device can't be drawn on ours.
        Known Look(ID3D11ShaderResourceView* view)
        {
            Known found;
            ID3D11Device* owner = nullptr;
            view->GetDevice(&owner);
            const bool ours = owner == device;
            if (owner)
                owner->Release();
            if (!ours)
                return found;
            D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
            view->GetDesc(&desc);
            if (desc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
                return found;
            found.kind = KindOf(desc.Format);
            ID3D11Resource* resource = nullptr;
            view->GetResource(&resource);
            ID3D11Texture2D* texture = nullptr;
            if (resource && SUCCEEDED(resource->QueryInterface(IID_PPV_ARGS(&texture))))
            {
                D3D11_TEXTURE2D_DESC size{};
                texture->GetDesc(&size);
                if (size.Width > 0 && size.Height > 0)
                    found.aspect = static_cast<float>(size.Width) / static_cast<float>(size.Height);
                texture->Release();
            }
            if (resource)
                resource->Release();
            return found;
        }

        void UseShader(ID3D11PixelShader* shader)
        {
            const auto* state = static_cast<ImGui_ImplDX11_RenderState*>(ImGui::GetPlatformIO().Renderer_RenderState);
            if (state && shader)
                state->DeviceContext->PSSetShader(shader, nullptr, 0);
        }

        void UseRed(const ImDrawList*, const ImDrawCmd*)
        {
            UseShader(fromRed);
        }

        void UseAlpha(const ImDrawList*, const ImDrawCmd*)
        {
            UseShader(fromAlpha);
        }
    }

    bool Draw(void* texture, ImVec2 min, ImVec2 max, ImU32 tint, ImDrawList* list)
    {
        if (!texture || !device || max.x <= min.x || max.y <= min.y)
            return false;
        auto at = known.find(texture);
        if (at == known.end())
            at = known.emplace(texture, Look(static_cast<ID3D11ShaderResourceView*>(texture))).first;
        const Known& picture = at->second;
        if (picture.kind == Kind::Bad)
            return false;
        const bool shape = picture.kind != Kind::Colour;
        if (shape && (!fromRed || !fromAlpha))
            return false;

        const float width = max.x - min.x;
        const float height = max.y - min.y;
        const ImVec2 size = picture.aspect * height > width ? ImVec2(width, width / picture.aspect)
                                                            : ImVec2(height * picture.aspect, height);
        const ImVec2 corner((min.x + max.x - size.x) * 0.5f, (min.y + max.y - size.y) * 0.5f);
        if (!list)
            list = ImGui::GetWindowDrawList();
        if (shape)
            list->AddCallback(picture.kind == Kind::Red ? UseRed : UseAlpha, nullptr);
        list->AddImage(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(texture))), corner,
            ImVec2(corner.x + size.x, corner.y + size.y), ImVec2(0, 0), ImVec2(1, 1),
            shape ? tint : (tint | IM_COL32(255, 255, 255, 0)));
        if (shape)
            list->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
        return true;
    }

    void Start(ID3D11Device* from)
    {
        Stop();
        device = from;
        device->AddRef();
        fromRed = Compile("red");
        fromAlpha = Compile("alpha");
        if (!fromRed || !fromAlpha)
            log::Error("game art shaders failed to build, one-channel pictures show the glyph");
    }

    void Stop()
    {
        known.clear();
        if (fromRed)
            fromRed->Release();
        if (fromAlpha)
            fromAlpha->Release();
        if (device)
            device->Release();
        fromRed = nullptr;
        fromAlpha = nullptr;
        device = nullptr;
    }
}
