#include "xt/core/hooks.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <MinHook.h>

#include "xt/core/log.h"

namespace xt::hooks
{
    namespace
    {
        // Covers MinHook's 5 byte jump with room to spare.
        constexpr size_t PatchSize = 8;

        struct Entry
        {
            std::string name;
            void* target = nullptr;
            bool enabled = false;
            std::array<uint8_t, PatchSize> patched{};
        };

        std::mutex lock;
        bool initialized = false;
        std::vector<Entry> entries;
        std::atomic<int> inFlight = 0;
        // Set by the first EnableAll. A hook made after it, like one a feature makes the first time it's used, goes on
        // at once.
        bool live = false;

        void Enable(Entry& entry)
        {
            if (const auto status = MH_EnableHook(entry.target); status != MH_OK && status != MH_ERROR_ENABLED)
            {
                log::Error("hook {} not enabled: {}", entry.name, MH_StatusToString(status));
                return;
            }
            entry.enabled = true;
            std::memcpy(entry.patched.data(), entry.target, PatchSize);
        }
    }

    Guard::Guard()
    {
        inFlight.fetch_add(1, std::memory_order_acquire);
    }

    Guard::~Guard()
    {
        inFlight.fetch_sub(1, std::memory_order_release);
    }

    bool Create(std::string_view name, void* target, void* detour, void** original)
    {
        std::scoped_lock guard(lock);
        if (!initialized)
        {
            if (const auto status = MH_Initialize(); status != MH_OK)
            {
                log::Error("hook {} failed, MinHook init: {}", name, MH_StatusToString(status));
                return false;
            }
            initialized = true;
        }

        if (const auto status = MH_CreateHook(target, detour, original); status != MH_OK)
        {
            log::Error("hook {} failed at {}: {}", name, target, MH_StatusToString(status));
            return false;
        }

        entries.push_back({std::string(name), target});
        log::Info("hook {} at {}", name, target);
        if (live)
        {
            Enable(entries.back());
            return entries.back().enabled;
        }
        return true;
    }

    void EnableAll()
    {
        std::scoped_lock guard(lock);
        live = true;
        for (auto& entry : entries)
            if (!entry.enabled)
                Enable(entry);
    }

    void EnableMade()
    {
        std::scoped_lock guard(lock);
        for (auto& entry : entries)
            if (!entry.enabled)
                Enable(entry);
    }

    bool RemoveAll()
    {
        std::scoped_lock guard(lock);
        if (!initialized)
            return true;

        // Someone hooked the same function after us and chains to our jump. Putting the original bytes
        // back would wipe their hook, and they could later jump into our unloaded code.
        for (const auto& entry : entries)
            if (entry.enabled && std::memcmp(entry.target, entry.patched.data(), PatchSize) != 0)
            {
                log::Error("hook {} was patched again after us, staying loaded", entry.name);
                return false;
            }

        if (const auto status = MH_DisableHook(MH_ALL_HOOKS); status != MH_OK)
        {
            log::Error("hooks not disabled: {}, staying loaded", MH_StatusToString(status));
            return false;
        }

        // A thread can be past the jump but not yet in the guard, so always give it a moment.
        using namespace std::chrono;
        std::this_thread::sleep_for(50ms);
        const auto deadline = steady_clock::now() + 5s;
        while (inFlight.load(std::memory_order_acquire) > 0)
        {
            if (steady_clock::now() > deadline)
            {
                log::Error("hooks still running after 5 s, staying loaded");
                return false;
            }
            std::this_thread::sleep_for(1ms);
        }
        // The last detour may still be running its epilogue in our code after the count drops.
        std::this_thread::sleep_for(20ms);

        if (const auto status = MH_Uninitialize(); status != MH_OK)
        {
            log::Error("MinHook uninit failed: {}, staying loaded", MH_StatusToString(status));
            return false;
        }
        initialized = false;
        live = false;
        entries.clear();
        log::Info("hooks removed");
        return true;
    }
}
