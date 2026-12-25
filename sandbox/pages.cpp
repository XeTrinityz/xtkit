#include "pages.h"

#include "art.h"
#include "glyphs.h"
#include "items.h"

#include <windows.h>

#include <atomic>
#include <format>
#include <string>
#include <vector>

#include "xt/core/log.h"
#include "xt/features/catalog.h"

namespace sandbox::pages
{
    namespace
    {
        using namespace xt;
        using namespace xt::catalog;

        std::atomic<int> ticks = 0;
        std::string name = "Sandbox";
        std::string search;
        std::string spotName = "Spot";

        void AddPlayer()
        {
            auto& page = AddPage("Player", "user");
            auto& basics = AddTab(page, "Basics");

            auto* god = Make<Toggle>("player.basics.god", "Invincibility", "Nothing hurts you");
            auto* regen = Make<Toggle>("player.basics.regen", "Regen", "Counts ticks while on.");
            regen->tick = [] { ++ticks; };
            regen->restore = [] { log::Info("sandbox: regen stopped after {} ticks", ticks.load()); };
            auto* locked = Make<Toggle>("player.basics.locked", "Locked Row", "Always locked.");
            locked->block = [] { return std::string("Needs a save loaded"); };
            auto* shown = Make<Toggle>("player.basics.shown", "Show Extra Row", "Shows the row under it.");
            auto* extra = Make<Toggle>("player.basics.extra", "Extra Row", "Only there while the one above is on.");
            extra->hidden = [shown] { return !shown->On(); };
            Add(basics, "Toggles", {god, regen, locked, shown, extra}).Look("shield", "rose");

            Add(basics, "Sliders",
                {
                    Make<Slider>("player.basics.speed", "Run Speed", "How fast you run.", 50.0f, 300.0f, 10.0f,
                        100.0f, "%"),
                    Make<Slider>("player.basics.jump", "Jump Height", "How high you jump.", 0.5f, 5.0f, 0.25f,
                        1.0f, " m"),
                    Make<Slider>("player.basics.ammo", "Ammo", "Rounds in the magazine.", 0.0f, 120.0f, 1.0f,
                        30.0f, ""),
                }).Look("bolt", "amber");

            auto& more = AddTab(page, "More");
            auto* place = Make<Choice>("player.more.place", "Teleport To", "Pick a place and press it.",
                std::vector<std::string>{"Camp", "Bridge", "Tower", "Bunker"});
            place->run = [place] { log::Info("sandbox: teleport to {}", place->Selected()); };
            std::vector<std::string> many;
            for (int i = 1; i <= 12; ++i)
                many.push_back(std::format("Option {}", i));
            Add(more, "Choices",
                {
                    Make<Choice>("player.more.difficulty", "Difficulty", "How hard the game is.",
                        std::vector<std::string>{"Easy", "Normal", "Hard"}, 1),
                    Make<Choice>("player.more.many", "Long List", "Twelve options to scroll.", many),
                    place,
                }).Look("list", "blue");

            auto* plain = Make<Button>("player.more.heal", "Heal", "Fills your health now.",
                [] { log::Info("sandbox: heal pressed"); });
            auto* sure = Make<Button>("player.more.reset", "Reset Progress", "Asks first.",
                [] { log::Info("sandbox: reset confirmed"); });
            sure->danger = true;
            sure->confirm = "Your progress goes back to the start. This can't be undone.";
            auto* asks = Make<Button>("player.more.swap", "Swap Parts", "Asks with a count.",
                [] { log::Info("sandbox: swap confirmed"); });
            asks->danger = true;
            asks->ask = [] { return std::format("This replaces {} parts.", ticks.load() % 7 + 1); };
            auto* valued = Make<Button>("player.more.go", "Go Home", "Shows how far.",
                [] { log::Info("sandbox: go home pressed"); });
            valued->value = [] { return std::string("120 m"); };
            // One row with a game picture among rows without, to show how a mixed card lines up.
            plain->icon = art::Icon::Photo;
            Add(more, "Buttons", {plain, sure, asks, valued}).Look("play", "purple");
        }

