#include "scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "stage.h"
#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/features/game.h"
#include "xt/novus/widgets/widgets.h"

namespace offline
{
    using namespace stage;
    using namespace xt;

    namespace
    {
        constexpr const char* ForGood = "This stays in your save.";

        // The same numbers every run, so pictures match.
        uint32_t Hash(uint32_t value)
        {
            value ^= value >> 16;
            value *= 0x7FEB352Du;
            value ^= value >> 15;
            value *= 0x846CA68Bu;
            value ^= value >> 16;
            return value;
        }

        // What was typed into the stack's own count.
        std::string typedCount;

        browse::Outcome Nothing(const browse::Entry&, int)
        {
            return {};
        }

        // Who an action that takes many ran for. The gear can't be given.
        std::vector<std::string> took;

        browse::Outcome Took(const browse::Entry& entry, int)
        {
            took.push_back(entry.name);
            return {entry.category == 1 ? "No room for it" : "Given", entry.category == 1};
        }

        Button* Job(const char* id, const char* label, const char* help, const char* confirm = "")
        {
            auto* row = catalog::Make<Button>(id, label, help, [] {});
            row->confirm = confirm;
            return row;
        }

        std::string Metres(float metres)
        {
            return metres < 1000 ? std::format("{:.0f} m", metres) : std::format("{:.1f} km", metres / 1000);
        }

        // A coloured disc. Every 5th has no picture, so the glyph stands in for it.
        bool Art(uint64_t key, ui::icons::Image& image)
        {
            if (key % 5 == 0)
                return false;
            constexpr int Size = 128;
            image.width = image.height = Size;
            image.alpha.assign(Size * Size, 0);
            image.colour.assign(Size * Size * 3, 0);
            const uint32_t hash = Hash(static_cast<uint32_t>(key));
            for (int y = 0; y < Size; ++y)
                for (int x = 0; x < Size; ++x)
                {
                    const float u = (static_cast<float>(x) + 0.5f) / Size * 2 - 1;
                    const float v = (static_cast<float>(y) + 0.5f) / Size * 2 - 1;
                    if (std::hypot(u, v) > 0.9f)
                        continue;
                    const size_t at = static_cast<size_t>(y * Size + x);
                    image.alpha[at] = 255;
                    for (size_t c = 0; c < 3; ++c)
                        image.colour[at * 3 + c] = static_cast<unsigned char>(90 + (hash >> (c * 8)) % 120 - y / 4);
                }
            return true;
        }

        // One category, a filter, three numbers, two actions, two rows of its own and a button for the whole list.
        void AddRoster(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.roster", "Roster", "Everyone under your command");
            list->categories = {{"Marines", "user", "cyan"}};
            list->columns = {{"Level", "", {}}, {"XP", "", {}}, {"Missions", "", {}}};
            list->states = {"Ready", "Wounded", "Tired", "Traumatized", "In Care"};
            list->primary = {"Promote", &Nothing, 1, ForGood, "Choose their perks in the armory"};
            list->secondary = {"Make Ready", &Nothing, 1, ForGood, "No wounds, trauma or tiredness left"};
            list->more = [rows = std::vector<Feature*>{
                              Job("b.roster.perks", "Reroll Perks", "New perks to choose from", ForGood),
                              Job("b.roster.classes", "Reroll Classes", "New classes to choose from", ForGood)}](
                             const browse::Entry&) { return rows; };
            list->extras = {Job("b.roster.all", "Make Everyone Ready", "No wounds, trauma or tiredness left", ForGood)};

            struct Marine
            {
                const char* name;
                const char* role;
                int state;
                std::array<float, 3> values;
                const char* about;
            };
            constexpr Marine marines[] = {
                {"Duncan Torrance", "Medic", 0, {10, 111, 6},
                    "Perks: Bold Level 2, Field Surgeon\nGear: Aiming Sight, Battle Drone\nTrait: Fearless"},
                {"Ezekiel Smith", "Tecker", 1, {10, 111, 12},
                    "Perks: Avenger Level 1, Bold Level 3, Quick Hands, Steady Aim\n"
                    "Gear: Advanced Radio Backpack, Battle Drone\nTrait: none"},
                {"Luna Sainz", "Sergeant", 0, {10, 111, 9}, "Perks: Commander, Inspiring\nGear: none\nTrait: Reckless"},
                {"Moises Aparicio", "Gunner", 3, {9, 64, 2}, "Perks: none\nGear: Advanced Tracking System\nTrait: Slow Healer"},
            };
            constexpr std::array Conditions{"", ", wounded", ", tired", ", traumatized", ", in care"};
            std::vector<browse::Entry> entries;
            for (const auto& marine : marines)
            {
                browse::Entry entry;
                entry.key = entries.size() + 1;
                entry.name = marine.name;
                entry.detail = std::string(marine.role) + Conditions[static_cast<size_t>(marine.state)];
                entry.about = marine.about;
                entry.state = marine.state;
                entry.values = {marine.values[0], marine.values[1], marine.values[2], 0};
                entries.push_back(std::move(entry));
            }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Roster", list);
        }

