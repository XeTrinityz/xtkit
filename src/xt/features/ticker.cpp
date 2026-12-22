#include "xt/features/ticker.h"

#include <atomic>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <windows.h>

#include "xt/core/guard.h"
#include "xt/core/log.h"
#include "xt/features/catalog.h"
#include "xt/features/game.h"
#include "xt/input/wndproc.h"
#include "xt/render/render.h"

namespace xt::ticker
{
    namespace
    {
        // A game that presents nothing still gets its jobs run this often.
        constexpr ULONGLONG LooseFrameMs = 33;

        ULONGLONG lastTick = 0;
        ULONGLONG lastPrune = 0;
        ULONGLONG lastFrameAt = 0;
        uint64_t lastFrame = 0;
        thread_local bool inside = false;
        // Set by RestoreAll. No tick runs after it, so nothing takes hold again while the mod unloads.
        bool restored = false;
        std::unordered_map<const Feature*, bool> active;
        // Filled before the first frame and only read after.
        std::vector<std::function<void()>> watchers;
        Hooks game;

        // Written on the game thread, read by the menu.
        std::mutex faultLock;
        std::unordered_set<const Feature*> faulted;
        std::atomic<int> faults = 0;

        // A feature that faults is off until restart, and the others keep running.
        void Guarded(const Feature* feature, const std::function<void()>& run)
        {
            if (guard::Run(feature->Id(), [&run] { run(); }))
                return;
            {
                std::scoped_lock held(faultLock);
                if (!faulted.insert(feature).second)
                    return;
            }
            ++faults;
            log::Error("{} is off until restart", feature->Id());
        }

        void Stop(const Feature* feature)
        {
            if (feature->restore)
                Guarded(feature, feature->restore);
            if (game.stopped)
                guard::Run("ticker stopped", [feature] { game.stopped(feature); });
        }

        // True once per presented frame, or every LooseFrameMs while the game presents nothing.
        bool NewFrame()
        {
            const uint64_t frame = render::Frames();
            const ULONGLONG now = GetTickCount64();
            if (frame == lastFrame && now - lastFrameAt < LooseFrameMs)
                return false;
            lastFrame = frame;
            lastFrameAt = now;
            return true;
        }

        void Run()
        {
            xt::game::Pump();
            if (restored)
                return;
            if (game.frame)
                guard::Run("ticker frame", game.frame);
            const ULONGLONG now = GetTickCount64();
            if (now - lastTick < 50)
                return;
            lastTick = now;

            bool wanted = input::MenuOpen();
            for (const auto& feature : catalog::All())
                if ((feature->tick || feature->restore) && !feature->IsDefault())
                    wanted = true;
            // The features read what refresh finds, so they skip a round where it faulted.
            if (game.refresh && !guard::Run("ticker refresh", [wanted] { game.refresh(wanted); }))
                return;

            const bool open = input::MenuOpen();
            for (const auto& owned : catalog::All())
                if (const auto slider = dynamic_cast<Slider*>(owned.get());
                    slider && slider->Live() && slider->Blocked().empty())
                    Guarded(slider, [slider, now, open] { slider->Update(now, open); });

            for (const auto& owned : catalog::All())
            {
                const Feature* feature = owned.get();
                if (!feature->tick && !feature->restore)
                    continue;
                // Stopped() covers a fault too, so a faulted feature gets one try at putting the game back.
                const bool on = !feature->IsDefault() && feature->Stopped().empty();
                bool& was = active[feature];
                if (on && feature->tick)
                    Guarded(feature, feature->tick);
                else if (!on && was)
                    Stop(feature);
                was = on;
            }

            if (input::MenuOpen())
            {
                for (const auto& owned : catalog::All())
                {
                    if (const auto readout = dynamic_cast<Readout*>(owned.get()); readout && readout->Blocked().empty())
                        Guarded(readout, [readout, now] { readout->Update(now); });
                    else if (const auto button = dynamic_cast<Button*>(owned.get());
                             button && button->read && button->Blocked().empty())
                        Guarded(button, [button, now] { button->Update(now); });
                }
                for (const auto& watch : watchers)
                    guard::Run("menu watcher", watch);
            }

            if (now - lastPrune > 1000)
            {
                if (game.second)
                    guard::Run("ticker second", game.second);
                lastPrune = now;
            }
        }
    }

    void Tick()
    {
        if (inside || !NewFrame())
            return;
        inside = true;
        guard::Run("ticker", &Run);
        inside = false;
    }

    bool Faulted(const Feature* feature)
    {
        if (faults.load(std::memory_order_relaxed) == 0)
            return false;
        std::scoped_lock held(faultLock);
        return faulted.contains(feature);
    }

    void SetHooks(Hooks hooks)
    {
        game = std::move(hooks);
    }

    void WhileMenuOpen(std::function<void()> work)
    {
        watchers.push_back(std::move(work));
    }

    void RestoreAll()
    {
        for (auto& [feature, was] : active)
            if (was)
            {
                Stop(feature);
                was = false;
            }
        restored = true;
    }
}
