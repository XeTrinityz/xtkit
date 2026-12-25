#include "xt/entry.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <exception>
#include <future>
#include <memory>
#include <string>
#include <thread>

#include "xt/core/hooks.h"
#include "xt/core/log.h"
#include "xt/features/catalog.h"
#include "xt/features/game.h"
#include "xt/features/settings.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/pages/settings.h"
#include "xt/update.h"
#ifdef XTKIT_REMOTE
#include "xt/dev/remote.h"
#endif

namespace xt
{
    namespace
    {
        Setup setup;
        std::jthread starter;
        std::atomic<bool> started = false;
        std::atomic<bool> hooked = false;
        HANDLE single = nullptr;

        void Run(std::stop_token stop)
        {
            try
            {
                if (setup.pages)
                    setup.pages();
                auto& settingsPage = pages::AddSettings();
                if (setup.settings)
                    setup.settings(settingsPage);
                pages::AddReset(settingsPage.tabs.front());
                settings::Load();
                if (setup.loaded)
                    setup.loaded();
                ticker::SetHooks(setup.ticks);
                render::SetOverlay(setup.overlay);
                if (!render::Init())
                {
                    log::Error("start: the render hooks didn't go in, so there's no menu");
                    return;
                }
                hooks::EnableAll();
                hooked = true;
                while (!render::Window())
                {
                    if (stop.stop_requested())
                        return;
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                }
                input::Init(render::Window());
                if (setup.art)
                    setup.art();
                if (setup.start)
                    setup.start();
                started = true;
                log::Info("start: {} {} is up", mod::Name(), mod::Version());
                pages::CheckForUpdate();
#ifdef XTKIT_REMOTE
                remote::Start();
#endif
            }
            catch (const std::exception& error)
            {
                log::Error("start failed: {}", error.what());
            }
            catch (...)
            {
                log::Error("start failed");
            }
        }

        // Every feature back to how the game had it, on the game thread where that's safe.
        void Restore()
        {
            if (game::OnGameThread())
            {
                ticker::RestoreAll();
                return;
            }
            auto done = std::make_shared<std::promise<void>>();
            auto finished = done->get_future();
            game::Post([done] {
                ticker::RestoreAll();
                done->set_value();
            });
            if (finished.wait_for(std::chrono::seconds(1)) != std::future_status::ready)
                log::Warn("stop: the game thread didn't run in time, so some features may stay on");
        }
    }

    void Start(Setup given)
    {
        setup = std::move(given);
        mod::Set(setup.game, setup.version);
        update::SetPage(setup.download);
        // A second copy of the same mod in one game would hook everything twice.
        single = CreateMutexW(nullptr, TRUE, (L"Local\\" + mod::WideId()).c_str());
        if (single && GetLastError() == ERROR_ALREADY_EXISTS)
        {
            CloseHandle(single);
            single = nullptr;
            return;
        }
        log::Open();
        log::Info("{} {} on xtkit {}", mod::Name(), mod::Version(), XTKIT_VERSION);
        // Here and not on the start thread, which can lose the race with the game making its window.
        if (setup.early)
        {
            try
            {
                setup.early();
            }
            catch (...)
            {
                log::Error("start: the early hooks threw");
            }
            hooks::EnableMade();
        }
        starter = std::jthread(&Run);
    }

    bool Stop()
    {
        if (starter.joinable())
        {
            starter.request_stop();
            starter.join();
        }
#ifdef XTKIT_REMOTE
        remote::Stop();
#endif
        if (started)
            Restore();
        settings::SaveNow();
        bool clean = input::Shutdown();
        if (!clean)
            log::Error("stop: input didn't let go");
        render::Shutdown();
        if (!hooks::RemoveAll())
        {
            log::Error("stop: a hook was still busy");
            clean = false;
        }
        update::Stop();
        if (setup.stop)
            setup.stop();
        log::Info("stop: done");
        log::Close();
        if (single)
        {
            CloseHandle(single);
            single = nullptr;
        }
        started = false;
        hooked = false;
        return clean;
    }

    bool Hooked()
    {
        return hooked;
    }
}
