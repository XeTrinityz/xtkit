#pragma once

#include <memory>
#include <string_view>
#include <type_traits>

// Runs code that may fault, like a read through a game pointer, without taking the game down.
namespace xt::guard
{
    // Runs `fn` and catches both a C++ exception and a structured one, like an access violation. A fault is logged with
    // the name and where it happened, and Run returns false. Only the first 50 faults of a run are logged.
    bool Run(std::string_view name, void (*fn)(void*), void* context);

    template <class Fn>
    bool Run(std::string_view name, Fn&& fn)
    {
        using Callable = std::remove_reference_t<Fn>;
        return Run(
            name, [](void* context) { (*static_cast<Callable*>(context))(); },
            const_cast<void*>(static_cast<const void*>(std::addressof(fn))));
    }
}
