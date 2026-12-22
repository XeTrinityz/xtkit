#include "scene.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <format>
#include <string>
#include <thread>
#include <vector>

#include "stage.h"
#include "xt/features/catalog.h"
#include "xt/novus/anim.h"
#include "xt/novus/notify.h"
#include "xt/toast.h"

namespace offline
{
    using namespace stage;
    using namespace xt;

    namespace
    {
        // The checks point at these pages by pixel, so they're the toasts' own and not the sandbox's.
        // At 1080p.
        constexpr ImVec2 TitleBar{900, 246};
        constexpr ImVec2 Search{1350, 306};
        constexpr ImVec2 AmountSlider{1304, 449};
        constexpr ImVec2 KillButton{855, 604};
        // Off the menu and off the toasts.
        constexpr ImVec2 Clear{700, 1000};
        // At 720p.
        constexpr ImVec2 SmallGodToggle{616, 270};
        constexpr ImVec2 SmallKillButton{536, 425};
        constexpr ImVec2 SmallClear{700, 700};

        constexpr const char* LongResult = "Added 4 of 10 Scrap Metal. No room for the rest";
        constexpr const char* LongError = "The game wouldn't load the settings file because it is open in another "
                                          "program right now. Close it and try again.";

        Toggle* god;
        Slider* amount;
        Button *heal, *kill, *xp, *refill, *give, *way, *save;

        void Pages()
        {
            using namespace catalog;
            auto& player = AddPage("Player", "user");
            auto& basics = AddTab(player, "Basics");
            god = Make<Toggle>("p.god", "God Mode", "Nothing can hurt you.", true);
            heal = Make<Button>("p.heal", "Heal Now", "Fills your health.", [] {});
            kill = Make<Button>("p.kill", "Kill Nearby Enemies", "Everything close by.", [] {});
            Add(basics, "Health",
                {god, Make<Toggle>("p.regen", "Regeneration", "Health comes back faster."), heal, kill})
                .Look("heart", "rose");
            amount = Make<Slider>("p.amount", "Amount", "How much XP to add.", 100.0f, 5000.0f, 100.0f, 500.0f, " XP");
            xp = Make<Button>("p.xp", "Add XP", "As much as the amount says.", [] {});
            Add(basics, "Experience", {amount, xp}).Look("star", "amber");
            Add(basics, "Movement",
                {Make<Slider>("p.speed", "Run Speed", "How fast you run.", 50.0f, 300.0f, 10.0f, 140.0f, "%"),
                    Make<Slider>("p.jump", "Jump Height", "How high you jump.", 0.5f, 5.0f, 0.25f, 1.0f, " m"),
                    Make<Toggle>("p.stamina", "Infinite Stamina", "Never runs out.", true)})
                .Look("footsteps", "emerald");
            auto& items = AddTab(player, "Items");
            refill = Make<Button>("i.refill", "Refill Saddlebags", "Fills both sides.", [] {});
            give = Make<Button>("i.give", "Give", "Puts it in your inventory.", [] {});
            Add(items, "Bags", {refill, give}).Look("backpack", "blue");
            auto& quick = AddTab(AddPage("Teleport", "map-pin"), "Quick");
            way = Make<Button>("t.way", "Teleport to Waypoint", "The marker you set on the map.", [] {});
            save = Make<Button>("t.save", "Save This Place", "Keeps where you stand.", [] {});
            Add(quick, "Go To", {way, save}).Look("compass", "emerald");
            const std::pair<const char*, const char*> more[] = {
                {"World", "globe"}, {"Weapons", "crosshair"}, {"Vehicles", "car"}};
            for (const auto& [name, glyph] : more)
                Add(AddTab(AddPage(name, glyph), "All"), name,
                    {Make<Toggle>(std::format("x.{}", name), std::format("{} On", name), "Turns it on.")});
        }

        std::string Prefix(bool layout)
        {
            return layout ? "desk-" : "pad-";
        }

        // A row's next result only takes its last one's card a moment later, by the clock and not by frames.
        void Later(int frames)
        {
            Steps(frames);
            std::this_thread::sleep_for(std::chrono::milliseconds(130));
        }