        // Categories, a filter, no numbers, and a choice for the whole list.
        void AddTraining(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.training", "Training", "Everything a marine can have");
            list->categories = {{"Perks", "medal", "amber"}, {"Gear", "backpack", "cyan"}, {"Weapons", "rifle", "rose"},
                {"Classes", "rank", "blue"}, {"Traits", "user", "purple"}};
            list->states = {"Has", "Missing"};
            list->picks = {catalog::Make<Choice>("b.training.marine", "Marine", "Who it's for",
                std::vector<std::string>{"Duncan Torrance", "Ezekiel Smith", "Luna Sainz", "Moises Aparicio"}, 1)};
            list->primary = {"Give", &Took, 1, ForGood, "Free, whatever their level", false, true};
            list->secondary = {"Take Away", &Nothing, 1, ForGood, "They lose it"};
            constexpr const char* names[] = {"Avenger", "Bold", "Commander", "Fearless", "Field Surgeon", "Inspiring", "Quick Hands",
                "Steady Aim", "Tracker"};
            constexpr const char* gear[] = {"Advanced Radio Backpack", "Advanced Tracking System", "Aiming Sight", "Battle Drone"};
            std::vector<browse::Entry> entries;
            const auto add = [&](std::string name, int category, const char* about) {
                browse::Entry entry;
                entry.key = entries.size() + 1;
                entry.name = std::move(name);
                entry.category = category;
                entry.about = about;
                entry.state = Hash(static_cast<uint32_t>(entry.key)) % 5 == 0 ? 0 : 1;
                entry.detail = entry.state == 0 ? "Has it" : "";
                entries.push_back(std::move(entry));
            };
            for (const char* name : names)
                for (int level = 1; level <= 3; ++level)
                    add(std::format("{} Level {}", name, level), 0, "The squad generates 5% more Retribution Points.");
            for (const char* name : gear)
                add(name, 1, "Marks every enemy it sees for the whole squad, through walls and doors, until they move out of its range.");
            for (const char* name : {"Pulse Rifle", "Smartgun", "Flamethrower", "Shotgun"})
                add(name, 2, "Better aim at long range.");
            for (const char* name : {"Gunner", "Medic", "Recon", "Sergeant", "Tecker"})
                add(name, 3, "");
            for (const char* name : {"Reckless", "Slow Healer"})
                add(name, 4, "Stress builds 20% faster.");
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Training", list);
        }

        // More categories than fit, one number that's shown as text, and a second action most entries can't have.
        void AddPlaces(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.places", "Teleport", "Everything worth going to");
            list->categories = {{"Enemies", "skull", "rose"}, {"Eggs and Nests", "hive", "amber"}, {"Spawn Points", "wind", "purple"},
                {"Survivors", "user", "emerald"}, {"Objectives", "flag", "blue"}, {"Supplies", "package", "cyan"},
                {"Materials and Samples", "flask", "amber"}, {"Terminals", "monitor", "teal"}, {"Lifts and Exits", "log-out", "blue"},
                {"My Spots", "map-pin", "teal"}};
            list->columns = {{"Distance", "", &Metres}};
            list->primary = {"Teleport", &Nothing, 1, "", "The whole squad lands beside it"};
            list->secondary = {"Forget Spot", &Nothing, 1, "", "Takes it off the list"};
            list->extras = {Job("b.places.mark", "Mark Spot", "Adds where the squad is to the list")};
            constexpr const char* names[] = {"Drone", "Egg", "Vent", "Colonist", "Restore the Power", "Mixed Supplies", "Materials",
                "Security Terminal", "Service Lift", "Spot"};
            std::vector<browse::Entry> entries;
            for (int i = 0; i < 64; ++i)
            {
                browse::Entry entry;
                entry.key = static_cast<uint64_t>(i) + 1;
                entry.category = i % 10;
                entry.name = names[i % 10];
                entry.values[0] = static_cast<float>(Hash(static_cast<uint32_t>(i) + 7) % 1900) + 4;
                entries.push_back(std::move(entry));
            }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Teleport", list);
            list->sort->Pick(2);
            list->runSecond->block = [list, needs = list->runSecond->block]() -> std::string {
                const auto* entry = list->SelectedEntry();
                const std::string why = needs();
                return !why.empty() ? why : entry && entry->category != 9 ? "Not one of your spots" : "";
            };
        }

        // Two categories, two numbers, a red second action and a short text.
        void AddSaves(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.saves", "Saves", "Save anywhere, as often as you like");
            list->categories = {{"Mine", "save", "emerald"}, {"The Game's", "clock", "blue"}};
            list->columns = {{"Day", "", {}}, {"Age", "", [](float hours) {
                return hours < 1 ? std::format("{:.0f} min", hours * 60) : hours < 48 ? std::format("{:.0f} h", hours)
                                                                                      : std::format("{:.0f} days", hours / 24);
            }}};
            list->primary = {"Load", &Nothing, 1, "Anything since your last save is lost.", "Works from a mission or the Otago"};
            list->secondary = {"Delete", &Nothing, 1, "The save is gone for good.", "Only the ones you made here"};
            list->extras = {Job("b.saves.now", "Save Now", "A new one each time, even mid-mission")};
            constexpr const char* places[] = {"Otago", "Dead Hills", "Berkley's Dock", "Mining Colony"};
            std::vector<browse::Entry> entries;
            for (int i = 0; i < 12; ++i)
            {
                browse::Entry entry;
                entry.key = static_cast<uint64_t>(i) + 1;
                entry.category = i % 3 == 0 ? 1 : 0;
                entry.name = entry.category ? places[i % 4] : std::format("{} {}", places[i % 4], i);
                entry.detail = std::format("2026-12-{:02} 21:{:02}", 22 - i / 2, 58 - i * 3);
                entry.about = "Before the lift, level 2";
                entry.values = {static_cast<float>(24 - i), 0.4f + static_cast<float>(i * i) * 1.7f, 0, 0};
                entries.push_back(std::move(entry));
            }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Saves", list);
            list->runSecond->danger = true;
            list->sort->Pick(4);
        }

        // Its one number is a word, the longest of which is neither the lowest nor the highest.
        void AddObjectives(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.objectives", "Objectives", "Everything this mission asks for");
            list->categories = {{"Main", "flag", "amber"}, {"Secondary", "flag", "cyan"}, {"Other", "flag", "purple"}};
            list->states = {"Active", "Not Started", "Done", "Failed"};
            list->columns = {{"Progress", "", [list](float state) { return list->states[static_cast<size_t>(state)]; }}};
            list->primary = {"Track", &Nothing, 1, "", "Follow this one on screen"};
            list->secondary = {"Complete", &Nothing, 1, ForGood, "Gets you past one that's stuck"};
            constexpr const char* names[] = {"Reach the comms tower", "Restore power to the lift", "Find the missing crew",
                "Destroy the hive on the lower deck", "Bring back the data drive", "Clear the landing pad"};
            std::vector<browse::Entry> entries;
            for (const char* name : names)
            {
                browse::Entry entry;
                entry.key = entries.size() + 1;
                entry.name = name;
                entry.category = static_cast<int>(entries.size()) % 3;
                entry.state = static_cast<int>(entries.size()) % 4;
                entry.values[0] = static_cast<float>(entry.state);
                entries.push_back(std::move(entry));
            }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Objectives", list);
            list->runSecond->danger = true;
            list->sort->Pick(2);
        }

