#include "scene.h"

#include <algorithm>
#include <string>
#include <vector>

#include "art.h"
#include "pages.h"
#include "stage.h"
#include "xt/features/catalog.h"
#include "xt/mod.h"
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

        constexpr const char* LongName = "Achievements and Records";

        void NamedPages()
        {
            for (const char* name : {"Research", "Progress", "Resources", "Companion", "Mushrooms", "Commander", LongName})
                xt::catalog::AddTab(xt::catalog::AddPage(name, "user"), "All");
        }

        // A name in the left bar only has a tooltip when it's cut, so the pointer goes over each one.
        void RailNames()
        {
            const auto& pages = xt::catalog::Pages();
            for (int percent = 80; percent <= 150; percent += 5)
            {
                Scale(static_cast<float>(percent));
                mouse = Nowhere;
                // Off the first page, so getting to it takes a click.
                Menu(true, true, static_cast<int>(pages.size()) - 1);
                if (percent == 100 || percent == 150)
                    Shot("desk-" + std::to_string(percent));
                const ImGuiWindow* window = ImGui::FindWindowByName(xt::mod::Name().c_str());
                Check(window != nullptr, "the menu is up at " + std::to_string(percent) + "%");
                if (!window)
                    return;
                const float x = window->Pos.x + xt::novus::NavRailWidth() * 0.5f;
                std::vector<bool> seen(pages.size());
                std::vector<bool> tipped(pages.size());
                for (float y = window->Pos.y + xt::novus::Px(60); y < window->Pos.y + window->Size.y; y += xt::novus::Px(20))
                {
                    ClickAt(ImVec2(x, y));
                    int page = 0;
                    int tab = 0;
                    if (!xt::novus::Where(page, tab))
                        continue;
                    seen[static_cast<size_t>(page)] = true;
                    if (ImGui::GetForegroundDrawList()->VtxBuffer.Size > 0)
                        tipped[static_cast<size_t>(page)] = true;
                }
                std::string cut;
                for (size_t i = 0; i < pages.size(); ++i)
                    if (tipped[i])
                        cut += pages[i].name + ". ";
                Check(std::ranges::all_of(seen, [](bool each) { return each; }), "the pointer got to every page");
                Check(cut == std::string(LongName) + ". ",
                    "only the long name is cut at " + std::to_string(percent) + "%, cut: " + cut);
            }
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
            {"rail-names", &NamedPages, &RailNames},
            {"widgets", &SandboxPages, &Widgets},
        };
    }

    std::span<const Scene> MenuScenes()
    {
        return scenes;
    }
}
