#include "scene.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <string>

#include "pages.h"
#include "stage.h"
#include "xt/core/tomlfile.h"
#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/features/hotkeys.h"
#include "xt/features/settings.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/novus/legend.h"
#include "xt/novus/notify.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"
#include "xt/render/render.h"

// Putting hotkeys on rows and pressing them, with real key messages to the real window procedure, on a window that's
// never shown. What the game gets of each key is counted by the window's own procedure.
namespace offline
{
    using stage::Answer;
    using stage::Check;
    using stage::Steps;

    namespace
    {
        HWND window = nullptr;
        ULONGLONG clock = 1000000;
        int reached = 0;

        ULONGLONG WINAPI Clock()
        {
            return clock;
        }

        bool alt = false;

        SHORT WINAPI OnlyAlt(int key)
        {
            return alt && key == VK_MENU ? static_cast<SHORT>(0x8000) : 0;
        }

        LRESULT CALLBACK Proc(HWND target, UINT message, WPARAM wParam, LPARAM lParam)
        {
            if (message == WM_KEYDOWN && wParam != VK_SHIFT && wParam != VK_CONTROL)
                ++reached;
            return DefWindowProcW(target, message, wParam, lParam);
        }

        void Key(UINT key, bool down)
        {
            const LPARAM param = 1 | (static_cast<LPARAM>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16) | (down ? 0 : 3LL << 30);
            SendMessageW(window, down ? WM_KEYDOWN : WM_KEYUP, key, param);
        }