        // Everything at once: categories, a filter, three numbers, and entries that are locked.
        void AddArmory(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.armory", "Armory", "Every weapon in the game");
            list->categories = {{"Pistols", "pistol", "cyan"}, {"SMGs", "magazine", "blue"}, {"Rifles", "rifle", "amber"},
                {"Shotguns", "ammo", "rose"}, {"Heavy", "flame", "purple"}};
            list->columns = {{"Damage", "", {}}, {"Fire Rate", "rpm", {}}, {"Magazine", "", {}}};
            list->states = {"Carried", "Not Carried"};
            list->primary = {"Give", &Nothing, 1, "", "Takes your second weapon's place"};
            list->lock = [](const browse::Entry& entry) -> std::string { return entry.state == 0 ? "You're carrying it" : ""; };
            constexpr const char* names[] = {"Desert Eagle", "Skorpion", "AK-47", "SPAS-12", "Cobra Assault Cannon", "Sterling", "M16",
                "Beretta 92", "Pancor Jackhammer", "MM-1 Grenade Launcher", "Auto-9", "Uzi"};
            constexpr int kinds[] = {0, 1, 2, 3, 4, 1, 2, 0, 3, 4, 0, 1};
            std::vector<browse::Entry> entries;
            for (size_t i = 0; i < std::size(names); ++i)
            {
                browse::Entry entry;
                entry.key = i + 1;
                entry.name = names[i];
                entry.category = kinds[i];
                entry.state = i % 5 == 0 ? 0 : 1;
                entry.values = {static_cast<float>(20 + i * 7), static_cast<float>(900 - i * 60), static_cast<float>(6 + i * 4), 0};
                entries.push_back(std::move(entry));
            }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Armory", list);
        }

        // Next to nothing: one category, no filter and no numbers.
        void AddGuns(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.guns", "Guns", "Only guns in this level can be given");
            list->categories = {{"Guns", "rifle", "amber"}};
            list->primary = {"Give", &Nothing, 1, "", "A copy with its parts. Takes its slot"};
            constexpr std::pair<const char*, const char*> guns[] = {{"Ashot", "Shotgun"},
                {"Bastard with a Long Barrel and a Scope", "Submachine Gun"}, {"Bulldog", "Assault Rifle"},
                {"Gatling", "Heavy"}, {"Helsing", "Crossbow"}, {"Kalash", "Assault Rifle"},
                {"Shambler", "Shotgun"}, {"Tikhar", "Air Rifle"}, {"Valve", "Sniper Rifle"}};
            std::vector<browse::Entry> entries;
            for (const auto& [name, type] : guns)
            {
                browse::Entry entry;
                entry.key = entries.size() + 1;
                entry.name = name;
                entry.detail = type;
                entry.about = "A home-made gun from the tunnels. It's loud, it kicks and it jams, but there's nothing better up close, and "
                              "the rounds are easy to come by. Keep it clean and it will outlast you.";
                entries.push_back(std::move(entry));
            }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Guns", list);
        }

        // Pictures, groups, a count with Max and as many rows of its own as an entry gets.
        void AddStash(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.stash", "Inventory", "What you carry and what you store");
            list->categories = {{"Backpack", "backpack", "cyan"}, {"Trunk", "car", "amber"}, {"Garage Locker", "box", "purple"}};
            list->columns = {{"Count", "", {}}};
            list->primary = {"Add", &Nothing, 10, "", "More in the stack. Max fills it", true};
            list->secondary = {"Take", &Nothing, 1, "", "Fewer in the stack. One always stays"};
            list->extras = {Job("b.stash.empty", "Empty Everything", "Every box you own", "All of it is gone for good.")};
            list->art = &Art;
            list->lock = [](const browse::Entry& entry) { return entry.key % 7 == 0 ? std::string("In use right now") : std::string(); };
            const auto field = [](const char* id, const char* label, const char* help, const char* value) {
                return catalog::Make<TextField>(id, label, help, [value] { return std::string(value); }, [](std::string) {});
            };
            auto* remove = Job("b.stash.remove", "Remove Stack", "The whole stack", "It's gone for good.");
            remove->danger = true;
            auto* count = catalog::Make<TextField>("b.stash.count", "Count", "How many are in the stack", [] { return std::string("12"); },
                [](std::string text) { typedCount = std::move(text); });
            const std::vector<Feature*> all = {count,
                Job("b.stash.repair", "Repair", "Durability and health back to full"),
                field("b.stash.durability", "Durability %", "Type a number from 0 to 100", "64"),
                field("b.stash.charge", "Charge %", "Type a number from 0 to 100", "100"), remove,
                Job("b.stash.sort", "Sort Backpack", "Stacks it neatly"),
                Job("b.stash.clear", "Empty Backpack", "Only this box", "All of it is gone for good.")};
            const std::vector<Feature*> few(all.begin(), all.begin() + 1);
            list->more = [all, few](const browse::Entry& entry) { return entry.key % 3 == 1 ? all : few; };
            constexpr const char* names[] = {"Scrap Metal", "Duct Tape", "Repair Putty", "Flashlight", "Lead Plates", "Insulated Panel",
                "Flare", "Gas Can", "Medkit", "Scrapper", "Copper Wire", "Impact Hammer"};
            std::vector<browse::Entry> entries;
            for (int i = 0; i < 30; ++i)
            {
                browse::Entry entry;
                entry.key = static_cast<uint64_t>(i) + 1;
                entry.name = names[i % 12];
                entry.category = i % 3;
                entry.group = list->categories[static_cast<size_t>(entry.category)].name;
                entry.values[0] = static_cast<float>(Hash(static_cast<uint32_t>(i)) % 40 + 1);
                entry.detail = i % 4 == 0 ? "64% durability" : "";
                entry.about = "In your backpack. 12 of 20 slots are used there.";
                entries.push_back(std::move(entry));
            }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Inventory", list);
        }

