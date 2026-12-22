#pragma once

#include <string_view>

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
    void EnableAll();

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
