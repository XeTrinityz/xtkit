#include "scene.h"

#include <algorithm>
#include <format>
#include <string>
#include <vector>

#include "art.h"
#include "pages.h"
#include "stage.h"
#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/novus/look.h"
#include "xt/novus/pad.h"
#include "xt/novus/prompts.h"
#include "xt/novus/theme.h"

namespace offline
{
    using namespace stage;
    using namespace xt;
    using namespace xt::catalog;
    using input::Action;
    using novus::prompts::Hint;

    namespace
    {
        void SandboxPages()
        {
            sandbox::art::Load();
            sandbox::pages::Add(240);
        }

        template <class T>
        T& Row(const char* id)
        {
            return dynamic_cast<T&>(*Find(id));
        }

        // Presses in a row, the last one settled.
        void Presses(std::initializer_list<Action> actions)
        {
            for (const Action action : actions)
                stage::Press(action);
        }

        // A direction that's held repeats.
        void Held(Action action, int times)
        {
            for (int i = 0; i < times; ++i)
            {
                input::Push(action, i > 0, true);
                Steps(2);
            }
            Steps(30);
        }

        bool At(int page, int tab)
        {
            int p = -1;
            int t = -1;
            return novus::pad::Where(p, t) && p == page && t == tab;
        }

        bool OnHome()
        {
            int page = 0;
            int tab = 0;
            return !novus::pad::Where(page, tab);
        }

        // The prompt for a button, or empty when the bar has none.
        std::string Prompt(Hint hint)
        {
            for (const auto& prompt : novus::pad::Prompts())
                if (prompt.hint == hint)
                    return prompt.label;
            return {};
        }

        // Everything the bar says, in order, like "Run, Change, Back".
        std::string Bar()
        {
            std::string line;
            for (const auto& prompt : novus::pad::Prompts())
                line += (line.empty() ? "" : ", ") + prompt.label;
            return line;
        }

        void CheckBar(const std::string& wanted, const std::string& where)
        {
            Check(Bar() == wanted, std::format("{} has {}, got {}", where, wanted, Bar()));
        }

        // ---- moving around