        // Pictures, a choice for where it goes, a count, and more buttons for the whole list than fit beside the search.
        void AddItems(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.items", "Add", "Every item the game hands out");
            list->categories = {{"Tools", "wrench", "amber"}, {"Resources", "package", "teal"}, {"Consumables", "medkit", "rose"}};
            list->primary = {"Add", &Took, 10, "", "Goes where Add To says. Max is a stack", true, true};
            list->picks = {catalog::Make<Choice>("b.items.to", "Add To", "Where added items go",
                std::vector<std::string>{"Backpack", "Trunk", "Garage Locker", "At Your Feet"})};
            list->extras = {Job("b.items.kit1", "Starter Kit", "What you begin with"), Job("b.items.kit2", "Repair Kit", "To fix the car"),
                Job("b.items.kit3", "Survival Kit", "To stay alive")};
            list->art = &Art;
            constexpr const char* words[] = {"Rusty", "Shiny", "Old", "Heavy", "Light", "Worn", "Spare", "Rare"};
            constexpr const char* nouns[] = {"Wrench", "Scrap", "Bandage", "Crowbar", "Copper", "Ration"};
            std::vector<browse::Entry> entries;
            for (int i = 0; i < 48; ++i)
            {
                browse::Entry entry;
                entry.key = static_cast<uint64_t>(i) + 1;
                entry.name = std::format("{} {}", words[i / 6], nouns[i % 6]);
                entry.category = i % 3;
                entries.push_back(std::move(entry));
            }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Add", list);
        }

        // The entry's own row is what its main action needs, like who gets the job.
        void AddJobs(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.jobs", "Jobs", "Every job in the base");
            list->categories = {{"Base", "home", "blue"}, {"Outposts", "beacon", "amber"}};
            list->states = {"Staffed", "Open"};
            list->primary = {"Assign", &Nothing, 1, "", "Whoever has it now is freed"};
            list->secondary = {"Clear Job", &Nothing, 1, "", "Frees whoever works there"};
            auto* who = catalog::Make<Choice>("b.jobs.who", "Worker", "Who gets the job",
                std::vector<std::string>{"Best Fit", "Jan the Technician", "Jan the Miner", "Jan the Botanist", "Jan the Scientist"});
            list->more = [who](const browse::Entry&) { return std::vector<Feature*>{who}; };
            constexpr const char* names[] = {"Kitchen", "Workshop", "Greenhouse", "Research Lab", "Infirmary", "Metals Outpost",
                "Organics Outpost", "Minerals Outpost"};
            std::vector<browse::Entry> entries;
            for (size_t i = 0; i < std::size(names); ++i)
            {
                browse::Entry entry;
                entry.key = i + 1;
                entry.name = names[i];
                entry.category = i < 5 ? 0 : 1;
                entry.state = i % 3 == 0 ? 0 : 1;
                entry.detail = entry.state == 0 ? "Jan the Miner" : "Open";
                entry.about = entry.state == 0 ? "Jan the Miner works here." : "Nobody works here.";
                entries.push_back(std::move(entry));
            }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Jobs", list);
        }

        // One category, no filter, two numbers, and a row the second action needs.
        void AddPeople(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.people", "Everyone", "Everyone in the base");
            list->categories = {{"People", "user", "cyan"}};
            list->columns = {{"Mood", "%", {}}, {"Radiation", "%", {}}};
            list->primary = {"Heal", &Nothing, 1, "", "Cures injuries, illness and radiation"};
            list->secondary = {"Set Mood", &Nothing, 1, "", "Changes how they feel now"};
            auto* mood = catalog::Make<Choice>("b.people.mood", "Mood", "What Set Mood changes it to",
                std::vector<std::string>{"Happy", "Content", "Neutral", "Sad", "Angry", "Rebellious"});
            list->more = [mood](const browse::Entry&) { return std::vector<Feature*>{mood}; };
            std::vector<browse::Entry> entries;
            for (const char* name :
                {"Jan", "Jan the Botanist", "Jan the Miner", "Jan the Refiner", "Jan the Scientist", "Jan the Technician"})
            {
                browse::Entry entry;
                entry.key = entries.size() + 1;
                entry.name = name;
                entry.detail = entry.key % 3 == 0 ? "Broken Arm, Radiation Sickness" : "Healthy";
                entry.about = "Things are looking up. A day off would help.\nWorks at Kitchen.";
                entry.values = {static_cast<float>(40 + entry.key * 9), static_cast<float>(entry.key * 4), 0, 0};
                entries.push_back(std::move(entry));
            }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Everyone", list);
        }

