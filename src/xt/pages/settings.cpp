#include "xt/pages/settings.h"

#include <iterator>
#include <string>
#include <vector>

#include <windows.h>

#include <shellapi.h>

#include "xt/core/log.h"
#include "xt/core/paths.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/novus/anim.h"
#include "xt/render/hdr.h"
#include "xt/update.h"

namespace xt::pages
{
    namespace
    {
        constexpr const char* PageName = "Settings";
        constexpr const char* UpdateCheck = "settings.updates.check";

        // Like "the Player, Car and World pages".
        std::string PageList()
        {
            std::vector<std::string> names;
            for (const auto& page : catalog::Pages())
                if (page.name != PageName)
                    names.push_back(page.name);
            if (names.empty())
                return "the other pages";
            std::string text = "the " + names[0];
            for (size_t i = 1; i < names.size(); ++i)
                text += (i + 1 == names.size() ? " and " : ", ") + names[i];
            return text + (names.size() == 1 ? " page" : " pages");
        }
    }

    namespace
    {
        Readout* Fixed(std::string id, std::string label, std::string value)
        {
            auto* row = catalog::Make<Readout>(std::move(id), std::move(label), "", nullptr);
            row->Set(std::move(value));
            return row;
        }

        void Open(const std::wstring& target)
        {
            ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }

        void AddUpdates(catalog::Tab& about)
        {
            using namespace catalog;
            auto* check = Make<Toggle>(UpdateCheck, "Check for Updates", "Asks GitHub when the game starts", true);
            check->preference = true;
            check->changed = &CheckForUpdate;
            auto* get = Make<Button>("settings.updates.get", "Get the Update", "Opens the download page", [] {
                const std::string& url = update::Page();
                Open(std::wstring(url.begin(), url.end()));
            });
            get->link = "download";
            get->value = &update::Found;
            get->hidden = [] { return update::Found().empty(); };
            Add(about, "Updates", {check, get}).Look("refresh", "emerald");
        }

        void AddAbout(catalog::Page& page)
        {
            using namespace catalog;
            auto& about = AddTab(page, "About");
            Add(about, mod::Name(),
                {
                    Fixed("settings.about.version", "Version", mod::Version()),
                    Fixed("settings.about.author", "Made By", "XeTrinityz"),
                })
                .Look("info", "purple");
            if (!update::Page().empty())
                AddUpdates(about);

            auto* github = Make<Button>("settings.about.github", "GitHub", "My mods and their source",
                [] { Open(L"https://github.com/XeTrinityz"); });
            auto* nexus = Make<Button>("settings.about.nexus", "Nexus Mods", "Where my mods are posted",
                [] { Open(L"https://www.nexusmods.com/profile/XeTrinityz"); });
            auto* logs = Make<Button>("settings.about.logs", "Log Folder", "Opens it, for a bug report",
                [] { Open((paths::DataDir() / "logs").wstring()); });
            github->link = "terminal";
            nexus->link = "globe";
            logs->link = "folder";
            Add(about, "Links", {github, nexus, logs}).Look("link", "blue");

            Add(about, "Credits",
                {
                    Fixed("settings.about.fonts", "Fonts", "Manrope, Space Grotesk"),
                    Fixed("settings.about.libraries", "Libraries", "Dear ImGui, MinHook, toml++, JSON for C++"),
                })
                .Look("heart", "rose");
        }
    }