        int Up()
        {
            return static_cast<int>(novus::Notify::Count());
        }

        // The window that takes the pointer for the toasts. Empty when there's none.
        ImRect Guard()
        {
            const ImGuiWindow* window = ImGui::FindWindowByName("##toasts");
            return window && window->WasActive ? window->Rect() : ImRect();
        }

        ImRect MenuWindow()
        {
            ImRect found;
            for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
                if (window->WasActive && !(window->Flags & ImGuiWindowFlags_ChildWindow) &&
                    window->Size.x > found.GetWidth())
                    found = window->Rect();
            return found;
        }

        bool Asking()
        {
            return ImGui::GetTopMostPopupModal() != nullptr;
        }

        void Away()
        {
            mouse = Clear;
            Steps(2);
        }

        // Frames until the last one has gone.
        int Life()
        {
            int frames = 0;
            while (Up() > 0 && frames < 4000)
            {
                Steps(1);
                ++frames;
            }
            return frames;
        }

        void Drain()
        {
            mouse = Nowhere;
            button = false;
            Steps(3);
            Life();
        }

        void Mixed(int count)
        {
            heal->Flash({});
            if (count > 1)
            {
                Steps(12);
                refill->Flash("Topped up 12.");
            }
            if (count > 2)
            {
                Steps(12);
                way->Flash("No marker set.", true);
            }
            if (count > 3)
            {
                Steps(12);
                give->Flash(LongResult, true);
            }
        }

        std::string Tall(int lines)
        {
            std::string text;
            for (int i = 0; i < lines; ++i)
                text += "The game wouldn't take it. ";
            return text;
        }

        void Look()
        {
            for (const bool layout : {true, false})
            {
                const std::string prefix = Prefix(layout);
                Menu(layout, true);
                Mixed(1);
                Steps(40);
                Shot(prefix + "1");
                Drain();
                Mixed(4);
                Steps(40);
                Shot(prefix + "4");
                Drain();
                heal->Flash({});
                Steps(20);
                heal->Flash({});
                Steps(20);
                heal->Flash({});
                Steps(4);
                Shot(prefix + "again-pulse");
                Steps(50);
                xp->Flash("Added 500 XP. Level 12.");
                Later(20);
                xp->Flash("Added 500 XP. Level 13.");
                Steps(20);
                toast::Error("A garage locker needs you in the garage");
                Steps(20);
                toast::Info("Saved to Slot 2.");
                Steps(50);
                Shot(prefix + "again");
                Drain();
                open = false;
                Steps(60);
                Mixed(4);
                Steps(40);
                Shot(prefix + "closed");
                Drain();
            }
        }

        void Screens()
        {
            struct Screen
            {
                const char* name;
                int width;
                int height;
                float dpi;
            };
            for (const Screen& screen : {Screen{"720p", 1280, 720, 1}, Screen{"1080p-125", 1920, 1080, 1.25f},
                     Screen{"1440p-150", 2560, 1440, 1.5f}, Screen{"wide", 3440, 1440, 1},
                     Screen{"4k", 3840, 2160, 1.5f}})
            {
                Size(screen.width, screen.height, screen.dpi);
                for (const bool layout : {true, false})
                {
                    Menu(layout, true);
                    Mixed(4);
                    Steps(40);
                    Shot(Prefix(layout) + screen.name);
                    Drain();
                }
            }
        }

        // One coming in, and the menu closing under them, a few frames apart.
        void Motion()
        {
            for (const bool layout : {true, false})
            {
                Menu(layout, true);
                Mixed(2);
                Steps(40);
                way->Flash("No marker set.", true);
                for (int i = 0; i < 8; ++i)
                {
                    Steps(2);
                    Shot(std::format("{}in{}", Prefix(layout), i));
                }
                Steps(40);
                open = false;
                for (int i = 0; i < 8; ++i)
                {
                    Steps(4);
                    Shot(std::format("{}close{}", Prefix(layout), i));
                }
                Drain();
            }
        }