        // Groups, a filter with three states, entries that are locked and long texts.
        void AddResearch(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.research", "Technologies", "Everything that can be researched");
            list->categories = {{"Base", "home", "blue"}, {"Exploration", "compass", "emerald"}, {"Economy", "hammer", "amber"}};
            list->states = {"Researched", "Queued", "Missing"};
            list->primary = {"Research", &Nothing, 1, "Researches this now, for free. It stays in your save.", "Done at once, for free"};
            list->lock = [](const browse::Entry& entry) { return entry.state == 0 ? std::string("Already researched") : std::string(); };
            constexpr const char* names[] = {"Radiation Filter", "Deep Mining Outpost with a Second Drill", "Suit Battery Upgrade II",
                "Greenhouse", "Grappling Hook", "Efficient Refinery", "Medical Bay", "Climbing Gear", "Automated Production",
                "Luxury Quarters"};
            std::vector<browse::Entry> entries;
            for (size_t i = 0; i < 30; ++i)
            {
                browse::Entry entry;
                entry.key = i + 1;
                entry.name = names[i % 10];
                entry.category = static_cast<int>(i / 10);
                entry.group = list->categories[static_cast<size_t>(entry.category)].name;
                entry.state = i % 4 == 0 ? 0 : i % 7 == 0 ? 1 : 2;
                entry.detail = entry.state == 2 ? "" : list->states[static_cast<size_t>(entry.state)];
                entry.about = "Lets the workshop build filters that bring radiation down by 15% in every module next to them. Each "
                              "one uses 20 Metals and 5 Rapidium, and has to be changed every 3 days.";
                entries.push_back(std::move(entry));
            }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Technologies", list);
        }

        // Groups with two buttons for the whole list, and a word like Fitted on an entry.
        void AddParts(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.parts", "Parts", "Every part the mechanics sell");
            list->categories = {{"Stats", "gauge", "rose"}, {"Looks", "sparkles", "purple"}};
            list->primary = {"Fit", &Nothing, 1, "Owns and fits this part. Saves for good.", "Owns it and fits it, for free"};
            list->extras = {Job("b.parts.max", "Max Bike", "The best part in every stat slot", ForGood),
                Job("b.parts.reset", "Reset Bike", "Stock parts and standard paint", ForGood)};
            const std::vector<Feature*> own = {Job("b.parts.repair", "Repair", "Its health back to full"),
                catalog::Make<TextField>("b.parts.health", "Health %", "Type a number from 0 to 100", [] { return std::string("82"); },
                    [](std::string) {}),
                catalog::Make<Toggle>("b.parts.flat", "Flat", "Lets the air out"), Job("b.parts.cure", "Cure", "Takes its quirks away")};
            // Only tires have rows of their own.
            list->more = [own](const browse::Entry& entry) { return entry.group == "Tires" ? own : std::vector<Feature*>(); };
            constexpr const char* slots[] = {"Engine", "Exhaust", "Fuel Tank", "Frame", "Tires", "Saddlebags"};
            std::vector<browse::Entry> entries;
            for (int slot = 0; slot < 6; ++slot)
                for (int level = 0; level < 4; ++level)
                {
                    browse::Entry entry;
                    entry.key = entries.size() + 1;
                    entry.name = level == 0 ? std::format("Stock {}", slots[slot]) : std::format("{} {}", slots[slot], level);
                    entry.group = slots[slot];
                    entry.category = slot < 3 ? 0 : 1;
                    entry.detail = level == 1 ? "Fitted" : level == 0 ? "Owned" : "";
                    entry.symbol = slot == 0 ? "engine" : slot == 1 ? "exhaust" : slot == 2 ? "fuel-tank" : slot == 3 ? "frame"
                                                                                       : slot == 4   ? "tyre" : "saddlebag";
                    entries.push_back(std::move(entry));
                }
            list->Set(std::move(entries));
            catalog::AddBrowser(page, "Parts", list);
        }

        // Waiting on a save, with nothing to list.
        void AddLocked(catalog::Page& page)
        {
            auto* list = catalog::Make<Browser>("b.locked", "Paint", "Every paint they sell");
            list->categories = {{"Paint", "spray-can", "blue"}, {"Decals", "decal", "amber"}};
            list->states = {"Owned", "Missing"};
            list->primary = {"Apply", &Nothing, 1, "", "Puts it on"};
            list->wait = [] { return std::string("Load a save first"); };
            catalog::AddBrowser(page, "Paint", list);
        }

        // Made-up lists in the shapes the mods have, since what a browser has decides how it's laid out.
        void Pages()
        {
            auto& crew = catalog::AddPage("Marines", "user");
            AddRoster(crew);
            AddTraining(crew);
            auto& travel = catalog::AddPage("Travel", "map-pin");
            AddPlaces(travel);
            AddSaves(travel);
            AddObjectives(travel);
            auto& weapons = catalog::AddPage("Weapons", "crosshair");
            AddArmory(weapons);
            AddGuns(weapons);
            auto& items = catalog::AddPage("Items", "backpack");
            AddStash(items);
            AddItems(items);
            auto& base = catalog::AddPage("Base", "home");
            AddJobs(base);
            AddPeople(base);
            AddResearch(base);
            auto& bike = catalog::AddPage("Bike", "bike");
            AddParts(bike);
            AddLocked(bike);
        }

        // Every shape in one layout, with nothing picked or with the third entry. `more` opens that entry's own list, which
        // only the controller layout has.
        void Shapes(bool layout, bool pick, bool more = false)
        {
            const auto& pages = catalog::Pages();
            for (size_t p = 0; p < pages.size(); ++p)
                for (size_t t = 0; t < pages[p].tabs.size(); ++t)
                {
                    Browser* browser = pages[p].tabs[t].browser;
                    if (!browser)
                        continue;
                    const auto& shown = browser->Shown();
                    browser->Select(pick && !shown.empty() ? shown[std::min<size_t>(2, shown.size() - 1)] : -1);
                    Menu(layout, true, static_cast<int>(p), static_cast<int>(t));
                    if (more)
                    {
                        Press(input::Action::Options);
                        Steps(30);
                    }
                    if (browser->art)
                        WaitForArt();
                    Shot(FileName(pages[p].name + " " + pages[p].tabs[t].name));
                }
        }

        // One tab with its third entry picked.
        void Show(bool layout, int page, int tab, const std::string& name)
        {
            Browser* browser = catalog::Pages()[static_cast<size_t>(page)].tabs[static_cast<size_t>(tab)].browser;
            const auto& shown = browser->Shown();
            browser->Select(shown[std::min<size_t>(2, shown.size() - 1)]);
            Menu(layout, true, page, tab);
            if (browser->art)
                WaitForArt();
            Shot(name);
        }