    catalog::Page& AddSettings()
    {
        using namespace catalog;
        auto& page = AddPage(PageName, "cog");
        auto& general = AddTab(page, "General");

        auto* layout = Make<Choice>("settings.menu.layout", "Layout", "Auto follows the device you used last",
            std::vector<std::string>{"Auto", "Keyboard & Mouse", "Controller"});
        layout->preference = true;
        layout->changed = [] { input::DeviceChanged(); };

        auto* scale = Make<Slider>("settings.menu.scale", "Menu Scale", "How big the menu is", 80.0f, 150.0f, 5.0f,
            100.0f, "%");
        scale->onRelease = true;
        auto* opacity = Make<Slider>("settings.menu.opacity", "Opacity", "How solid the menu is", 30.0f, 100.0f, 5.0f,
            100.0f, "%");
        auto* hdr = Make<Choice>("settings.menu.hdr", "HDR", "Auto follows the game",
            std::vector<std::string>{"Auto", "On", "Off"});
        // Only for a game whose picture can be HDR.
        hdr->hidden = [] { return !render::hdr::Possible(); };
        auto* white = Make<Slider>("settings.menu.hdrwhite", "HDR Brightness", "How bright the menu's white is", 80.0f,
            500.0f, 10.0f, 200.0f, " nits");
        white->hidden = [] { return !render::hdr::Active(); };
        auto* motion = Make<Toggle>("settings.menu.motion", "Animations", "Slides and fades in the menu", true);
        motion->changed = [motion] { novus::Anim::SetEnabled(motion->On()); };

        // [keys] toggle holds it, so the row itself isn't saved. settings::Load shows the saved key on it.
        auto* openKey = Make<Choice>("settings.menu.openkey", "Open Key", "The key that opens and closes the menu",
            std::vector<std::string>{"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F11", "F12"});
        openKey->saved = false;
        openKey->changed = [openKey] {
            if (!input::SetToggleKey(openKey->Selected()))
                log::Warn("keys: {} can't open the menu", openKey->Selected());
        };

        auto* side = Make<Choice>("settings.menu.side", "Menu Side", "Where the controller menu sits",
            std::vector<std::string>{"Left", "Right"});
        auto* prompts = Make<Choice>("settings.menu.prompts", "Button Prompts", "Which pad's buttons to show",
            std::vector<std::string>{"Auto", "Xbox", "PlayStation"});

        auto* padOpen = Make<Toggle>("settings.menu.padopen", "Open With Both Sticks",
            "Press both sticks in to open the menu", true);
        padOpen->preference = true;

        // Only the controller layout uses these, so the keyboard and mouse one doesn't show them.
        side->hidden = [] { return input::KeyboardLayout(); };
        prompts->hidden = [] { return input::KeyboardLayout(); };

        for (Feature* row : {static_cast<Feature*>(scale), static_cast<Feature*>(opacity), static_cast<Feature*>(hdr),
                 static_cast<Feature*>(white), static_cast<Feature*>(motion),
                 static_cast<Feature*>(openKey), static_cast<Feature*>(side), static_cast<Feature*>(prompts)})
            row->preference = true;

        // No row. The cursor key flips it, and it's saved so the menu opens the way it was left.
        Make<Toggle>("settings.menu.cursor", "Cursor Mode", "Use the mouse in the menu")->preference = true;
        // No row. Set once the welcome has been seen, so it only shows the first time.
        auto* welcomed = Make<Toggle>("settings.menu.welcomed", "Welcomed", "Whether the welcome has been seen");
        welcomed->preference = true;
        // The same for the toast that says there are hotkeys.
        Make<Toggle>("settings.menu.hotkeytold", "Hotkeys Told", "Whether the note about hotkeys has been seen")->preference = true;
        // No row either. What the welcome lists, the same rows as in Settings, so a choice made there is the setting.
        auto* done = Make<Button>("settings.menu.welcome.done", "Done", "Change any of it later in Settings",
            [welcomed] {
                if (!welcomed->On())
                    welcomed->Step(1);
            });
        done->preference = true;
        done->primary = true;
        auto* welcome = Make<Group>("settings.menu.welcome", "Welcome", "");
        welcome->preference = true;
        welcome->options = {layout, prompts, side, done};

        Add(general, "Menu", {layout, scale, opacity, hdr, white, motion, openKey}).Look("sliders", "blue");
        Add(general, "Controller", {side, prompts, padOpen}).Look("gamepad", "purple");
        AddAbout(page);
        return page;
    }

    void CheckForUpdate()
    {
        const auto check = dynamic_cast<const Toggle*>(catalog::Find(UpdateCheck));
        if (check && check->On())
            update::Check();
    }

    void AddReset(catalog::Tab& general)
    {
        using namespace catalog;
        auto* allOff = Make<Button>("settings.menu.alloff", "Turn Everything Off", "Turns off all but the settings", [] {
            for (const auto& feature : catalog::All())
                if (!feature->preference)
                    feature->Reset();
        });
        allOff->danger = true;
        allOff->confirm = "Turns off every option on " + PageList() + ". You'll have to turn each one back on yourself.";
        allOff->block = []() -> std::string {
            for (const auto& feature : catalog::All())
                if (!feature->preference && !feature->IsDefault())
                    return {};
            return "Nothing is on";
        };
        Add(general, "Reset", {allOff}).Look("power", "rose");
    }
}