        // One taking another's place where there's only room for one, and the menu closing and opening under it.
        void Swap()
        {
            for (const bool layout : {true, false})
            {
                Size(layout ? 1280 : 1024, layout ? 720 : 768);
                Scale(layout ? 100.0f : 150.0f);
                Menu(layout, true);
                refill->Flash("Topped up 12.");
                Steps(60);
                way->Flash("No marker set.", true);
                for (int i = 0; i < 6; ++i)
                {
                    Steps(1);
                    Shot(std::format("{}swap{}", Prefix(layout), i));
                }
                Steps(40);
                open = false;
                for (int i = 0; i < 4; ++i)
                {
                    Steps(5);
                    Shot(std::format("{}close{}", Prefix(layout), i));
                }
                open = true;
                for (int i = 0; i < 4; ++i)
                {
                    Steps(5);
                    Shot(std::format("{}open{}", Prefix(layout), i));
                }
                Drain();
            }
        }

        // Every kind at once.
        void Kinds()
        {
            for (const bool layout : {true, false})
            {
                Menu(layout, true);
                heal->Flash({});
                Steps(15);
                heal->Flash({});
                Steps(15);
                refill->Flash("Topped up 12.");
                Steps(15);
                way->Flash("No marker set.", true);
                Steps(15);
                toast::Error("Save This Place", "The game wouldn't take it.");
                Steps(15);
                toast::Info("Saved to Slot 2.");
                Steps(60);
                Shot(layout ? "desk" : "pad");
                Drain();
            }
        }

        void Rules()
        {
            for (const bool layout : {true, false})
            {
                const std::string in = layout ? "desk: " : "pad: ";
                Menu(layout, true);
                for (int i = 0; i < 10; ++i)
                {
                    heal->Flash({});
                    Steps(6);
                }
                Check(Up() == 1, in + "ten of the same result are one card");
                Drain();
                xp->Flash("Added 500 XP. Level 12.");
                Later(20);
                xp->Flash("Added 500 XP. Level 13.");
                Steps(20);
                Check(Up() == 1, in + "a row's next result takes the last one's card");
                way->Flash("No marker set.", true);
                Later(20);
                way->Flash({});
                Steps(60);
                Check(Up() == 2, in + "a success takes the card of the row's warning");
                Drain();
                give->Flash("Fixed 5 parts.");
                give->Flash("No room for the rest", true);
                Later(20);
                Check(Up() == 2, in + "one job with two things to say keeps both");
                give->Flash("Fixed 3 parts.");
                give->Flash("No room for the rest", true);
                Steps(60);
                Check(Up() == 2, in + "and the same job again reuses both");
                Drain();
                toast::Success("Saved");
                toast::Success("Loaded");
                toast::Success("Saved");
                Steps(10);
                Check(Up() == 2, in + "untitled notes only merge when they're the same");
                Drain();
                for (int i = 0; i < 9; ++i)
                {
                    toast::Info(std::format("Row {}", i), "Done");
                    Steps(3);
                }
                Steps(60);
                Check(Up() == 5, in + "never more than five at rest");
                Drain();

                heal->Flash({});
                const int quick = Life();
                toast::Success("Give", LongResult);
                const int slow = Life();
                toast::Warn("Give", LongResult);
                const int warning = Life();
                toast::Error("Give", LongResult);
                const int error = Life();
                Check(quick > 170 && quick < slow && slow < warning && warning < error && error < 1200,
                    in + std::format("longer text and worse news stay longer, {:.1f} {:.1f} {:.1f} {:.1f} s",
                             quick / 60.0, slow / 60.0, warning / 60.0, error / 60.0));
                novus::Anim::SetEnabled(false);
                heal->Flash({});
                Steps(1);
                Shot(Prefix(layout) + "no-animations");
                const int still = Life() + 1;
                Check(still > 170 && still < quick, in + "with Animations off it comes and goes at once");
                novus::Anim::SetEnabled(true);

                {
                    std::vector<std::jthread> threads;
                    for (int k = 0; k < 4; ++k)
                        threads.emplace_back([k](std::stop_token stop) {
                            for (int i = 0; !stop.stop_requested(); ++i)
                            {
                                toast::Info(std::format("Thread {}", k), std::format("Result {}", i % 7));
                                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                            }
                        });
                    Steps(400);
                }
                Steps(60);
                Check(Up() > 0 && Up() <= 5, in + "four threads posting at once");
                Drain();

                heal->Flash({});
                Steps(20);
                open = false;
                Steps(3);
                xp->Flash("Added 500 XP.");
                Steps(3);
                open = true;
                Steps(30);
                Check(Up() == 2, in + "they outlive the menu closing and opening");
                Drain();
            }
        }