        // The whole press, and the frame that acts on it. True when the game got none of it.
        bool Tap(UINT key, bool shift = false, bool ctrl = false)
        {
            reached = 0;
            if (ctrl)
                Key(VK_CONTROL, true);
            if (shift)
                Key(VK_SHIFT, true);
            Key(key, true);
            Key(key, false);
            if (shift)
                Key(VK_SHIFT, false);
            if (ctrl)
                Key(VK_CONTROL, false);
            clock += 200;
            for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);)
                DispatchMessageW(&message);
            xt::hotkeys::Frame();
            stage::open = xt::input::MenuOpen();
            Steps(3);
            return reached == 0;
        }

        ImVec2 At(float x, float y)
        {
            const ImGuiWindow* menu = ImGui::FindWindowByName(xt::mod::Name().c_str());
            return ImVec2(menu->Pos.x + xt::novus::Px(x), menu->Pos.y + xt::novus::Px(y));
        }

        void Over(float x, float y)
        {
            stage::mouse = At(x, y);
            Steps(40);
        }

        // A press as Windows sends it with Alt held.
        void AltTap(UINT key)
        {
            alt = true;
            const LPARAM param = 1 | (static_cast<LPARAM>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16) | (1 << 29);
            SendMessageW(window, WM_SYSKEYDOWN, key, param);
            SendMessageW(window, WM_SYSKEYUP, key, param | (3LL << 30));
            alt = false;
            clock += 200;
            Steps(3);
        }

        std::string Says()
        {
            std::string says;
            for (const auto& prompt : xt::novus::legend::Shown())
                says += prompt.label + ".";
            return says;
        }

        std::string KeysOn(const char* id)
        {
            std::string text;
            for (const auto& key : xt::hotkeys::KeysOf(*xt::catalog::Find(id)))
                text += (text.empty() ? "" : "+") + key;
            return text;
        }

        void Has(const char* id, const std::string& wanted)
        {
            const std::string keys = KeysOn(id);
            Check(keys == wanted, std::string(id) + " has \"" + wanted + "\", not \"" + keys + "\"");
        }

        void Play()
        {
            WNDCLASSW type{};
            type.lpfnWndProc = &Proc;
            type.hInstance = GetModuleHandleW(nullptr);
            type.lpszClassName = L"xthotkeys";
            RegisterClassW(&type);
            window = CreateWindowExW(WS_EX_NOACTIVATE, type.lpszClassName, L"", WS_POPUP, 0, 0, 1920, 1080, nullptr, nullptr,
                type.hInstance, nullptr);
            stage::InFront();
            Answer(stage::Exported(L"user32.dll", "SetCursorPos"), +[](int, int) -> BOOL { return TRUE; });
            Answer(stage::Exported(L"user32.dll", "ClipCursor"), +[](const RECT*) -> BOOL { return TRUE; });
            Answer(stage::Exported(L"user32.dll", "GetAsyncKeyState"), &OnlyAlt);
            Answer(stage::Exported(L"kernel32.dll", "GetTickCount64"), &Clock);
            Answer(reinterpret_cast<void*>(&xt::render::Drawing), +[]() -> bool { return true; });
            xt::catalog::Find("settings.menu.padopen")->Load(xt::Stored{false});
            Check(xt::input::Init(window), "the kit took the window");
            xt::input::SetCursorKey("MOUSE3");
            dynamic_cast<xt::Choice&>(*xt::catalog::Find("settings.menu.layout")).Pick(1);

            const char* const God = "player.basics.god";
            const char* const Regen = "player.basics.regen";
            const char* const Speed = "player.basics.speed";
            auto* god = dynamic_cast<xt::Toggle*>(xt::catalog::Find(God));
            auto* regen = dynamic_cast<xt::Toggle*>(xt::catalog::Find(Regen));
            auto* speed = dynamic_cast<xt::Slider*>(xt::catalog::Find(Speed));

            Check(!Tap('B') && !Tap(VK_F2), "with nothing set up the game gets every key");
            Check(Tap(VK_F1) && xt::input::MenuOpen(), "the open key opens the menu");
            stage::Menu(true, true, 0, 0);
            Check(!Tap('B'), "B is the game's with the pointer on no row");

            Over(230, 229);
            Check(Tap('B'), "B over a row is the menu's");
            Steps(30);
            stage::Shot("waiting");
            Check(Says() == "Cancel.", "the title bar says how to get out of it, not " + Says());
            Check(!god->On(), "asking for a key changes nothing");
            Key(VK_CONTROL, true);
            Key(VK_SHIFT, true);
            clock += 9000;
            Steps(30);
            stage::Shot("held");
            Key(VK_SHIFT, false);
            Key(VK_CONTROL, false);
            AltTap(VK_F2);
            Has(God, "");
            Check(Tap(VK_F1) && xt::input::MenuOpen(), "the open key by itself doesn't close the menu on a row that waits");
            Has(God, "");
            Steps(30);
            stage::Shot("refused");
            Check(Tap(VK_F2, true), "the key that's picked isn't the game's, and the refused ones left the row waiting");
            Has(God, "Shift+F2");
            Check(!god->On(), "and picking it doesn't run the row");
            stage::Shot("bound");

            Over(230, 307);
            Tap('B');
            Tap(VK_F2);
            Has(Regen, "F2");
            Over(760, 229);
            Tap('B');
            Tap('G', true, true);
            Has(Speed, "Ctrl+Shift+G");
            speed->SetValue(180);
            Steps(40);
            stage::Shot("three");

            Tap('B');
            Steps(30);
            Check(Says() == "Clear.Cancel.", "a row with a hotkey can clear it, not " + Says());
            Tap(VK_ESCAPE);
            Has(Speed, "Ctrl+Shift+G");
            Tap('B');
            clock += 9000;
            Steps(3);
            Check(!Tap(VK_F6), "the waiting ends by itself");
            Has(Speed, "Ctrl+Shift+G");
            Tap('B');
            Tap(VK_TAB);
            Has(Speed, "Ctrl+Shift+G");
            Check(Tap(VK_F5), "a key that can't be one leaves the row waiting for another");
            Has(Speed, "F5");
            Tap('B');
            stage::ClickAt(At(600, 24));
            Check(!Tap(VK_F6), "a click stops the waiting");
            Has(Speed, "F5");

            Tap(VK_F1);
            Check(!xt::input::MenuOpen(), "the menu is closed");
            Check(Tap(VK_F2, true) && god->On() && !regen->On(), "Shift+F2 runs its own row and not the one on F2");
            Check(Tap(VK_F2) && regen->On() && god->On(), "F2 runs its own");
            Check(Tap(VK_F2, false, true) && !regen->On(), "F2 works with Ctrl held, since nothing is on Ctrl+F2");
            Steps(30);
            stage::Shot("closed");
            Check(Tap(VK_F5) && speed->IsDefault(), "a slider's goes to the default");
            Check(Tap(VK_F5) && speed->Value() == 180, "and back to the value it had");
            Check(!Tap('B') && !Tap(VK_F6), "the game gets every other key");
            Key(VK_F2, true);
            for (int i = 0; i < 5; ++i)
                SendMessageW(window, WM_KEYDOWN, VK_F2, 1 | (1LL << 30));
            Key(VK_F2, false);
            clock += 200;
            xt::hotkeys::Frame();
            Check(regen->On(), "a held key runs it once");
            const std::string block = "Load a save first";
            regen->block = [&block] { return block; };
            Tap(VK_F2);
            Check(regen->On(), "a locked row stays as it is");
            regen->block = nullptr;

            // One that asks first takes a second press.
            int ran = 0;
            auto* wipe = xt::catalog::Make<xt::Button>("test.hotkeys.wipe", "Wipe", "", [&ran] { ++ran; });
            wipe->confirm = "Everything goes";
            Check(xt::hotkeys::Bind(*wipe, {VK_F7}), "a button can have one");
            Tap(VK_F7);
            Check(ran == 0, "a button that asks doesn't run on the first press");
            Tap(VK_F7);
            Check(ran == 1, "and does on the second");
            Tap(VK_F7);
            clock += 12000;
            Tap(VK_F7);
            Check(ran == 1, "but not on one that comes too late");
            Steps(30);
            stage::Shot("asks");

            xt::hotkeys::Bind(*god, {VK_F2});
            Has(Regen, "");
            Check(!xt::hotkeys::Bind(*regen, {VK_F1}), "the open key can't be one by itself");
            Check(xt::hotkeys::Bind(*regen, {VK_F1, false, true}), "with Shift it can");
            Tap(VK_F1, true);
            Check(!xt::input::MenuOpen() && !regen->On(), "and then it doesn't open the menu");
            Check(!xt::hotkeys::Allowed(*xt::catalog::Find("settings.menu.openkey")), "the Open Key row can't have one");

            // Through the file, in the renderer's own folder.
            xt::settings::SaveNow();
            xt::hotkeys::Restore({});
            Has(God, "");
            xt::settings::Load();
            std::error_code ignored;
            std::filesystem::remove(xt::tomlfile::Path("settings"), ignored);
            Has(God, "F2");
            Has(Regen, "Shift+F1");
            Check(std::ranges::any_of(xt::hotkeys::All(), [&](const auto& each) { return each.id == Speed && each.value == 180.0f; }),
                "a slider's value is saved with its key");
            Check(xt::hotkeys::Matches(*god, "f2") && xt::hotkeys::Matches(*god, "hotkey") && !xt::hotkeys::Matches(*speed, "f2") &&
                      xt::hotkeys::Matches(*regen, "shift + f1"),
                "a search finds a row by its hotkey");

            Tap(VK_F1);
            stage::Menu(true, true, 0, 0);
            Over(230, 229);
            Tap('B');
            Tap(VK_BACK);
            Has(God, "");

            // The faint keycap and the ones a row has take a click, which doesn't press the row.
            const auto press = [&](ImVec2 cap, const char* shot, UINT key) {
                stage::mouse = cap;
                Steps(20);
                Check(Says() == "Set hotkey.", "the title bar says what a click on it does, not " + Says());
                stage::Shot(shot);
                stage::ClickAt(cap);
                Tap(key);
            };
            const bool was = god->On();
            Over(230, 229);
            stage::Shot("faint");
            press(At(241, 216), "faint-pointed", VK_F8);
            Has(God, "F8");
            press(At(241, 216), "bound-pointed", VK_F9);
            Has(God, "F9");
            Check(god->On() == was, "a click on a switch's keycap leaves the switch");
            const float before = speed->Value();
            Over(760, 229);
            press(At(771, 216), "slider-pointed", VK_F11);
            Has(Speed, "F11");
            Check(speed->Value() == before, "or on a slider's");
            Over(230, 229);
            stage::ClickAt(At(241, 216));
            stage::ClickAt(At(241, 216));
            Check(!Tap(VK_F6), "a second click on it stops the waiting");
            Has(God, "F9");

            // The locked row's reason is a tooltip on the row and not on its keycap.
            Over(230, 385);
            stage::Shot("locked-row");
            stage::mouse = At(246, 372);
            Steps(60);
            stage::Shot("locked-keycap");

            xt::hotkeys::Bind(*speed, {VK_F5});
            Check(xt::input::SetToggleKey("F5"), "the open key can move onto a hotkey");
            Has(Speed, "");

            // Text sizes and names that leave no room.
            xt::hotkeys::Bind(*god, {VK_NUMPAD5, true, true});
            xt::hotkeys::Bind(*speed, {VK_NEXT, true, true});
            const auto& pages = xt::catalog::Pages();
            UINT next = VK_F6;
            for (const auto& section : pages[0].tabs[1].sections)
                for (xt::Feature* row : section.rows)
                    xt::hotkeys::Bind(*row, {next++, true, dynamic_cast<xt::Choice*>(row) != nullptr});
            xt::hotkeys::Bind(*xt::catalog::Find("player.basics.locked"), {VK_F6, true});
            stage::Shot("long");
            dynamic_cast<xt::Button*>(xt::catalog::Find("player.more.heal"))->primary = true;
            stage::Menu(true, true, 0, 1);
            stage::Shot("more");
            auto* heal = dynamic_cast<xt::Button*>(xt::catalog::Find("player.more.heal"));
            xt::hotkeys::Clear(*heal);
            Over(700, 213);
            stage::Shot("button-faint");
            press(At(871, 213), "button-pointed", VK_F8);
            Has("player.more.heal", "F8");
            Over(760, 255);
            Check(Says() == "Run.Hotkey.", "the button pointed at next says its own, not " + Says());
            Check(heal->SincePressed() > 1.0f, "a click on a button's keycap doesn't run it");
            Over(700, 213);
            Tap('B');
            Steps(18);
            stage::Shot("button-waiting");
            Tap(VK_ESCAPE);
            stage::Size(800, 600);
            stage::Menu(true, true, 0, 0);
            stage::Shot("narrow");

            // The note for a player who had the mod before, and the welcome that says the same.
            auto* told = dynamic_cast<xt::Toggle*>(xt::catalog::Find("settings.menu.hotkeytold"));
            auto* welcomed = dynamic_cast<xt::Toggle*>(xt::catalog::Find("settings.menu.welcomed"));
            told->Load(xt::Stored{false});
            Steps(30);
            Check(told->On(), "the note about hotkeys comes once");
            stage::Shot("told");
            Steps(600);
            told->Load(xt::Stored{false});
            welcomed->Load(xt::Stored{false});
            Steps(60);
            Check(!told->On() && !xt::novus::Notify::Count(), "and not with the welcome up");
            stage::Shot("welcome");
            xt::input::Shutdown();
            DestroyWindow(window);
        }

        constexpr Scene scenes[] = {
            {"hotkeys", [] { sandbox::pages::Add(240); }, &Play},
        };
    }

    std::span<const Scene> HotkeyScenes()
    {
        return scenes;
    }
}