        void AddWorld()
        {
            auto& page = AddPage("World", "globe");
            auto& time = AddTab(page, "Time");
            auto* clock = Make<Readout>("world.time.clock", "Clock", "Read on the game thread.", [] {
                SYSTEMTIME now{};
                GetLocalTime(&now);
                return std::format("{:02}:{:02}:{:02}", now.wHour, now.wMinute, now.wSecond);
            });
            auto* status = Make<Readout>("world.time.status", "Ticks", "", [] { return std::format("{} ticks", ticks.load()); });
            Add(time, "Clock", status,
                {
                    clock,
                    Make<Toggle>("world.time.freeze", "Freeze Time", "The clock stops."),
                    Make<Slider>("world.time.scale", "Time Scale", "How fast time passes.", 0.0f, 10.0f, 0.5f,
                        1.0f, "x"),
                }).Look("clock", "cyan");

            auto& weather = AddTab(page, "Weather");
            auto* group = Make<Group>("world.weather.kinds", "Weather Kinds", "Which weather can come.");
            for (const char* kind : {"Rain", "Fog", "Storm", "Snow"})
                group->options.push_back(Make<Toggle>(std::format("world.weather.{}", kind), kind, "Can come.", true));
            Add(weather, "Sky", {group}).Look("wind", "teal");

            auto& empty = AddTab(page, "Empty");
            auto* gone = Make<Toggle>("world.empty.gone", "Never Shown", "Hidden.");
            gone->hidden = [] { return true; };
            Add(empty, "Nothing", {gone});
            empty.empty = [] { return std::string("Load a save to see this."); };
        }

        void AddItems(int items)
        {
            auto& page = AddPage("Items", "package");
            auto& list = AddTab(page, "Inventory");

            auto* named = Make<TextField>("items.list.name", "Name", "What you're called.", [] { return name; },
                [](std::string text) {
                    name = std::move(text);
                    log::Info("sandbox: name is {}", name);
                });
            auto* find = Make<TextField>("items.list.search", "Search", "Clears with an empty line.", [] { return search; },
                [](std::string text) {
                    search = std::move(text);
                    log::Info("sandbox: search is '{}'", search);
                });
            find->blank = true;

            auto* spot = Make<Toggle>("items.list.pinned", "Saved Spot", "Has its own options.");
            spot->options = {
                Make<TextField>("items.list.rename", "Rename", "A new name.", [] { return spotName; },
                    [](std::string text) {
                        log::Info("sandbox: renamed to {}", text);
                        spotName = std::move(text);
                    }),
                Make<Toggle>("items.list.pin", "Pin", "Keeps it on top."),
                Make<Button>("items.list.delete", "Delete", "Removes it.", [] { log::Info("sandbox: deleted"); }),
            };
            spot->icon = art::Icon::Ring;
            spot->options.front()->icon = art::Icon::Diamond;
            Add(list, "Text", {named, find, spot}).Look("pencil", "emerald");

            std::vector<Feature*> rows;
            for (int i = 1; i <= 30; ++i)
            {
                rows.push_back(Make<Toggle>(std::format("items.list.item{}", i), std::format("Item {}", i),
                    "Long list to scroll."));
                rows.back()->icon = art::At(i - 1);
            }
            auto& section = Add(list, "Many Rows", {});
            section.rows = rows;
            section.Look("grid", "nitro");

            auto& spots = AddTab(page, "Spots");
            static std::vector<Section> dynamic = [] {
                std::vector<Section> made;
                for (int map = 1; map <= 2; ++map)
                {
                    Section section;
                    section.heading = std::format("Map {}", map);
                    section.symbol = "map-pin";
                    for (int i = 1; i <= 3; ++i)
                    {
                        section.rows.push_back(Make<Button>(std::format("items.spots.m{}s{}", map, i),
                            std::format("Spot {}", i), "Takes you there.",
                            [map, i] { log::Info("sandbox: spot {} on map {}", i, map); }));
                        section.rows.back()->icon = art::At(map + i);
                    }
                    made.push_back(std::move(section));
                }
                return made;
            }();
            spots.more = []() -> const std::vector<Section>& { return dynamic; };
            items::Add(page, items);
        }
    }

    void Add(int items)
    {
        AddPlayer();
        AddWorld();
        AddItems(items);
        glyphs::AddPage();
    }
}