        void Pointer()
        {
            Menu(true, true);
            heal->Flash({});
            Steps(20);
            Away();
            Steps(1);
            const ImRect menu = MenuWindow();
            ImRect box = Guard();
            Check(box.Min.y == menu.Min.y && box.Min.x > menu.Max.x, "lined up with the window's top, beside it");
            mouse = box.GetCenter();
            Steps(1500);
            Check(Up() == 1, "the pointer on it holds it, 25 s");
            Shot("hover");
            Away();
            Check(Life() > 60, "and it goes on where it was after that");
            heal->Flash({});
            refill->Flash("Topped up 12.");
            Steps(20);
            Away();
            box = Guard();
            mouse = ImVec2(box.GetCenter().x, box.Max.y - 20);
            Steps(1200);
            Check(Up() == 2, "one held holds the others");
            Shot("hover-two");
            Click();
            Steps(60);
            Check(Up() == 1, "a click sends that one away");
            Shot("hover-after");
            Drain();

            // Over the menu, where the click has to stop at the toast.
            Size(1280, 720);
            Menu(true, true);
            const bool before = god->On();
            ClickAt(SmallGodToggle);
            Check(god->On() != before, "the toggle takes a click with nothing over it");
            const bool now = god->On();
            mouse = SmallClear;
            Steps(3);
            toast::Error("Tall", Tall(24));
            Steps(60);
            Check(Guard().Contains(SmallGodToggle), "a toast covers the toggle");
            mouse = SmallGodToggle;
            Steps(6);
            Shot("over");
            Click();
            Check(god->On() == now, "a click on the toast leaves the toggle under it alone");
            Steps(60);
            Check(Up() == 0, "and sends the toast away");
            mouse = SmallClear;
            Steps(3);
            mouse = SmallGodToggle;
            Steps(6);
            Click();
            Check(god->On() != now, "the next click there is the toggle's again");
            Drain();

            Size(1920, 1080);
            Menu(true, true);
            refill->Flash("Topped up 12.");
            Steps(20);
            Away();
            box = Guard();
            mouse = AmountSlider;
            Steps(3);
            button = true;
            Steps(3);
            mouse = box.GetCenter();
            Steps(5);
            Check(amount->Value() == 5000.0f, "a slider dragged onto a toast keeps going");
            button = false;
            Steps(3);
            Check(Up() == 1, "and letting go there doesn't dismiss it");
            amount->SetValue(500);
            Drain();

            heal->Flash({});
            Steps(10);
            Check(Up() == 1 && Guard().GetWidth() == 0, "with the pointer off there's nothing to click");
            Drain();
            Menu(false, true);
            mouse = ImVec2(700, 60);
            heal->Flash({});
            Steps(10);
            Check(Up() == 1 && Guard().GetWidth() == 0, "none in the pad layout either");
            Drain();
        }

        // The window dragged about, and the pad's sheet on the right.
        void Sides()
        {
            const ImVec2 right(1100, 246);
            const ImVec2 low(700, 700);
            Menu(true, true);
            heal->Flash({});
            Steps(20);
            Away();
            Drag(TitleBar, right);
            Away();
            Steps(60);
            Check(Guard().Max.x < MenuWindow().Min.x && Guard().Min.y == MenuWindow().Min.y,
                "window dragged right, toasts go to its left");
            refill->Flash("Topped up 12.");
            Steps(40);
            Shot("drag-right");
            Drain();
            Drag(right, low);
            Away();
            Steps(60);
            for (Button* row : {refill, way, kill, give, save})
            {
                row->Flash(LongResult);
                Steps(10);
            }
            Steps(60);
            Check(Up() == 5 && Guard().Max.y <= 1064.5f, "a full stack beside a low window stays on the screen");
            Shot("drag-low");
            open = false;
            Steps(60);
            Shot("drag-closed");
            open = true;
            Steps(5);
            Drain();
            auto& side = dynamic_cast<Choice&>(*catalog::Find("settings.menu.side"));
            side.Pick(1);
            Menu(false, true);
            Mixed(3);
            Steps(40);
            Shot("pad-right");
            open = false;
            Steps(60);
            Shot("pad-right-closed");
            side.Pick(0);
            Drain();
        }