        // The shapes that ask the most of a layout, on screens that give it the least and the most.
        void Screens(bool layout)
        {
            struct Screen
            {
                int width;
                int height;
                float scale;
            };
            for (const auto& [width, height, scale] : {Screen{800, 600, 100}, {1280, 720, 100}, {1920, 1080, 140}, {3840, 2160, 100}})
            {
                Size(width, height);
                Scale(scale);
                const std::string screen = std::format("{}x{}-{}-", width, height, scale);
                Show(layout, 0, 0, screen + "roster");
                Show(layout, 0, 1, screen + "training");
                Show(layout, 3, 0, screen + "inventory");
            }
        }

        // The grid, with pictures and without.
        void Grids(bool layout)
        {
            for (const auto& page : catalog::Pages())
                for (const auto& tab : page.tabs)
                    if (tab.browser)
                        tab.browser->view->Pick(0);
            Shapes(layout, true);
        }

        // A spot on the page of the keyboard and mouse layout, from the page's corner, on a 1080p screen.
        ImVec2 On(float x, float y)
        {
            return ImVec2(394.0f + novus::NavRailWidth() + x, 288.0f + y);
        }

        void Type(const char* text)
        {
            ImGuiIO& io = ImGui::GetIO();
            io.AddInputCharactersUTF8(text);
            Steps(3);
            io.AddKeyEvent(ImGuiKey_Enter, true);
            Steps(2);
            io.AddKeyEvent(ImGuiKey_Enter, false);
            Steps(3);
        }

        bool JustRan(const Feature* row)
        {
            return row->SincePressed() < 5.0f;
        }

        Browser* Open(int page, int tab, int pick = -1)
        {
            Browser* browser = catalog::Pages()[static_cast<size_t>(page)].tabs[static_cast<size_t>(tab)].browser;
            const auto& shown = browser->Shown();
            browser->Select(pick < 0 ? -1 : shown[static_cast<size_t>(pick)]);
            mouse = Nowhere;
            Menu(true, true, page, tab);
            if (browser->art)
                WaitForArt();
            return browser;
        }

