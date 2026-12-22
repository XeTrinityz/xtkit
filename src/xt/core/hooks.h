#pragma once

#include <cstdint>
#include <string_view>

#include "xt/core/scan.h"

namespace xt::hooks
{
    // Logs and returns false on any failure. A hook made before the first EnableAll stays off until then. One made
    // after it goes on at once.
    bool Create(std::string_view name, void* target, void* detour, void** original);

    // The same for a detour and the pointer that gets the original, which must be the same function type.
    template <class Fn>
    bool Create(std::string_view name, void* target, Fn detour, Fn* original)
    {
        return Create(name, target, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(original));
    }

    // Finds a function in the game's code by pattern and hooks it. Returns where it is, or 0 when the pattern doesn't
    // match once or the hook failed. `loss` says in the log what stops working then.
    template <class Fn>
    uintptr_t CreateAt(std::string_view name, std::string_view pattern, Fn detour, Fn* original, std::string_view loss)
    {
        const auto target = scan::Need(name, pattern, loss);
        if (!target || !Create(name, reinterpret_cast<void*>(*target), detour, original))
            return 0;
        return *target;
    }

    void EnableAll();

    // Turns on the hooks made so far and nothing else, so the ones made after it still wait for EnableAll. For hooks
    // that can't wait for the rest, like one that has to be in before the game makes its window.
    void EnableMade();

    // False when a detour was still running after the wait. Then the module must stay loaded.
    bool RemoveAll();

    // Every detour starts with one, so RemoveAll knows when no thread is still inside our code.
    struct Guard
    {
        Guard();
        ~Guard();
        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;
    };
}