        // Typing in the search box and answering a dialog while they come up.
        void Typing()
        {
            ImGuiIO& io = ImGui::GetIO();
            Menu(true, true);
            ClickAt(Search);
            io.AddInputCharacter('g');
            Steps(3);
            const ImGuiID typing = ImGui::GetActiveID();
            Check(typing != 0 && io.WantTextInput, "the search box is being typed in");
            Away();
            heal->Flash({});
            Steps(30);
            Check(Up() == 1 && ImGui::GetActiveID() == typing, "a toast coming up doesn't take the typing away");
            io.AddInputCharacter('o');
            Steps(3);
            Shot("typing");
            ClickAt(Guard().GetCenter());
            Steps(60);
            Check(Up() == 0, "it still closes with a click");
            Drain();
            ClickAt(Search);
            io.AddKeyEvent(ImGuiMod_Ctrl, true);
            io.AddKeyEvent(ImGuiKey_A, true);
            Steps(2);
            io.AddKeyEvent(ImGuiKey_A, false);
            io.AddKeyEvent(ImGuiMod_Ctrl, false);
            Steps(2);
            io.AddKeyEvent(ImGuiKey_Delete, true);
            Steps(2);
            io.AddKeyEvent(ImGuiKey_Delete, false);
            Steps(2);
            ClickAt(Clear);
            Steps(20);

            kill->confirm = "Everything nearby dies.";
            ClickAt(KillButton);
            Steps(30);
            Check(Asking(), "the confirm dialog is open");
            way->Flash("No marker set.", true);
            Steps(30);
            Shot("dialog");
            ClickAt(Guard().GetCenter());
            Steps(30);
            Check(Asking(), "a click on a toast leaves the dialog open");
            kill->confirm.clear();
        }

        void Backlog()
        {
            Menu(true, true);
            for (int i = 0; i < 20000; ++i)
                toast::Info(std::format("Row {}", i), "Done");
            Steps(1);
            Check(Up() == 5, "a backlog of 20000 comes up as the last five");
            Shot("backlog");
            Drain();
            for (const bool layout : {true, false})
            {
                Menu(layout, true);
                toast::Error("Something Long",
                    "The game wouldn't load "
                    "C:\\Users\\Somebody\\AppData\\Local\\ThatSandboxMod\\settings-with-a-very-long-name-that-has-no-"
                    "spaces.toml because it is open in another program right now. Close it and try again.");
                toast::Warn(
                    "This is a note with no title that goes on for quite a while, so it has to wrap over a few lines.");
                toast::Success("A Row With A Really Long Name That Can't Fit On One Line At All", "Done");
                for (int i = 0; i < 12; ++i)
                    toast::Success("Refill Everything In The Whole Camp", "Topped up 12.");
                Steps(60);
                Shot(Prefix(layout) + "long");
                Drain();
            }
        }

        // Screens and scales with little room, full of long errors.
        void Small()
        {
            struct Screen
            {
                int width;
                int height;
                float scale;
            };
            for (const bool layout : {true, false})
                for (const Screen& screen : {Screen{800, 600, 100}, Screen{800, 600, 120}, Screen{1024, 768, 100},
                         Screen{1024, 768, 150}, Screen{1280, 720, 100}, Screen{1280, 720, 150}, Screen{1280, 800, 130},
                         Screen{1366, 768, 100}, Screen{1920, 1080, 130}, Screen{1920, 1080, 150}})
                {
                    const std::string name =
                        std::format("{}{}x{}-{:.0f}", Prefix(layout), screen.width, screen.height, screen.scale);
                    const auto onScreen = [&] {
                        return toasts.Min.x >= -1 && toasts.Min.y >= -1 &&
                               toasts.Max.x <= static_cast<float>(screen.width) + 1 &&
                               toasts.Max.y <= static_cast<float>(screen.height) + 1;
                    };
                    Size(screen.width, screen.height);
                    Scale(screen.scale);
                    Menu(layout, true);
                    for (int i = 0; i < 5; ++i)
                    {
                        toast::Error(std::format("Row {}", i), LongError);
                        Steps(10);
                    }
                    Steps(60);
                    Check(Up() >= 1 && onScreen(), name + ": the stack stays on the screen");
                    Shot(name);
                    open = false;
                    Steps(60);
                    Check(Up() >= 1 && onScreen(), name + ": and with the menu closed");
                    Shot(name + "-closed");
                    Drain();
                }
        }