        // Works every part of the browser with the mouse and with the focus ring.
        void Use()
        {
            const auto row = [](const char* id) { return catalog::Find(id); };

            InFront();
            Browser* roster = Open(0, 0);
            ClickAt(On(191, 70));
            Check(roster->State() == 1 && roster->Shown().size() == 1, "a state's chip filters the list");
            ClickAt(On(32, 70));
            Check(roster->State() == -1 && roster->Shown().size() == 4, "All shows everyone again");
            ClickAt(On(580, 106));
            Check(roster->SortBy() == 2 && !roster->Descending(), "a press on XP sorts by it");
            ClickAt(On(580, 106));
            Check(roster->SortBy() == 2 && roster->Descending(), "another press turns the order around");
            Shot("sorted");
            ClickAt(On(60, 106));
            Check(roster->SortBy() == 0 && !roster->Descending(), "a press on Name sorts by name");
            ClickAt(On(169, 140));
            Check(roster->SelectedEntry() && roster->SelectedEntry()->name == "Duncan Torrance", "a press on a row picks it");
            mouse = On(882, 505);
            Steps(30);
            Shot("second-hovered");
            // The line under the actions stays about the one that's held, a greyed out one too.
            roster->Select(-1);
            ImGui::GetIO().AddMouseButtonEvent(0, true);
            Steps(30);
            Shot("second-held");
            ImGui::GetIO().AddMouseButtonEvent(0, false);
            Steps(3);
            roster->Select(roster->Shown()[0]);
            const ImVec2 main = On(882, 467);
            ClickAt(main);
            Steps(20);
            Check(!JustRan(roster->run), "a main button that asks first hasn't run yet");
            Press(input::Action::Back);
            ClickAt(On(652, 18));
            Check(roster->Grid(), "the grid button");
            // The grid has the same names over it, side by side.
            Steps(20);
            Shot("grid-head");
            ClickAt(On(30, 106));
            Check(roster->SortBy() == 0 && roster->Descending(), "a press on Name over the grid turns the order around");
            ClickAt(On(100, 106));
            Check(roster->SortBy() == 1 && !roster->Descending(), "a press on the next name over the grid sorts by that number");
            Shot("grid-sorted");
            roster->sort->Pick(0);
            ClickAt(On(687, 18));
            Check(!roster->Grid(), "the list button");
            ClickAt(On(882, 17));
            ImGui::GetIO().AddInputCharactersUTF8("ez");
            Steps(20);
            Check(roster->Shown().size() == 1, "typing in the search narrows the list");
            Shot("searched");
            ImGui::GetIO().AddInputCharactersUTF8("zz");
            Steps(20);
            Shot("searched-none");
            ClickAt(On(349, 389));
            Check(roster->Shown().size() == 4 && roster->search->ValueText().empty(), "Show Everything empties the search");
            Shot("searched-cleared");

            Browser* stash = Open(3, 0, 2);
            Check(stash->Count() == 1, "the amount starts at one");
            ClickAt(On(1009, 424));
            Check(stash->Count() == browse::Max, "Max is picked");
            Steps(20);
            Shot("amount-max");
            ClickAt(On(1009, 424));
            Check(stash->Count() == 1, "Max goes back to what it was");
            Drag(On(796, 424), On(860, 424));
            Check(stash->Count() > 1 && stash->Count() < 10, "the track sets the amount");
            ClickAt(On(952, 424));
            Steps(3);
            Shot("amount-typing");
            Type("7");
            Check(stash->Count() == 7, "an amount can be typed");
            ClickAt(On(952, 424));
            Steps(3);
            Type("500");
            Check(stash->Count() == 10, "an amount over the most is the most");
            ClickAt(On(804, 268));
            Steps(3);
            Shot("own-typing");
            Type("33");
            Check(typedCount == "33", "one of the entry's own fields takes what's typed");
            ClickAt(On(804, 344));
            Steps(20);
            Shot("asks-first");
            Check(!JustRan(row("b.stash.remove")), "one of the entry's own buttons asks first");
            Press(input::Action::Back);
            ClickAt(On(960, 268));
            Check(JustRan(row("b.stash.repair")), "one of the entry's own buttons runs");
            ClickAt(main);
            Check(JustRan(stash->run), "the main button runs");

            Browser* parts = Open(5, 0, 18);
            Shot("parts-own");
            const auto* flat = dynamic_cast<const Toggle*>(row("b.parts.flat"));
            ClickAt(On(804, 461));
            Check(flat->On(), "one of the entry's own switches turns on");
            Steps(30);
            Shot("parts-flat");
            Check(parts->SelectedEntry()->group == "Tires", "the tire is still picked");

            Browser* people = Open(4, 1, 2);
            Shot("mood");
            Check(people->runSecond->Blocked().empty(), "Set Mood can be used");

            Browser* armory = Open(2, 0, 1);
            Check(!armory->Locked().empty(), "the entry is locked");
            Shot("locked");
            ClickAt(main);
            Check(!JustRan(armory->run), "a locked entry's button doesn't run");

            Browser* places = Open(1, 0, 2);
            ClickAt(On(780 - 180, 70));
            Steps(20);
            Shot("more-chips");
            Check(places->Category() < 0, "opening the rest of the chips picks nothing");
            Press(input::Action::Back);

            // The ring goes over the same things in the order they're laid out.
            using enum input::Action;
            roster = Open(0, 0, 0);
            int step = 0;
            for (const auto action : {Down, Down, Right, Right, Down, Down, Left, Up, Up, Down})
            {
                Press(action);
                Shot(std::format("ring-{:02}", ++step));
                if (step == 2)
                    Check(roster->SelectedEntry()->name == "Ezekiel Smith", "the ring picks the row it's on");
                if (step == 7)
                    Check(roster->SelectedEntry()->name == "Ezekiel Smith", "the ring comes back from the pane to the same row");
            }
            roster->show->Pick(2);
            Steps(10);
            Press(Reset);
            Check(roster->State() < 0, "the reset key clears the filters");
            Check(roster->Shown().size() == 4, "everyone is in the list again");
            Press(Select);
            Shot("ring-asks");
            Check(!JustRan(roster->run), "Enter on a row asks first when the main button does");
            Press(Back);

            // A picked row that's scrolled away takes the ring too, and brings the list to it.
            stash = Open(3, 0, 25);
            Shot("away");
            Press(Down);
            Check(stash->Selected() == stash->Shown()[26], "the ring starts on the picked row");

            // The last row of a grid is rarely full, and what's next to it is the pane.
            roster->view->Pick(0);
            Open(0, 0, 3);
            for (const auto action : {Right, Left, Left})
                Press(action);
            Check(roster->Selected() == roster->Shown()[2], "the end of a short grid row leads to the pane and back");
            roster->view->Pick(1);

            // Left and Right step the amount, so the ring passes it by on its way from the list.
            Browser* add = Open(3, 1, 6);
            Press(Right);
            Press(Right);
            Check(add->Count() == 1, "Right from the list leaves the amount alone");
            Press(Left);
            Press(Down);
            Check(add->Selected() == add->Shown()[7], "Left from a button in the pane goes back to the list");

            // A field beside a button is next to it for the ring too.
            stash = Open(3, 0, 2);
            for (const auto action : {Right, Right, Left, Select})
                Press(action);
            Type("44");
            Check(typedCount == "44", "Left from a button takes the field beside it");

            // Only the list leads to a row that's scrolled away.
            stash = Open(3, 0, 0);
            mouse = On(300, 300);
            Steps(3);
            ImGui::GetIO().AddMouseWheelEvent(0.0f, -12.0f);
            Steps(40);
            ClickAt(On(35, 17));
            for (const auto action : {Up, Up, Down})
                Press(action);
            Check(stash->Selected() == stash->Shown()[0], "Up from the tabs doesn't go to a row that's scrolled away");

            // Every kind of cell takes the ring and its keys.
            stash = Open(3, 0, 2);
            step = 0;
            for (const auto action : {Down, Right, Up, Up, Left, Up, Right, Down, Down, Down, Right, Down, Down})
            {
                Press(action);
                Shot(std::format("cells-{:02}", ++step));
            }

            // The column names take the ring, since they're the list's only sort.
            roster = Open(0, 0, 0);
            step = 0;
            ClickAt(On(32, 70));
            for (const auto action : {Down, Down})
            {
                Press(action);
                Shot(std::format("names-{}", ++step));
            }
            Press(Select);
            Check(roster->SortBy() == 0 && roster->Descending(), "Enter on a column's name sorts");
            Shot("ring-names-sorted");

            // A sort runs through the whole list, and a third press goes back to the sections.
            stash = Open(3, 0);
            const auto ordered = [&](auto&& less) {
                return std::ranges::is_sorted(stash->Shown(), less, [&](int at) { return stash->Entries()[static_cast<size_t>(at)]; });
            };
            const auto fewest = [](const browse::Entry& a, const browse::Entry& b) { return a.values[0] < b.values[0]; };
            const auto most = [](const browse::Entry& a, const browse::Entry& b) { return a.values[0] > b.values[0]; };
            Check(stash->Grouped() && !ordered(fewest), "a list with groups starts in its sections");
            const ImVec2 numbers = On(648, 106);
            ClickAt(numbers);
            Check(!stash->Grouped() && stash->SortBy() == 1 && ordered(fewest), "a press on Count sorts every section as one list");
            ClickAt(numbers);
            Check(!stash->Grouped() && stash->Descending() && ordered(most), "another press turns the whole list around");
            ClickAt(numbers);
            Check(stash->Grouped(), "a third press goes back to the sections");
            ClickAt(On(60, 106));
            Check(!stash->Grouped() && stash->SortBy() == 0 &&
                      ordered([](const browse::Entry& a, const browse::Entry& b) { return a.name < b.name; }),
                "a press on Name sorts every section as one list");
            stash->sort->Reset();
            Check(stash->Grouped(), "a reset sort is by section");
            roster->sort->Reset();
            Check(roster->sort->Index() == 0 && roster->sort->Count() == 8, "a list with no groups has no section sort");
        }

