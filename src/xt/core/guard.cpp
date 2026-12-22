#include "xt/core/guard.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <string>

#include "xt/core/log.h"

namespace xt::guard
{
    namespace
    {
        constexpr int MaxLogged = 50;

        struct Fault
        {
            DWORD code = 0;
            void* address = nullptr;
            // What a C++ exception said, or empty for a structured one.
            char what[160] = {};
        };

        // A C++ exception is caught here, so its message can be kept. Anything else goes on to the __try below.
        // Never inlined, since a function can't hold both a try and a __try.
        __declspec(noinline) void Call(void (*fn)(void*), void* context, Fault& fault)
        {
            try
            {
                fn(context);
            }
            catch (const std::exception& error)
            {
                std::snprintf(fault.what, sizeof(fault.what), "%s", error.what());
            }
            catch (...)
            {
                std::snprintf(fault.what, sizeof(fault.what), "%s", "an unknown exception");
            }
        }

        int Capture(EXCEPTION_POINTERS* info, Fault& fault)
        {
            fault.code = info->ExceptionRecord->ExceptionCode;
            fault.address = info->ExceptionRecord->ExceptionAddress;
            return EXCEPTION_EXECUTE_HANDLER;
        }

        // No C++ object with a destructor may live in a function that uses __try.
        bool Try(void (*fn)(void*), void* context, Fault& fault)
        {
            __try
            {
                Call(fn, context, fault);
                return fault.what[0] == 0;
            }
            __except (Capture(GetExceptionInformation(), fault))
            {
                return false;
            }
        }

        std::string Where(void* address)
        {
            HMODULE module = nullptr;
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    static_cast<LPCWSTR>(address), &module))
                return std::format("0x{:X}", reinterpret_cast<uintptr_t>(address));
            wchar_t path[MAX_PATH] = {};
            GetModuleFileNameW(module, path, MAX_PATH);
            const std::u8string file = std::filesystem::path(path).filename().u8string();
            return std::format("{}+0x{:X}", std::string(file.begin(), file.end()),
                reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(module));
        }
    }

    bool Run(std::string_view name, void (*fn)(void*), void* context)
    {
        Fault fault;
        if (Try(fn, context, fault))
            return true;
        // A job posted every frame that faults every time would fill the log.
        static std::atomic<int> logged = 0;
        const int count = logged.fetch_add(1) + 1;
        if (count <= MaxLogged)
        {
            if (fault.what[0])
                log::Error("{} failed: {}", name, fault.what);
            else
                log::Error("{} faulted: exception 0x{:08X} at {}", name, static_cast<unsigned>(fault.code),
                    Where(fault.address));
        }
        if (count == MaxLogged)
            log::Error("{} faults logged, the rest aren't", MaxLogged);
        return false;
    }
}
