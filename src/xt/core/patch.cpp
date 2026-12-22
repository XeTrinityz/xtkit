#include "xt/core/patch.h"

#include <cstring>
#include <windows.h>

#include "xt/core/log.h"
#include "xt/core/scan.h"

namespace xt::patch
{
    void Write(uint8_t* at, const uint8_t* bytes, size_t size)
    {
        DWORD old = 0;
        if (!VirtualProtect(at, size, PAGE_EXECUTE_READWRITE, &old))
        {
            log::Error("patch: can't unprotect {}", static_cast<void*>(at));
            return;
        }
        std::memcpy(at, bytes, size);
        VirtualProtect(at, size, old, &old);
        FlushInstructionCache(GetCurrentProcess(), at, size);
    }

    bool Patch::Find(std::string_view name, std::string_view pattern, ptrdiff_t offset, std::vector<uint8_t> bytes,
        std::string_view loss)
    {
        const auto match = scan::Need(name, pattern, loss);
        if (!match)
            return false;
        at = reinterpret_cast<uint8_t*>(*match + offset);
        original.assign(at, at + bytes.size());
        replacement = std::move(bytes);
        if (wanted)
            Apply(true);
        return true;
    }

    bool Patch::Found() const
    {
        return at != nullptr;
    }

    void Patch::Apply(bool on)
    {
        wanted = on;
        if (!at || applied.exchange(on) == on)
            return;
        const auto& bytes = on ? replacement : original;
        Write(at, bytes.data(), bytes.size());
    }
}
