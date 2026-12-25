#include "xt/unreal/bounds.h"

#include <array>
#include <cstdint>
#include <cstring>

#include "xt/unreal/engine.h"
#include "xt/unreal/gamethread.h"
#include "xt/unreal/reflect.h"

namespace xt::unreal::bounds
{
    std::optional<Box> Of(ue::UObject* component)
    {
        if (!component)
            return std::nullopt;
        static ue::UObject* library = nullptr;
        if (!library)
            library = engine::FindObject("KismetSystemLibrary /Script/Engine.Default__KismetSystemLibrary");
        const auto function = library ? engine::FindFunction(library, "GetComponentBounds") : nullptr;
        if (!function)
            return std::nullopt;
        static const auto in = reflect::FieldOffset(function, "Component");
        static const auto middle = reflect::FieldOffset(function, "Origin");
        static const auto half = reflect::FieldOffset(function, "BoxExtent");
        alignas(16) std::array<uint8_t, 128> params{};
        const auto fits = [&params](const std::optional<int32_t>& at, size_t size) { return at && *at >= 0 && *at + size <= params.size(); };
        if (!fits(in, sizeof(component)) || !fits(middle, sizeof(ue::FVector)) || !fits(half, sizeof(ue::FVector)))
            return std::nullopt;
        std::memcpy(params.data() + *in, &component, sizeof(component));
        gamethread::ProcessEvent(library, function, params.data());
        const Box box{ue::Read<ue::FVector>(params.data(), static_cast<size_t>(*middle)), ue::Read<ue::FVector>(params.data(), static_cast<size_t>(*half))};
        if (box.half.X < 1 && box.half.Y < 1 && box.half.Z < 1)
            return std::nullopt;
        return box;
    }
}