        // Select mode, with the mouse, the ring and the controller.
        void Select()
        {
            InFront();
            took.clear();
            ImGuiIO& io = ImGui::GetIO();
            Browser* training = Open(0, 1, 0);
            Check(!Open(0, 0, 0)->selectSeveral, "a list whose actions take one has no Select");
            training = Open(0, 1, 0);
            Shot("off");
            ClickAt(On(590, 18));
            Check(training->Selecting(), "the Select switch turns it on");
            Check(!training->run->Blocked().empty(), "with nothing selected the action is locked");
            Steps(20);
            Shot("none");
            for (const float y : {140.0f, 188.0f, 236.0f})
                ClickAt(On(169, y));
            ClickAt(On(169, 188));
            Check(training->MarkCount() == 2 && !training->Marked(training->Shown()[1]), "presses select and one deselects");
            io.AddKeyEvent(ImGuiMod_Shift, true);
            ClickAt(On(169, 380));
            io.AddKeyEvent(ImGuiMod_Shift, false);
            Steps(20);
            Check(training->MarkCount() == 6, "Shift takes everything in between");
            Shot("some");
            training->search->Set("Drone");
            Steps(5);
            training->selectAll->Press();
            Check(training->MarkCount() == 7, "Select All adds what the search shows");
            training->ClearFilters();
            Steps(5);
            Check(!training->run->confirm.empty() && training->run->confirm != ForGood, "the question says how many");
            Check(training->runSecond->Blocked() == "Only works on one at a time", "an action for one is locked");
            ClickAt(On(882, 467));
            Steps(20);
            Shot("asks");
            Press(input::Action::Back);
            training->run->Press();
            game::Pump();
            Check(took.size() == 7, "it ran for each of them");
            Check(training->run->FlashText() == "3 done, 4 not. No room for it", "it says how that went");
            Steps(10);
            Shot("ran");
            training->SetSelecting(false);
            Check(training->run->confirm == ForGood && training->run->Blocked().empty(), "the action is back to the picked entry");

            io.AddKeyEvent(ImGuiMod_Ctrl, true);
            ClickAt(On(169, 236));
            io.AddKeyEvent(ImGuiMod_Ctrl, false);
            Check(training->Selecting() && training->MarkCount() == 2, "Ctrl starts it with the picked one and this one");
            Press(input::Action::Down);
            Press(input::Action::Select);
            Steps(10);
            Shot("ring");
            Check(training->MarkCount() != 2 && took.size() == 7, "Enter selects and runs nothing");
            training->SetSelecting(false);

            Browser* items = Open(3, 1, 0);
            items->view->Pick(0);
            items->SetSelecting(true);
            items->MarkShown();
            items->Mark(items->Shown()[2], false);
            Check(items->MarkCount() == 47 && !items->run->confirm.empty(), "a lot of them asks first");
            Steps(20);
            Shot("grid-all");
            Size(1280, 720);
            Steps(20);
            Shot("grid-small");
            Size(800, 600);
            Steps(20);
            Shot("grid-smallest");
            Size(1920, 1080);
            items->SetSelecting(false);

            using enum input::Action;
            for (Browser* browser : {training, items})
            {
                const bool grid = browser == items;
                const std::string name = grid ? "pad-grid" : "pad-list";
                Menu(false, true, grid ? 3 : 0, 1);
                Press(Options);
                Shot(name + "-more");
                browser->selectSeveral->Press();
                Press(Back);
                Press(Select);
                Press(Down);
                Press(Select);
                Check(browser->MarkCount() == 2, "A selects on a controller");
                Shot(name);
                Press(Options);
                Shot(name + "-actions");
                Press(Back);
                Check(browser->Selecting(), "closing the actions keeps the selection");
                Press(Back);
                Check(!browser->Selecting(), "B stops selecting");
            }
            items->view->Reset();
        }

        // Lists with groups, in their sections and then sorted as one, as rows and as pictures.
        void Sorted(bool layout)
        {
            for (const int view : {1, 0})
                for (const int sort : {-1, 0, 3})
                    for (const auto& [page, tab] : {std::pair{3, 0}, {4, 2}, {5, 0}})
                    {
                        Browser* browser = catalog::Pages()[static_cast<size_t>(page)].tabs[static_cast<size_t>(tab)].browser;
                        browser->view->Pick(view);
                        browser->sort->Pick(sort < 0 ? browser->sort->Count() - 1 : std::min(sort, browser->sort->Count() - 2));
                        Show(layout, page, tab, std::format("{}-{}-{}", view ? "list" : "grid", browser->Id().substr(2),
                            sort < 0 ? "sections" : sort == 0 ? "name" : "down"));
                    }
        }

        constexpr Scene scenes[] = {
            {"browser-use", &Pages, &Use},
            {"browser-select", &Pages, &Select},
            {"browser-desk", &Pages, [] { Shapes(true, true); }},
            {"browser-desk-open", &Pages, [] { Shapes(true, false); }},
            {"browser-pad", &Pages, [] { Shapes(false, true); }},
            {"browser-pad-more", &Pages, [] { Shapes(false, true, true); }},
            {"browser-desk-grid", &Pages, [] { Grids(true); }},
            {"browser-pad-grid", &Pages, [] { Grids(false); }},
            {"browser-desk-sorted", &Pages, [] { Sorted(true); }},
            {"browser-pad-sorted", &Pages, [] { Sorted(false); }},
            {"browser-desk-screens", &Pages, [] { Screens(true); }},
            {"browser-pad-screens", &Pages, [] { Screens(false); }},
        };
    }

    std::span<const Scene> BrowserScenes()
    {
        return scenes;
    }
}