        void Moves()
        {
            const auto& pages = Pages();
            Menu(false, true, 0, 0);
            Press(Action::Back);
            Check(OnHome(), "B on a tab is the page list");
            CheckBar("Open, Close", "the page list");
            std::vector<novus::Tile> tones;
            for (const auto& page : pages)
                tones.push_back(novus::look::ToneOf(page));
            std::ranges::sort(tones);
            Check(std::ranges::adjacent_find(tones) == tones.end(), "no two pages have the same hue");
            Shot("home");
            // The plate on its way there and back.
            const auto glides = [](Action action, const std::string& name) {
                input::Push(action);
                for (const char* part : {"-1", "-2", "-3"})
                {
                    Steps(2);
                    Shot(name + part);
                }
                Steps(30);
            };
            glides(Action::Up, "home-to-search");
            CheckBar("Search, Close", "the search over the page list");
            Shot("home-search");
            glides(Action::Down, "home-from-search");
            CheckBar("Open, Close", "down from the search");
            Press(Action::Select);
            Check(At(0, 0), "and it's the first page A opens, straight on a tab");
            Press(Action::NextTab);
            Check(At(0, 1), "RB goes to the next tab");
            Presses({Action::Back, Action::Select});
            Check(At(0, 1), "A on a page opens the tab it was last on");
            Press(Action::NextTab);
            Check(At(0, 1), "RB at the last tab stays there and names the next page");
            Shot("leaving");
            const auto was = pad;
            pad = input::Device::Keyboard;
            Shot("leaving-keyboard");
            pad = was;
            Press(Action::NextTab);
            Check(At(1, 0), "and one more goes to it");
            Shot("left");
            Press(Action::PrevTab);
            Check(At(1, 0), "LB at the first tab stays there");
            Shot("leaving-back");
            Press(Action::PrevTab);
            Check(At(0, 1), "and one more goes back to the last tab before it");
            // A run of presses, a tenth of a second apart.
            const auto run = [](int presses) {
                for (int i = 0; i < presses; ++i)
                {
                    input::Push(Action::NextTab);
                    Steps(6);
                }
            };
            Menu(false, true, 0, 0);
            run(12);
            Check(At(0, 1), "RB pressed fast stops at the last tab");
            Steps(30);
            Press(Action::NextTab);
            Check(At(1, 0), "and goes on after a pause");
            Menu(false, true, 0, 1);
            Press(Action::NextTab);
            Press(Action::Down);
            Press(Action::NextTab);
            Check(At(0, 1), "another button calls it off");
            Steps(240);
            Press(Action::NextTab);
            Check(At(0, 1), "and so does waiting");
            Menu(false, true, 0, 1);
            Presses({Action::PrevTab, Action::PrevTab, Action::PrevTab});
            Check(At(static_cast<int>(pages.size()) - 1, static_cast<int>(pages.back().tabs.size()) - 1),
                "LB before the first tab is the last one there is");
            Press(Action::Back);
            Press(Action::Select);
            Check(At(static_cast<int>(pages.size()) - 1, static_cast<int>(pages.back().tabs.size()) - 1),
                "B from there is on that page in the list");

            // The search is in the ring: down past the last page and up from the first both get to it.
            Presses({Action::Back, Action::Down});
            CheckBar("Search, Close", "down from the last page");
            Press(Action::Up);
            Press(Action::Select);
            Check(At(static_cast<int>(pages.size()) - 1, static_cast<int>(pages.back().tabs.size()) - 1),
                "up from the search is the last page");
            Press(Action::Back);
            Held(Action::Up, 12);
            CheckBar("Search, Close", "up held");
            Held(Action::Down, 20);
            Press(Action::Select);
            Check(At(static_cast<int>(pages.size()) - 1, static_cast<int>(pages.back().tabs.size()) - 1),
                "down held stops on the last page");

            // Y works from anywhere in the list, and A on the search does the same.
            Press(Action::Back);
            Press(Action::Reset);
            Check(input::Typing(), "Y on the page list opens the search");
            Press(Action::Back);
            Check(!input::Typing() && OnHome(), "B leaves it");
            Press(Action::Down);
            Press(Action::Select);
            Check(input::Typing(), "A on the search opens it too");
            Shot("find-typing");
            for (const char c : std::string("extra"))
                input::PushText(static_cast<wchar_t>(c));
            Steps(2);
            Press(Action::NextTab);
            Check(!input::Typing(), "RB is Done");
            Shot("find");
            Check(Prompt(Hint::Back) == "Back" && Prompt(Hint::Select) == "Toggle", "what was found can be used");
            Press(Action::Back);
            Check(OnHome(), "B from what was found is the page list");
            Press(Action::Reset);
            for (const char c : std::string("zzz"))
                input::PushText(static_cast<wchar_t>(c));
            Steps(2);
            Press(Action::NextTab);
            Shot("find-none");
            CheckBar("Back", "a search with nothing in it");
        }