        // Which corner they take with the menu closed.
        void Corner()
        {
            const auto onLeft = [] {
                return toasts.Min.x >= 0 && toasts.Min.x < 40;
            };
            const auto onRight = [] {
                return toasts.Max.x > 1850 && toasts.Max.x <= 1920;
            };
            desk = false;
            open = false;
            Steps(5);
            heal->Flash({});
            Steps(60);
            Check(onLeft(), "pad with the sheet on the left, never opened, has them on the left");
            Drain();
            desk = true;
            heal->Flash({});
            Steps(60);
            Check(onRight(), "keyboard and mouse, never opened, has them on the right");
            Drain();
            Menu(true, true);
            Menu(true, false);
            desk = false;
            Steps(10);
            heal->Flash({});
            Steps(60);
            Check(onLeft(), "pad after the window was used has them on the left");
            Drain();
            Menu(false, true);
            Menu(false, false);
            desk = true;
            Steps(10);
            heal->Flash({});
            Steps(60);
            Check(onRight(), "keyboard and mouse after the sheet was used has them on the right");
            Drain();
            auto& side = dynamic_cast<Choice&>(*catalog::Find("settings.menu.side"));
            side.Pick(1);
            desk = false;
            heal->Flash({});
            Steps(60);
            Check(onRight(), "pad with the sheet on the right has them on the right");
            side.Pick(0);
            Steps(60);
            Check(onLeft(), "and they follow the setting");
            Drain();

            // Closing the window after a drag.
            const ImVec2 right(1100, 246);
            const ImVec2 left(600, 246);
            Menu(true, true);
            Drag(TitleBar, right);
            heal->Flash({});
            Steps(60);
            open = false;
            Steps(90);
            Check(onLeft(), "from the left of the window to the left corner");
            open = true;
            Steps(5);
            Drain();
            Drag(right, left);
            heal->Flash({});
            Steps(60);
            open = false;
            Steps(90);
            Check(onRight(), "from the right of the window to the right corner");
            Drain();
        }

        // Results are told apart by when they were posted, whatever the frames did.
        void Late()
        {
            for (const bool layout : {true, false})
            {
                const std::string in = layout ? "desk: " : "pad: ";
                Menu(layout, true);
                give->Flash("Fixed 5 parts.");
                Steps(1);
                frameTime = 0.5f;
                give->Flash("No room for the rest", true);
                Steps(1);
                frameTime = 1.0f / 60.0f;
                Steps(10);
                Check(Up() == 2, in + "a job's two results both stay when a slow frame falls between them");
                Drain();
                give->Flash("Fixed 5 parts.");
                Later(0);
                give->Flash("No room for the rest", true);
                Steps(10);
                Check(Up() == 1, in + "two jobs with no frame between them leave the last result");
                Drain();
                for (int i = 0; i < 40; ++i)
                    heal->Flash({});
                Steps(2);
                Check(Up() == 1, in + "a burst of the same one is one card");
                Shot(Prefix(layout) + "burst");
                Drain();
            }
        }

