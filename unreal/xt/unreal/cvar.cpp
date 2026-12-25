#include "xt/unreal/cvar.h"

#include <format>
#include <map>
#include <mutex>
#include <string>

#include "xt/core/log.h"
#include "xt/core/scan.h"
#include "xt/unreal/ue.h"

namespace xt::unreal::cvar
{
    namespace
    {
        std::mutex lock;
        // Where the game keeps the pointer to each variable's value, or null when it wasn't found.
        std::map<std::wstring, int32_t**, std::less<>> found;

        // Variable names are plain ASCII.
        std::string Narrow(std::wstring_view text)
        {
            std::string result;
            for (const wchar_t c : text)
                result += static_cast<char>(c);
            return result;
        }

        int32_t** Search(std::wstring_view name)
        {
            const auto text = scan::WideString(name);
            if (!text)
            {
                log::Warn("cvar {}: name not found", Narrow(name));
                return nullptr;
            }
            for (const auto lea : scan::LeasTo(*text))
            {
                // An int TAutoConsoleVariable registers itself, then keeps AsVariableInt's result in a global:
                // a call through the vtable, then soon after mov [rip+x], rax.
                const auto asInt = scan::Near(lea, 0x100, off::AsVariableIntPattern);
                if (!asInt)
                    continue;
                const auto store = scan::Near(*asInt + 6, 0x10, "48 89 05 ?? ?? ?? ??");
                if (!store)
                    continue;
                const auto slot = scan::Rip(*store, 3, 7);
                log::Info("cvar {} at +{:#x}", Narrow(name), slot - scan::ImageBase());
                return reinterpret_cast<int32_t**>(slot);
            }
            log::Warn("cvar {}: registration not recognised", Narrow(name));
            return nullptr;
        }

        constexpr uint32_t SetByMask = 0xFF000000;

        std::map<std::wstring, Variable*, std::less<>> variables;

        template <class Result, class... Args>
        Result Virtual(void* object, size_t slot, Args... args)
        {
            const auto function = reinterpret_cast<Result (*)(void*, Args...)>((*static_cast<void***>(object))[slot]);
            return function(object, args...);
        }

        // The engine's console manager, made the first time anything asks for it. Best found through the
        // engine's own GetConsoleVariableFloatValue, whose code also shows that FindConsoleVariable is still in its slot.
        void* Manager()
        {
            static const auto slot = scan::Global("ConsoleManager", off::ConsoleManagerPattern, 3, 7);
            return slot ? *reinterpret_cast<void**>(*slot) : nullptr;
        }
    }

    int32_t* Int(std::wstring_view name)
    {
        std::scoped_lock guard(lock);
        auto it = found.find(name);
        if (it == found.end())
            it = found.emplace(std::wstring(name), Search(name)).first;
        return it->second ? *it->second : nullptr;
    }

    Variable* Find(std::wstring_view name)
    {
        std::scoped_lock guard(lock);
        if (const auto it = variables.find(name); it != variables.end())
            return it->second;
        const auto manager = Manager();
        if (!manager)
            return nullptr;
        const std::wstring text(name);
        const auto variable = Virtual<Variable*>(manager, off::ConsoleFindVariableSlot, text.c_str(), false);
        if (!variable)
            log::Warn("cvar {} not found", Narrow(name));
        variables.emplace(text, variable);
        return variable;
    }

    float Get(Variable* variable)
    {
        return Virtual<float>(variable, off::ConsoleGetFloatSlot);
    }

    void Set(Variable* variable, float value)
    {
        const auto priority = Virtual<uint32_t>(variable, off::ConsoleGetFlagsSlot) & SetByMask;
        const auto text = std::format(L"{}", value);
        Virtual<void>(variable, off::ConsoleSetSlot, text.c_str(), priority);
    }
}