        // Every kind of row, with what the bar says for it.
        void Rows()
        {
            Menu(false, true, 0, 0);
            CheckBar("Toggle, Back", "a toggle");
            Press(Action::Select);
            Shot("toggle-on");
            Check(Row<Toggle>("player.basics.god").On(), "A turns a toggle on");
            CheckBar("Toggle, Reset, Back", "a toggle that's on");
            Presses({Action::Select, Action::Down, Action::Down});
            CheckBar("Back", "a locked row");
            Shot("locked");
            Presses({Action::Down, Action::Down});
            CheckBar("Type, Change, Back", "a slider");
            Shot("slider");
            Presses({Action::Right, Action::Right});
            CheckBar("Type, Change, Reset, Back", "a slider off its default");
            Shot("slider-changed");
            Press(Action::Down);
            Shot("slider-changed-rest");
            Press(Action::Up);
            Press(Action::Reset);
            Check(Row<Slider>("player.basics.speed").IsDefault(), "Y puts it back");

            Menu(false, true, 0, 1);
            CheckBar("List, Change, Back", "a choice");
            Shot("choice");
            Press(Action::Right);
            Shot("choice-changed");
            Press(Action::Left);
            Presses({Action::Down, Action::Select});
            CheckBar("Pick, Back", "a list to pick from");
            Presses({Action::Right, Action::Down});
            Shot("pick");
            Press(Action::Select);
            Check(Row<Choice>("player.more.many").Index() == 7, "A picks the option the focus is on");
            Press(Action::Reset);
            Press(Action::Down);
            CheckBar("Run, Change, List, Back", "a choice that runs");
            Shot("choice-run");
            Press(Action::Down);
            CheckBar("Run, Back", "a button");
            Shot("button");
            Press(Action::Select);
            Shot("button-pressed");
            Press(Action::Down);
            Shot("danger");
            Press(Action::Select);
            CheckBar("Select, Choose, Cancel", "a question");
            Shot("question");
            Press(Action::NextTab);
            Check(Prompt(Hint::Change) == "Choose", "RB does nothing under a question");
            Press(Action::Right);
            Shot("question-sure");
            Press(Action::Back);
            CheckBar("Run, Back", "after B, the row");

            Menu(false, true, 1, 1);
            CheckBar("Open, Back", "a group");
            Shot("group");
            Press(Action::Select);
            Shot("group-open");
            Press(Action::NextTab);
            Check(At(1, 1), "RB does nothing past a tab");
            Press(Action::Back);
            CheckBar("Open, Back", "B from a group");

            Menu(false, true, 2, 0);
            CheckBar("Edit, Back", "a line of text");
            Shot("text");
            Presses({Action::Down, Action::Down});
            CheckBar("Toggle, Options, Back", "a row with options");
            Press(Action::Options);
            Shot("options");
            Press(Action::Back);

            Press(Action::NextTab);
            Shot("no-heading-count");

            // A job that's still running.
            Menu(false, true, 0, 1);
            Held(Action::Up, 12);
            Presses({Action::Down, Action::Down, Action::Down});
            auto& heal = Row<Button>("player.more.heal");
            auto& reset = Row<Button>("player.more.reset");
            reset.confirm.clear();
            Presses({Action::Select, Action::Down, Action::Select});
            heal.Work();
            reset.Work();
            while (heal.SincePressed() < 0.8f || reset.SincePressed() < 0.8f)
                Steps(1);
            Shot("busy");
            CheckBar("Back", "a button that's still running");
            heal.Flash("Done");
            reset.Flash("Nothing to reset", true);
            Steps(2);
            Shot("failed");
        }

        // ---- typing

        Slider& Number(const char* id)
        {
            return Row<Slider>(id);
        }

        void NumberPages()
        {
            auto& page = AddPage("Numbers", "sliders");
            auto& tab = AddTab(page, "All");
            auto* wide = Make<Slider>("n.offset", "Offset", "Either way.", -5.0f, 5.0f, 0.5f, 0.0f, " m");
            auto* named = Make<Slider>("n.fov", "Field of View", "Game keeps the game's own.", 60.0f, 120.0f, 1.0f, 60.0f, "");
            named->text = [](float value) { return value <= 60 ? std::string("Game") : std::string(); };
            auto* clock = Make<Slider>("n.clock", "Time of Day", "Reads 14:30.", 0.0f, 24.0f, 0.25f, 12.0f, "");
            clock->text = [](float value) {
                return std::format("{:02}:{:02}", static_cast<int>(value), static_cast<int>(value * 60) % 60);
            };
            clock->parse = [](std::string_view text) -> std::optional<float> {
                return text == "14:30" ? std::optional(14.5f) : std::nullopt;
            };
            auto* live = Make<Slider>("n.live", "Fuel", "The game's own.", 0.0f, 100.0f, 1.0f, 50.0f, "%");
            live->read = [] { return std::optional(40.0f); };
            Add(tab, "Numbers",
                {Make<Slider>("n.speed", "Run Speed", "How fast you run.", 50.0f, 300.0f, 10.0f, 100.0f, "%"), wide,
                    Make<Slider>("n.scale", "Time Scale", "How fast time passes.", 0.0f, 10.0f, 0.5f, 1.0f, "x"), named, clock, live})
                .Look("sliders", "amber");
            auto& text = AddTab(page, "Text");
            static std::string name = "Sandbox";
            Add(text, "Text",
                {Make<TextField>("n.name", "Name", "What you're called.", [] { return name; },
                    [](std::string typed) { name = std::move(typed); })});
            AddTab(AddPage("Other", "globe"), "All");
        }

        void Type(const std::string& text)
        {
            for (const char c : text)
                input::PushText(static_cast<wchar_t>(c));
            Steps(2);
        }

