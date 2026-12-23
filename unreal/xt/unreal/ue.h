#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>


// The mod's own header with namespace xt::unreal::off, every offset, vtable slot, flag and pattern of its game's engine.
// Nothing about a game is in the kit.
#include XT_UNREAL_LAYOUT

// The engine's types, for the version xtkit_unreal was given. Game classes are read through reflect::Offset instead, so a
// patch can't move them under us.
namespace xt::unreal::ue
{
    struct UObject;
    struct UField;
    struct UClass;
    struct UStruct;
    struct UFunction;
    struct FField;
    struct FProperty;

    struct FName
    {
        int32_t ComparisonIndex;
        uint32_t Number;
    };
    static_assert(sizeof(FName) == 0x8);

    // World coordinates are doubles since UE 5.
#if XT_UNREAL_VERSION >= 500
    using Real = double;
#else
    using Real = float;
#endif

    // Centimetres, with Z up.
    struct FVector
    {
        Real X = 0;
        Real Y = 0;
        Real Z = 0;
    };
    static_assert(sizeof(FVector) == 3 * sizeof(Real));

    // Degrees.
    struct FRotator
    {
        Real Pitch = 0;
        Real Yaw = 0;
        Real Roll = 0;
    };
    static_assert(sizeof(FRotator) == 3 * sizeof(Real));

    // One point of a curve. A UCurveFloat keeps them in FloatCurve.Keys.
    struct FRichCurveKey
    {
        uint8_t interpMode;
        uint8_t tangentMode;
        uint8_t tangentWeightMode;
        float time;
        float value;
        float arriveTangent;
        float arriveTangentWeight;
        float leaveTangent;
        float leaveTangentWeight;
    };
    static_assert(sizeof(FRichCurveKey) == 0x1C);

    // Rotation is a quaternion, X Y Z W.
    struct alignas(16) FTransform
    {
        Real Rotation[4]{0, 0, 0, 1};
        FVector Translation;
        Real Pad0 = 0;
        FVector Scale3D{1, 1, 1};
        Real Pad1 = 0;
    };
    static_assert(sizeof(FTransform) == 12 * sizeof(Real));

    // The engine's string. We only build these to pass into functions, pointing at a buffer of our own that the
    // engine copies from. Num counts the terminating zero.
    struct FString
    {
        const wchar_t* Data;
        int32_t Num;
        int32_t Max;
    };
    static_assert(sizeof(FString) == 0x10);

    // The engine's display text: a shared pointer to its data plus flags. Only ever filled in by the engine and
    // handed back to it.
    struct alignas(8) FText
    {
        uint8_t Bytes[0x18];
    };

    // The engine's dynamic array, as laid out in memory. We only ever read these.
    template <class T>
    struct TArray
    {
        T* Data;
        int32_t Num;
        int32_t Max;
    };
    static_assert(sizeof(TArray<int>) == 0x10);

    struct FUObjectItem
    {
        UObject* Object;
        int32_t Flags;
        int32_t ClusterRootIndex;
        int32_t SerialNumber;
    };
    static_assert(sizeof(FUObjectItem) == 0x18);

    struct FChunkedFixedUObjectArray
    {
        static constexpr int32_t ElementsPerChunk = 64 * 1024;

        FUObjectItem** Objects;
        FUObjectItem* PreAllocatedObjects;
        int32_t MaxElements;
        int32_t NumElements;
        int32_t MaxChunks;
        int32_t NumChunks;
    };

    struct FNamePool
    {
        static constexpr uint32_t MaxBlocks = 8192;
        static constexpr uint32_t Stride = 2;
        static constexpr uint32_t BlockSize = Stride * 65536;

        void* Lock;
        uint32_t CurrentBlock;
        uint32_t CurrentByteCursor;
        uint8_t* Blocks[MaxBlocks];
    };
    static_assert(offsetof(FNamePool, Blocks) == 0x10);

    // TSoftObjectPtr and TSoftClassPtr as the engine lays them out: a weak pointer, a tag, then the asset's path. UE 5.1
    // split the path's name in two.
    struct FSoftObjectPtr
    {
        int32_t index = -1;
        int32_t serial = 0;
        int32_t tag = 0;
        int32_t pad = 0;
#if XT_UNREAL_VERSION >= 501
        FName package{};
#endif
        FName asset{};
        FString sub{};
    };
    static_assert(sizeof(FSoftObjectPtr) == (XT_UNREAL_VERSION >= 501 ? 0x30 : 0x28));

    template <class T>
    T Read(const void* base, size_t offset)
    {
        T value;
        std::memcpy(&value, static_cast<const uint8_t*>(base) + offset, sizeof(T));
        return value;
    }

    // A TMap or TSet's elements, read straight from its sparse array. Only for ones the game never removes from, so
    // every element is in use. Empty when there are none or some were freed.
    template <class Element>
    std::span<Element> SetElements(const void* base, size_t offset)
    {
        const auto data = Read<TArray<Element>>(base, offset);
        if (!data.Data || data.Num <= 0 || Read<int32_t>(base, offset + off::SetNumFreeIndices) != 0)
            return {};
        return {data.Data, static_cast<size_t>(data.Num)};
    }

    // A TMap or TSet's elements in use, read from its sparse array, skipping the ones the game freed.
    template <class Element>
    std::vector<Element> LiveElements(const void* base, size_t offset)
    {
        const auto set = static_cast<const uint8_t*>(base) + offset;
        const auto data = Read<TArray<Element>>(set, 0);
        const auto heap = Read<const uint32_t*>(set, off::SetAllocationHeap);
        const auto bits = heap ? heap : reinterpret_cast<const uint32_t*>(set + off::SetAllocationInline);
        std::vector<Element> live;
        for (int32_t i = 0; data.Data && i < data.Num; ++i)
            if (bits[i / 32] >> (i % 32) & 1)
                live.push_back(data.Data[i]);
        return live;
    }

    inline UClass* ClassOf(const UObject* object)
    {
        return Read<UClass*>(object, off::ObjectClass);
    }

    inline UObject* OuterOf(const UObject* object)
    {
        return Read<UObject*>(object, off::ObjectOuter);
    }

    inline FName NameOf(const UObject* object)
    {
        return Read<FName>(object, off::ObjectName);
    }

    inline UStruct* SuperOf(const UStruct* type)
    {
        return Read<UStruct*>(type, off::StructSuper);
    }

    inline FField* ChildPropertiesOf(const UStruct* type)
    {
        return Read<FField*>(type, off::StructChildProperties);
    }

    inline FField* NextOf(const FField* field)
    {
        return Read<FField*>(field, off::FFieldNext);
    }

    inline FName NameOf(const FField* field)
    {
        return Read<FName>(field, off::FFieldName);
    }

    inline int32_t OffsetOf(const FProperty* property)
    {
        return Read<int32_t>(property, off::PropertyOffset);
    }

    inline void** VTableOf(const UObject* object)
    {
        return Read<void**>(object, off::ObjectVTable);
    }
}
