#include "xt/novus/menu.h"

#include <algorithm>
#include <mutex>
#include <windows.h>

#include <imgui.h>

#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/features/hotkeys.h"
#include "xt/features/settings.h"
#include "xt/input/actions.h"
#include "xt/input/wndproc.h"
#include "xt/novus/anim.h"
#include "xt/novus/look.h"
#include "xt/novus/notify.h"
#include "xt/novus/pad.h"
#include "xt/novus/shell.h"
#include "xt/novus/theme.h"
#ifdef XTKIT_REMOTE
#include "xt/dev/remote.h"
#endif

namespace xt::novus::menu
{
    namespace
    {
        // A fullscreen game often reports 96 DPI whatever the monitor, so the screen height counts too, with the
        // theme made for 1080p.
        float DisplayScale(float screenHeight)
        {
            const HWND window = input::Window();
            const UINT dpi = window ? GetDpiForWindow(window) : 0;
            const float byDpi = dpi ? static_cast<float>(dpi) / 96.0f : 1.0f;
            return std::max(byDpi, screenHeight / 1080.0f);
        }
    }

    namespace
    {
        std::mutex showLock;
        int showPage = -1;
        int showTab = 0;
    }

    bool Show(std::string_view page, std::string_view tab)
    {
        const auto& pages = catalog::Pages();
        for (size_t p = 0; p < pages.size(); ++p)
        {
            if (pages[p].name != page)
                continue;
            for (size_t t = 0; t < pages[p].tabs.size(); ++t)
                if (tab.empty() || pages[p].tabs[t].name == tab)
                {
                    std::scoped_lock guard(showLock);
                    showPage = static_cast<int>(p);
                    showTab = static_cast<int>(t);
                    return true;
                }
        }
        return false;
    }

    void Frame(bool open)
    {
        static bool started = false;
        if (!started)
        {
            // The built-in theme, unless the player wrote themes/custom.json.
            ThemeStore::Load("custom");
            look::CheckNames();
            started = true;
        }
        settings::Update();
        hotkeys::Frame();
        {
            std::scoped_lock guard(showLock);
            if (showPage >= 0)
            {
                xt::novus::Show(showPage, showTab);
                pad::Show(showPage, showTab);
                showPage = -1;
            }
        }
        // A browser takes up a list the mod handed it from another thread.
        for (const auto& page : catalog::Pages())
            for (const auto& tab : page.tabs)
                if (tab.browser)
                    tab.browser->Sync();
#ifdef XTKIT_REMOTE
        remote::Frame();
#endif

        auto& io = ImGui::GetIO();
        Anim::NewFrame(io.DeltaTime);
        ThemeStore::PollHotReload();
        static const auto scale = dynamic_cast<const Slider*>(catalog::Find("settings.menu.scale"));
        ThemeStore::Resolve(io.DisplaySize.y, DisplayScale(io.DisplaySize.y), scale ? scale->Value() / 100.0f : 1.0f);

        // Neither layout reads the pointer queue, so it's drained here. Both layouts run every frame, so the one not in
        // use can fade out.
        input::TakePointer(input::Window());
        const bool desk = input::KeyboardLayout();
        // A switch of layout, like Auto following the device, carries on where the other one was.
        static bool wasDesk = desk;
        if (desk != wasDesk)
        {
            int page = 0;
            int tab = 0;
            if (wasDesk ? xt::novus::Where(page, tab) : pad::Where(page, tab))
            {
                if (desk)
                    xt::novus::Show(page, tab);
                else if (tab >= 0)
                    pad::Show(page, tab);
            }
            wasDesk = desk;
        }
        xt::novus::Frame(open && desk);
        pad::Frame(open && !desk);
        Notify::Draw(desk);
    }
}