        void Typing()
        {
            Menu(false, true, 0, 0);
            Press(Action::Select);
            CheckBar("Type, Cancel", "the number pad");
            Shot("number-empty");
            // One is where it starts. Four is under it, and Zero has the bottom row to itself.
            Presses({Action::Select, Action::Down, Action::Select});
            Shot("number");
            Presses({Action::Down, Action::Down, Action::Select});
            Shot("number-whole");
            Press(Action::NextTab);
            Check(Number("n.speed").Value() == 140, "1, 4, 0 and RB is 140");
            Press(Action::Select);
            Type("999");
            Shot("number-over");
            Press(Action::NextTab);
            Check(Number("n.speed").Value() == 300, "a number over the most is the most");
            Press(Action::Select);
            Type("1-2.5x");
            Press(Action::NextTab);
            Check(Number("n.speed").Value() == 130, "a slider with no use for a point or a minus takes neither");
            Press(Action::Select);
            Type("77");
            Press(Action::Back);
            Check(Number("n.speed").Value() == 130, "B leaves it as it was");
            Press(Action::Select);
            Press(Action::NextTab);
            Check(Number("n.speed").Value() == 130 && !input::Typing(), "Done with nothing typed changes nothing");
            Press(Action::Select);
            Type("12");
            Press(Action::Options);
            Press(Action::Reset);
            Press(Action::PrevTab);
            Type("00");
            // Up from One comes round to Zero, and left from there to Done.
            Presses({Action::Up, Action::Left, Action::Select});
            Check(Number("n.speed").Value() == 100, "X deletes, and Done on the keys keeps it");

            Presses({Action::Down, Action::Select});
            Type("2.5");
            Presses({Action::Up, Action::Right, Action::Right, Action::Select});
            Shot("number-minus");
            Press(Action::NextTab);
            Check(Number("n.offset").Value() == -2.5f, "the minus goes in front of what's there");
            Press(Action::Select);
            Type("-");
            Press(Action::NextTab);
            Check(Number("n.offset").Value() == -2.5f, "a minus alone changes nothing");

            Presses({Action::Down, Action::Select});
            Type("1,5");
            Shot("number-point");
            Press(Action::NextTab);
            Check(Number("n.scale").Value() == 1.5f, "a comma is a point");

            Presses({Action::Down, Action::Select});
            Shot("number-named");
            Press(Action::Back);

            Presses({Action::Down, Action::Select});
            Shot("number-clock");
            Type("14:30");
            Press(Action::NextTab);
            Check(Number("n.clock").Value() == 14.5f, "a slider that reads its own text has the whole keyboard");

            Presses({Action::Down, Action::Select});
            Shot("number-live");
            Press(Action::Back);

            Menu(false, true, 0, 1);
            Press(Action::Select);
            CheckBar("Type, Cancel", "the keyboard");
            Shot("text");
            Press(Action::PrevTab);
            Shot("text-shift");
            Press(Action::Select);
            Press(Action::Reset);
            Press(Action::Select);
            Press(Action::Options);
            Press(Action::Up);
            Press(Action::Up);
            Held(Action::Right, 6);
            Shot("text-done");
            Press(Action::Select);
            Check(Row<TextField>("n.name").ValueText() == "SandboxQ", "shift, space, delete and Done do what they say");
            // The keyboard's own keys have no buttons to show.
            Press(Action::Select);
            pad = input::Device::Keyboard;
            Steps(2);
            CheckBar("Keep, Cancel", "a keyboard on the same line");
            Shot("text-keyboard");
            pad = input::Device::PlayStation;
            Steps(2);
            Shot("text-playstation");
            Press(Action::Back);
            Menu(false, true, 0, 0);
            Shot("rows-playstation");
            Press(Action::Select);
            Shot("number-playstation");
        }

        // ---- the line under the title

        void StripPages()
        {
            const auto page = [](const char* name, const char* symbol, const char* tone, std::initializer_list<const char*> tabs) {
                auto& made = AddPage(name, symbol);
                for (const char* tab : tabs)
                {
                    auto* row = Make<Toggle>(std::format("s.{}.{}", name, tab), "Something", "It does something.");
                    row->options = {Make<Toggle>(std::format("s.{}.{}.option", name, tab), "An Option", "")};
                    Add(AddTab(made, tab), tab, {row}).Look("star", tone);
                }
            };
            page("Teleport", "map-pin", "cyan", {"Car", "Nearby", "Route", "Saved"});
            page("Car", "car", "amber", {"Condition", "Cosmetics", "Handling", "Looks", "Parts", "Upgrades"});
            page("Achievements and Collectibles", "star", "purple", {"Story", "Exploration", "Challenges", "Hidden", "Everything Else"});
            page("Loadout and Equipment", "crosshair", "rose", {"A Tab With Quite a Long Name", "Two"});
            page("Glyphs", "grid", "blue", {"All"});
        }