        // Clicks and wheels on a toast that sits over the menu or a dialog.
        void Over()
        {
            Size(1280, 720);
            Menu(true, true);
            for (const int wait : {2, 4, 8, 12, 18})
            {
                const bool on = god->On();
                mouse = SmallClear;
                Steps(3);
                toast::Error("Tall", Tall(24));
                Steps(60);
                mouse = SmallGodToggle;
                Steps(6);
                Click();
                Steps(wait);
                Click();
                Steps(60);
                Check(god->On() == on && Up() == 0,
                    std::format("a second click {} frames later stops at the fading toast too", wait));
                Drain();
            }

            Size(1920, 1080);
            for (const float scale : {100.0f, 125.0f, 150.0f})
            {
                Scale(scale);
                Menu(true, true);
                Mixed(4);
                Away();
                Steps(60);
                Check(Guard().Min.y == MenuWindow().Min.y,
                    std::format("lined up with the window's top at {:.0f}%", scale));
                Check(Up() == (scale == 100.0f ? 4 : 1),
                    scale == 100.0f ? "all of them beside it" : "only the newest over it");
                Shot(std::format("scale-{:.0f}", scale));
                Drain();
            }
            Scale(100);

            Menu(true, true);
            mouse = ImVec2(1650, 250);
            Steps(5);
            heal->Flash({});
            Check(Life() < 300, "a pointer that rests where one comes up doesn't hold it");
            heal->Flash({});
            Steps(20);
            mouse.x += 2;
            Steps(900);
            Check(Up() == 1, "a move on it does");
            Drain();

            Size(1280, 720);
            Menu(true, true);
            kill->confirm = "Everything nearby dies.";
            ClickAt(SmallKillButton);
            Steps(30);
            Check(Asking(), "the confirm dialog is open");
            if (Asking())
            {
                const ImRect dialog = ImGui::GetTopMostPopupModal()->Rect();
                toast::Error("Tall", Tall(48));
                Steps(40);
                Shot("dialog");
                mouse = ImVec2(dialog.Min.x + dialog.GetWidth() * 0.28f, dialog.Max.y - 34);
                Steps(5);
                Check(toasts.Contains(mouse), "a toast covers its button");
                Click();
                Steps(40);
                Check(!Asking(), "the button still takes the click");
            }
            kill->confirm.clear();
            Drain();

            Size(1920, 1080);
            Menu(true, true);
            toast::Success("Refill Everything In The Whole Camp", "Topped up 12.");
            Steps(60);
            const float height = toasts.GetHeight();
            Shot("long-1");
            toast::Success("Refill Everything In The Whole Camp", "Topped up 12.");
            Steps(80);
            Shot("long-2");
            Check(std::abs(toasts.GetHeight() - height) < 1, "a long name wraps the same with a count");
            Drain();

            heal->Flash({});
            Steps(20);
            Away();
            mouse = Guard().GetCenter();
            Steps(5);
            for (int i = 0; i < 5; ++i)
            {
                ImGui::GetIO().AddMouseWheelEvent(0, -1);
                Steps(3);
            }
            const ImGuiWindow* guard = ImGui::FindWindowByName("##toasts");
            Check(guard && guard->Scroll.y == 0, "the wheel over one scrolls nothing");
            Drain();

            // One leaving from the middle, frame by frame.
            Mixed(4);
            Steps(60);
            Away();
            mouse = ImVec2(Guard().GetCenter().x, Guard().Min.y + 98);
            Steps(10);
            Click();
            for (int i = 0; i < 6; ++i)
            {
                Shot(std::format("leave{}", i));
                Steps(1);
            }
            Steps(30);
            Check(Up() == 3, "a click on one in the middle only sends that one away");
            Drain();
        }

        constexpr Scene scenes[] = {
            {"toast-look", &Pages, &Look},
            {"toast-kinds", &Pages, &Kinds},
            {"toast-screens", &Pages, &Screens},
            {"toast-motion", &Pages, &Motion},
            {"toast-swap", &Pages, &Swap},
            {"toast-rules", &Pages, &Rules},
            {"toast-pointer", &Pages, &Pointer},
            {"toast-over", &Pages, &Over},
            {"toast-sides", &Pages, &Sides},
            {"toast-corner", &Pages, &Corner},
            {"toast-typing", &Pages, &Typing},
            {"toast-backlog", &Pages, &Backlog},
            {"toast-small", &Pages, &Small},
            {"toast-late", &Pages, &Late},
        };
    }

    std::span<const Scene> ToastScenes()
    {
        return scenes;
    }
}
