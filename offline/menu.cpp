#include "scene.h"

#include <algorithm>
#include <string>
#include <vector>

#include "art.h"
#include "pages.h"
#include "stage.h"
#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/novus/legend.h"
#include "xt/novus/notify.h"
#include "xt/novus/pad.h"
#include "xt/novus/shell.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"
#include "xt/toast.h"
#include "xt/update.h"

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
            int page = 0;
            int tab = 0;
            Check(!xt::novus::pad::Where(page, tab), "B from a tab is the page list");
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

        // What the title bar says, as one line.
        std::string Legend()
        {
            std::string line;
            for (const auto& prompt : xt::novus::legend::Shown())
                line += (line.empty() ? "" : ", ") + prompt.label;
            return line;
        }

        void Says(const std::string& wanted, const std::string& where)
        {
            Check(Legend() == wanted, "the title bar says \"" + wanted + "\" " + where + ", not \"" + Legend() + "\"");
        }

        // The mouse over each kind of row, and what the title bar says it can do there. Places are from the window's
        // corner, in the menu's own pixels.
        void Mouse()
        {
            const auto toggle = [](const char* id) { return dynamic_cast<xt::Toggle*>(xt::catalog::Find(id)); };
            const auto slider = [](const char* id) { return dynamic_cast<xt::Slider*>(xt::catalog::Find(id)); };
            const auto choice = [](const char* id) { return dynamic_cast<xt::Choice*>(xt::catalog::Find(id)); };
            const auto at = [](float x, float y) {
                const ImGuiWindow* window = ImGui::FindWindowByName(xt::mod::Name().c_str());
                return ImVec2(window->Pos.x + xt::novus::Px(x), window->Pos.y + xt::novus::Px(y));
            };
            const auto over = [&](float x, float y) {
                mouse = at(x, y);
                Steps(40);
            };

            Check(xt::input::SetCursorKey("MOUSE3"), "the middle button can be the look-around key");
            Menu(true, true, 0, 0);
            Says("Menu, Look around", "at rest");
            Shot("legend-rest");

            auto* god = toggle("player.basics.god");
            over(230, 229);
            Says("Turn on, Hotkey", "over a switch that's off");
            Shot("hover-off");
            Click();
            Steps(40);
            Check(god->On(), "a click turns it on");
            Says("Turn off, Hotkey", "once it's on");
            Shot("hover-on");
            mouse = Nowhere;
            Steps(40);
            Shot("on");
            // Its neighbour takes the same button, so the words swap with no fade between.
            mouse = at(230, 229);
            Steps(40);
            mouse = at(230, 307);
            Steps(1);
            Says("Turn on, Hotkey", "a frame after the pointer moves to the next switch");

            auto* speed = slider("player.basics.speed");
            over(760, 229);
            Says("Drag, Hotkey", "over a slider at its default");
            speed->SetValue(180);
            Steps(40);
            Says("Drag, Reset, Hotkey", "over one that's off it");
            Shot("hover-slider");
            over(1094, 229);
            Says("Type a value, Reset, Hotkey", "over its box");
            Shot("hover-value");
            button = true;
            mouse = at(960, 229);
            Steps(1);
            button = false;
            Steps(3);
            RightClickAt(at(760, 229));
            Check(speed->IsDefault(), "a right click puts a slider back to its default");
            Steps(40);
            Says("Drag, Hotkey", "after that");
            speed->SetValue(180);
            Steps(40);
            // The arrow is right after the name.
            ClickAt(at(673 + 78 + 14, 216));
            Check(speed->IsDefault(), "so does the arrow after its name");
            god->Reset();
            RightClickAt(at(230, 229));
            Check(!god->On(), "a right click leaves a switch alone");
            speed->SetValue(180);
            mouse = at(960, 229);
            Steps(3);
            button = true;
            Steps(20);
            Says("Drag, Reset, Hotkey", "while it's dragged");
            Shot("dragged");
            button = false;
            Steps(3);
            speed->Reset();

            Menu(true, true, 0, 1);
            auto* difficulty = choice("player.more.difficulty");
            auto* many = choice("player.more.many");
            difficulty->Pick(2);
            many->Pick(4);
            over(230, 307);
            Says("Pick, Reset, Hotkey", "over a choice off its default");
            Shot("choices");
            RightClickAt(at(230, 229));
            RightClickAt(at(230, 307));
            Check(difficulty->IsDefault() && many->IsDefault(), "a right click puts choices back too");
            over(730, 212);
            Says("Run, Hotkey", "over a button");
            Shot("hover-button");
            ClickAt(at(1000, 212));
            Steps(40);
            Shot("dialog");
            ClickAt(at(486, 377));
            mouse = at(600, 24);
            Steps(40);
            Shot("title-bar");
            Says("Move the window, Menu", "over the title bar");
            Menu(true, true, 2, 1);
            over(230, 212);
            Shot("hover-spot");
            Check(Legend().starts_with("Run"), "a spot runs with the left button, not \"" + Legend() + "\"");
            Menu(true, true, 2, 2);
            WaitForArt();
            over(400, 300);
            Says("Pick, Spawn, Scroll", "over an entry");
            Shot("hover-entry");
            mouse = Nowhere;

            // The page scrolls on a short screen, and fades out over what's below.
            Size(1000, 560);
            Menu(true, true, 0, 0);
            Shot("short");
            opacity = 0.6f;
            Shot("short-see-through");
            opacity = 1.0f;
            mouse = at(400, 300);
            for (int i = 0; i < 40; ++i)
            {
                ImGui::GetIO().AddMouseWheelEvent(0, -1);
                Steps(2);
            }
            mouse = Nowhere;
            Steps(60);
            Shot("short-end");
        }

        // The menu with things on and off their defaults, on every kind of screen.
        void DeskScreens()
        {
            xt::catalog::Find("player.basics.god")->Step(1);
            xt::catalog::Find("player.basics.regen")->Step(1);
            // It has a tick, so it's lit like a cheat that's on.
            auto* speed = dynamic_cast<xt::Slider*>(xt::catalog::Find("player.basics.speed"));
            speed->tick = [] {};
            speed->SetValue(180);
            struct Screen
            {
                int width;
                int height;
                float scale;
            };
            for (const Screen& screen : {Screen{1920, 1080, 100}, {3840, 2160, 100}, {1920, 1080, 150}, {1280, 720, 100}, {800, 600, 100}})
            {
                Size(screen.width, screen.height);
                Scale(screen.scale);
                const std::string name = std::to_string(screen.width) + "x" + std::to_string(screen.height) + "-" +
                                         std::to_string(static_cast<int>(screen.scale)) + "-";
                Menu(true, true, 0, 0);
                Shot(name + "basics");
                Menu(true, true, 1, 1);
                Shot(name + "weather");
                Menu(true, true, static_cast<int>(xt::catalog::Pages().size()) - 1, 0);
                Shot(name + "settings");
            }
        }

        // A card with its tab to itself puts its rows two to a line, and the arrow keys follow.
        void TwoUp()
        {
            const auto on = [](const char* id) { return dynamic_cast<xt::Toggle*>(xt::catalog::Find(id))->On(); };
            InFront();
            Menu(true, true, 1, 1);
            Press(Action::Down);
            Shot("ring");
            Press(Action::Down);
            Press(Action::Select);
            Check(!on("world.weather.Rain"), "Down from the group is the first of its rows");
            Press(Action::Right);
            Press(Action::Select);
            Check(!on("world.weather.Fog"), "Right is the one beside it");
            Press(Action::Down);
            Press(Action::Select);
            Check(!on("world.weather.Snow"), "Down stays in the column");
            Shot("ring-right");
            Press(Action::Left);
            Press(Action::Select);
            Check(!on("world.weather.Storm"), "and Left goes back across");
            Menu(true, true, 1, 0);
            Shot("time");
            Size(800, 600);
            Menu(true, true, 1, 1);
            Shot("narrow");
        }

        // ImGui moves the sizes still in use together when an old one goes, and the letters loaded after that have to
        // come out at their own size.
        void TextSizes()
        {
            stage::open = false;
            Steps(2);
            ImFontAtlas* atlas = ImGui::GetIO().Fonts;
            ImFont* font = xt::novus::render::Fonts::At(0, xt::novus::render::Weight::Medium, xt::novus::render::Face::Display);
            // The bigger size has to be the one that was there first.
            eachFrame = [&] {
                ImFontBaked* old = font->GetFontBaked(40, 1);
                font->GetFontBaked(20, 1)->FindGlyph('e');
                old->FindGlyph('x');
                ImFontAtlasBakedDiscard(atlas, font, old);
            };
            Steps(1);
            eachFrame = [&] {
                for (const char letter : std::string("Wapons"))
                {
                    const ImFontGlyph* glyph = font->GetFontBaked(20, 1)->FindGlyph(static_cast<ImWchar>(letter));
                    const float height = glyph->Y1 - glyph->Y0;
                    Check(glyph->Codepoint == static_cast<unsigned>(letter) && glyph->Visible && height > 6 && height < 20,
                        std::string("a letter loaded after an old size went shows: ") + letter);
                }
            };
            Steps(1);
            eachFrame = nullptr;
        }

        void UpdatePages()
        {
            xt::update::SetPage("https://www.nexusmods.com/profile/XeTrinityz");
            SandboxPages();
        }

        // The sandbox is 0.1.0 here. Nothing goes over the network.
        void Updates()
        {
            const auto get = xt::catalog::Find("settings.updates.get");
            for (const char* reply : {"", "not json", "[]", "{}", R"({"tag_name":7})", R"({"tag_name":"nightly"})",
                     R"({"tag_name":"v9.0.0-beta"})", R"({"tag_name":"v0.0.9"})", R"({"tag_name":"v0.1.0"})",
                     R"({"tag_name":"0.1"})"})
            {
                xt::update::Read(reply);
                Check(xt::update::Found().empty() && get->hidden(), std::string("no update from ") + reply);
            }
            const int page = static_cast<int>(xt::catalog::Pages().size()) - 1;
            Menu(true, true, page, 1);
            Shot("none");
            xt::update::Read(R"({"tag_name":"v0.10.0"})");
            Check(xt::update::Found() == "0.10.0" && !get->hidden(), "0.10.0 is newer than 0.1.0");
            Steps(30);
            Shot("found-mnk");
            Menu(false, true, page, 1);
            Shot("found-pad");
        }

        constexpr Scene scenes[] = {
            {"pages", &SandboxPages, &Pages},
            {"layouts", &SandboxPages, &Layouts},
            {"rail-names", &NamedPages, &RailNames},
            {"widgets", &SandboxPages, &Widgets},
            {"mouse", &SandboxPages, &Mouse},
            {"desk-screens", &SandboxPages, &DeskScreens},
            {"two-up", &SandboxPages, &TwoUp},
            {"text-sizes", &SandboxPages, &TextSizes},
            {"updates", &UpdatePages, &Updates},
        };
    }

    std::span<const Scene> MenuScenes()
    {
        return scenes;
    }
}