        void Strip()
        {
            const auto& pages = Pages();
            for (const bool playstation : {false, true})
            {
                pad = playstation ? input::Device::PlayStation : input::Device::Xbox;
                for (size_t p = 0; p < pages.size(); ++p)
                    for (size_t t = 0; t < pages[p].tabs.size(); ++t)
                    {
                        if (playstation && t != 1)
                            continue;
                        Menu(false, true, static_cast<int>(p), static_cast<int>(t));
                        Shot(std::format("{}{}-{}", playstation ? "ps-" : "", p + 1, t + 1));
                    }
            }
            pad = input::Device::Xbox;
            for (const char* id : {"s.Teleport.Car", "s.Teleport.Route", "s.Car.Condition", "s.Glyphs.All"})
                Row<Toggle>(id).Press();
            Menu(false, true, 0, 3);
            Shot("on-elsewhere");
            Menu(false, true, 0, 0);
            Press(Action::Options);
            Shot("path");
            Menu(false, true, 3, 0);
            Press(Action::Options);
            Shot("path-long");
            Press(Action::Back);
            Press(Action::Back);
            Shot("home-on");
            Presses({Action::Up, Action::Up});
            Shot("home-on-focus");
        }

        // ---- the welcome

        void Welcome()
        {
            Row<Toggle>("settings.menu.welcomed").Load(Stored{false});
            desk = false;
            Steps(60);
            Shot("xbox");
            Check(Prompt(Hint::Move) == "Move" && Prompt(Hint::Back).empty(), "the welcome says how to move and has no way back");
            Press(Action::Back);
            Check(Prompt(Hint::Move) == "Move", "B leaves it up");
            pad = input::Device::PlayStation;
            Steps(5);
            Shot("playstation");
            Presses({Action::Up});
            Shot("done");
            Press(Action::Select);
            Check(OnHome() && Row<Toggle>("settings.menu.welcomed").On(), "Done is the page list");
            CheckBar("Open, Close", "the page list after it");
        }

        // ---- sizes, sides, opacity and accents

        void Screens()
        {
            struct Screen
            {
                int width;
                int height;
                float scale;
            };
            Row<Toggle>("player.basics.god").Press();
            Row<Slider>("player.basics.speed").SetValue(140);
            for (const auto& [width, height, scale] :
                {Screen{1920, 1080, 100}, {3840, 2160, 100}, {1280, 720, 100}, {800, 600, 100}, {1920, 1080, 150}})
            {
                Size(width, height);
                Scale(scale);
                const std::string screen = std::format("{}x{}-{}-", width, height, scale);
                Menu(false, true, 0, 0);
                Shot(screen + "rows");
                Press(Action::Back);
                Shot(screen + "home");
                Menu(false, true, 2, 0);
                Press(Action::Select);
                Shot(screen + "text");
                Press(Action::Back);
                Menu(false, true, 0, 0);
                Presses({Action::Down, Action::Down, Action::Down, Action::Down, Action::Down, Action::Select});
                Check(input::Typing(), "the slider is being typed at " + screen);
                Shot(screen + "number");
                Press(Action::Back);
                Held(Action::Up, 12);
                Menu(false, true, 0, 1);
                Held(Action::Down, 5);
                Press(Action::Select);
                Shot(screen + "question");
                Press(Action::Back);
                Held(Action::Up, 12);
                Menu(false, true, 2, 2);
                WaitForArt();
                Shot(screen + "browser");
                Menu(false, true, 4, 0);
                Shot(screen + "settings");
            }
            Size(1920, 1080);
            Scale(100);
            Menu(false, true, 4, 0);
            Shot("goes-on");
            Held(Action::Down, 20);
            Shot("at-the-end");

            opacity = 0.6f;
            Menu(false, true, 4, 0);
            Shot("opacity-settings");
            Menu(false, true, 2, 2);
            WaitForArt();
            Shot("opacity-browser");
            opacity = 1;

            Row<Choice>("settings.menu.side").Pick(1);
            Menu(false, true, 0, 0);
            Shot("right-rows");
            Press(Action::Back);
            Shot("right-home");
            Menu(false, true, 2, 0);
            Press(Action::Select);
            Shot("right-text");
            Press(Action::Back);
            Row<Choice>("settings.menu.side").Pick(0);
        }

