#include "scene.h"

#include <cctype>
#include <string>

#include "art.h"
#include "pages.h"
#include "stage.h"
#include "xt/features/catalog.h"
#include "xt/novus/notify.h"
#include "xt/novus/pad.h"
#include "xt/novus/shell.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"
#include "xt/toast.h"

namespace offline
{
    using namespace stage;
    using xt::input::Action;

    namespace
    {
        void SandboxPages()
        {
            sandbox::art::Load();
            sandbox::pages::Add(240);
        }

        std::string FileName(std::string text)
        {
            for (char& c : text)
                c = c == ' ' ? '-' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return text;
        }

        // Every tab there is, so a page or a row added to the sandbox needs no scene of its own.
        void Pages()
        {
            const auto& pages = xt::catalog::Pages();
            for (const bool layout : {true, false})
            {
                const std::string prefix = layout ? "desk-" : "pad-";
                for (size_t p = 0; p < pages.size(); ++p)
                    for (size_t t = 0; t < pages[p].tabs.size(); ++t)
                    {
                        Menu(layout, true, static_cast<int>(p), static_cast<int>(t));
                        if (pages[p].tabs[t].browser)
                            WaitForArt();
                        Shot(prefix + FileName(pages[p].name + " " + pages[p].tabs[t].name));
                    }
            }
            Press(Action::Back);
            Press(Action::Back);
            int page = 0;
            int tab = 0;
            Check(!xt::novus::pad::Where(page, tab), "B twice from a tab is the page list");
            Shot("pad-pages");
        }

        // The layout changing under an open menu, the way Auto does when the player picks up a pad.
        void Layouts()
        {
            int page = -1;
            int tab = -1;
            Menu(true, true, 1, 1);
            xt::toast::Success("Refill", "Topped up 12.");
            Steps(30);
            Shot("1-desk");
            desk = false;
            Steps(30);
            Check(xt::novus::pad::Where(page, tab) && page == 1 && tab == 1, "a pad carries on from the window's tab");
            Check(xt::novus::Notify::Count() == 1, "and the toast stays up");
            Shot("2-pad");
            Press(Action::PrevTab);
            Check(xt::novus::pad::Where(page, tab) && page == 1 && tab == 0, "LB steps to the tab before");
            Shot("3-pad-tab");
            desk = true;
            Steps(30);
            Check(xt::novus::Where(page, tab) && page == 1 && tab == 0, "and the window carries on from the pad's");
            Shot("4-desk");
        }

        // Widgets with no page around them. Each one's box is kept from the frame before, to point at.
        void Widgets()
        {
            using namespace xt::novus;
            bool on = false;
            float speed = 100;
            int mode = 0;
            int presses = 0;
            ImRect toggle;
            ImRect slider;
            ImRect press;
            const auto last = [] { return ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()); };
            Panel(ImVec2(560, 420), [&] {
                Toggle("God Mode", &on, "Nothing can hurt you.");
                toggle = last();
                SliderFloat("Run Speed", &speed, 50, 300, "%.0f%%", nullptr, nullptr, 10);
                slider = last();
                const char* const modes[] = {"Refill", "Empty"};
                Segmented("Mode", &mode, modes, 2);
                if (Button("Heal Now", ButtonStyle::Primary))
                    ++presses;
                press = last();
            });
            Shot("rest");
            mouse = press.GetCenter();
            Steps(30);
            Shot("hover");
            Check(presses == 0, "the pointer over a button doesn't press it");
            Click();
            Check(presses == 1, "a click does, once");
            ClickAt(toggle.GetCenter());
            Check(on, "a click turns the toggle on");
            // A slider's own box is only its value, so its track is found by the row over it.
            const ImVec2 track(toggle.Min.x + toggle.GetWidth() * 0.7f, slider.GetCenter().y);
            Drag(track, ImVec2(toggle.Max.x + 200, track.y));
            Check(speed == 300, "a slider dragged past its end stops at the most");
            Steps(30);
            Shot("after");
        }

        constexpr Scene scenes[] = {
            {"pages", &SandboxPages, &Pages},
            {"layouts", &SandboxPages, &Layouts},
            {"widgets", &SandboxPages, &Widgets},
        };
    }

    std::span<const Scene> MenuScenes()
    {
        return scenes;
    }
}