        void Accents()
        {
            Row<Toggle>("player.basics.god").Press();
            Row<Slider>("player.basics.speed").SetValue(140);
            struct Accent
            {
                const char* name;
                ImU32 colour;
            };
            for (const auto& [name, colour] : {Accent{"own", 0}, {"pale", IM_COL32(255, 236, 170, 255)},
                     {"white", IM_COL32(255, 255, 255, 255)}, {"dark", IM_COL32(40, 30, 120, 255)}, {"red", IM_COL32(200, 30, 40, 255)}})
            {
                novus::ThemeStore::SetAccentOverride(colour);
                const std::string accent = name;
                Menu(false, true, 0, 0);
                Shot(accent + "-rows");
                Held(Action::Down, 5);
                Shot(accent + "-slider");
                Press(Action::Select);
                Type("14");
                Shot(accent + "-number");
                Press(Action::Back);
                Held(Action::Up, 12);
                Menu(false, true, 0, 1);
                Held(Action::Down, 4);
                Shot(accent + "-button");
                Held(Action::Up, 12);
                Press(Action::Back);
                Shot(accent + "-home");
                Menu(false, true, 2, 2);
                WaitForArt();
                Shot(accent + "-browser");
            }
            novus::ThemeStore::SetAccentOverride(0);
        }

        // LB and RB go from the ends of the tabs to the ends of a browser's categories, and back.
        void Categories()
        {
            const auto& pages = Pages();
            const auto page = std::ranges::find_if(pages, [](const catalog::Page& each) {
                return std::ranges::any_of(each.tabs, [](const catalog::Tab& tab) { return tab.browser && tab.browser->categories.size() > 1; });
            });
            if (page == pages.end())
            {
                Check(false, "a page has a browser with categories");
                return;
            }
            const int at = static_cast<int>(page - pages.begin());
            const int browser = static_cast<int>(std::ranges::find_if(page->tabs, [](const catalog::Tab& tab) { return tab.browser != nullptr; }) -
                                                 page->tabs.begin());
            const auto steps = [](Action action, const std::string& name) {
                input::Push(action);
                for (int part = 1; part <= 8; ++part)
                {
                    Steps(part == 1 ? 1 : 2);
                    Shot(std::format("{}-{}", name, part));
                }
                Steps(30);
                Shot(name + "-there");
            };
            const bool after = browser + 1 < static_cast<int>(page->tabs.size());
            Menu(false, true, at, after ? browser + 1 : browser - 1);
            steps(after ? Action::PrevTab : Action::NextTab, "in");
            Check(At(at, browser), "the bumpers get to the browser");
            steps(after ? Action::NextTab : Action::PrevTab, "out");
            // Past the page's end the next page's name takes the place of the tabs, from a browser too.
            Menu(false, true, at, after ? 0 : static_cast<int>(page->tabs.size()) - 1);
            for (int i = 0; i < 40 && At(at, after ? 0 : static_cast<int>(page->tabs.size()) - 1); ++i)
                Press(after ? Action::PrevTab : Action::NextTab);
            Check(!At(at, browser), "the bumpers get past the page from there too");
            Menu(false, true, at, after ? 0 : static_cast<int>(page->tabs.size()) - 1);
            steps(after ? Action::PrevTab : Action::NextTab, "leave");
        }

        constexpr Scene scenes[] = {
            {"pad-moves", &SandboxPages, &Moves},
            {"pad-rows", &SandboxPages, &Rows},
            {"pad-typing", &NumberPages, &Typing},
            {"pad-strip", &StripPages, &Strip},
            {"pad-welcome", &SandboxPages, &Welcome},
            {"pad-screens", &SandboxPages, &Screens},
            {"pad-accents", &SandboxPages, &Accents},
            {"pad-categories", &SandboxPages, &Categories},
        };
    }

    std::span<const Scene> PadScenes()
    {
        return scenes;
    }
}
