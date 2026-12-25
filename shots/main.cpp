// Draws a mod's own pages to transparent pictures from a plan, with no game and no window. Built by xtkit_shots.
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>
#include <nlohmann/json.hpp>

#include "picture.h"
#include "stage.h"
#include "xt/core/paths.h"
#include "xt/entry.h"
#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/features/settings.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/novus/look.h"
#include "xt/novus/pad.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"
#include "xt/pages/settings.h"
#include "xt/update.h"

// Last, since it makes `small` a macro and the theme has a token called that.
#include <objbase.h>

xt::Setup xt_ShotSetup();

namespace
{
    using nlohmann::json;
    using offline::Picture;
    namespace fs = std::filesystem;
    namespace stage = offline::stage;

    struct Bad : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    fs::path Path(const std::string& text)
    {
        return fs::path(std::u8string(text.begin(), text.end()));
    }

    json Load(const fs::path& file)
    {
        std::ifstream in(file, std::ios::binary);
        if (!in)
            throw Bad("can't read " + xt::paths::Text(file));
        return json::parse(in);
    }

    // The settings the pictures show. Read from the program's own folder, so the plan's file is copied there and never
    // written to.
    void Settings(const fs::path& file)
    {
        const fs::path own = xt::paths::DataDir() / "settings.toml";
        std::error_code error;
        fs::remove(own, error);
        if (!file.empty() && !fs::copy_file(file, own, error))
            throw Bad("can't read " + xt::paths::Text(file));
        xt::settings::Load();
    }

    // What dev/remote.py saved from a running game, or a sample written by hand. Only a key and a name are needed.
    void Fill(const json& lists)
    {
        for (const auto& [id, entries] : lists.items())
        {
            const auto browser = dynamic_cast<xt::Browser*>(xt::catalog::Find(id));
            if (!browser)
                throw Bad("the data has a list for " + id + ", which the mod doesn't have");
            std::vector<xt::browse::Entry> list;
            for (const json& from : entries)
            {
                xt::browse::Entry entry;
                entry.key = from.at("key");
                entry.name = from.at("name");
                entry.detail = from.value("detail", "");
                entry.about = from.value("about", "");
                entry.tags = from.value("tags", "");
                entry.category = from.value("category", 0);
                entry.values = from.value("values", entry.values);
                entry.symbol = from.value("symbol", "");
                entry.group = from.value("group", "");
                entry.state = from.value("state", -1);
                entry.tone = from.value("tone", "");
                list.push_back(std::move(entry));
            }
            // The art comes out of the game's files.
            browser->art = nullptr;
            browser->Set(std::move(list));
        }
    }

    void Show(const std::string& pageName, const std::string& tabName)
    {
        const auto& pages = xt::catalog::Pages();
        const auto page = std::ranges::find(pages, pageName, &xt::catalog::Page::name);
        if (page == pages.end())
            throw Bad("there's no page '" + pageName + "'");
        const auto tab = tabName.empty() ? page->tabs.begin() : std::ranges::find(page->tabs, tabName, &xt::catalog::Tab::name);
        if (tab == page->tabs.end())
            throw Bad("'" + pageName + "' has no tab '" + tabName + "'");
        const int first = static_cast<int>(page - pages.begin());
        const int second = static_cast<int>(tab - page->tabs.begin());
        stage::Menu(stage::desk, true, first, second);
    }

    void Select(const std::string& page, const std::string& tab, const std::string& name)
    {
        for (const auto& each : xt::catalog::Pages())
            for (const auto& inside : each.tabs)
            {
                if (!inside.browser || each.name != page || (!tab.empty() && inside.name != tab))
                    continue;
                const auto& entries = inside.browser->Entries();
                const auto at = std::ranges::find(entries, name, &xt::browse::Entry::name);
                if (at == entries.end())
                    throw Bad(inside.browser->Id() + " has no entry '" + name + "'");
                inside.browser->Select(static_cast<int>(at - entries.begin()));
                return;
            }
        throw Bad("'" + page + "' has no list to pick '" + name + "' from");
    }

    // Made-up entries for every list, a few in each of its categories and states.
    void FillSamples()
    {
        for (const auto& row : xt::catalog::All())
        {
            const auto browser = dynamic_cast<xt::Browser*>(row.get());
            if (!browser)
                continue;
            const int categories = std::max(static_cast<int>(browser->categories.size()), 1);
            const int states = static_cast<int>(browser->states.size());
            std::vector<xt::browse::Entry> list;
            for (int i = 0; i < 24; ++i)
            {
                xt::browse::Entry entry;
                entry.key = static_cast<uint64_t>(i) + 1;
                entry.name = "Sample " + std::to_string(i + 1);
                entry.detail = "One line about it";
                entry.about = "Fact: Its value\nA longer line about this entry that goes on for long enough to wrap.";
                entry.category = i % categories;
                entry.state = states ? i % states : -1;
                // Small, since a mod's column can look its text up by the number.
                entry.values.fill(static_cast<float>(i % 3));
                list.push_back(std::move(entry));
            }
            browser->art = nullptr;
            browser->Set(std::move(list));
        }
    }

    // Every tab of every page in both layouts, with the first entry of a list picked.
    json EveryShot()
    {
        json shots = json::array();
        for (const auto& page : xt::catalog::Pages())
            for (const auto& tab : page.tabs)
                for (const char* layout : {"keyboard", "controller"})
                {
                    std::string file = page.name + "-" + tab.name + "-" + layout;
                    std::ranges::replace_if(file, [](char c) { return std::string_view("<>:\"/\\|?* ").find(c) != std::string_view::npos; }, '-');
                    json shot = {{"file", file}, {"layout", layout}, {"page", page.name}, {"tab", tab.name}};
                    if (tab.browser)
                        shot["select"] = "Sample 1";
                    shots.push_back(std::move(shot));
                }
        return shots;
    }

    Picture Crop(const Picture& from, int left, int top, int width, int height)
    {
        Picture to = offline::Clear(width, height);
        for (int y = 0; y < height; ++y)
        {
            const size_t row = static_cast<size_t>(y + top) * from.width + left;
            std::copy_n(from.pixels.begin() + static_cast<std::ptrdiff_t>(row * 3), width * 3,
                to.pixels.begin() + static_cast<std::ptrdiff_t>(y) * width * 3);
            std::copy_n(from.alpha.begin() + static_cast<std::ptrdiff_t>(row), width,
                to.alpha.begin() + static_cast<std::ptrdiff_t>(y) * width);
        }
        return to;
    }

    // Only the menu's own window: cropped to where it's solid, with its corners cut again without the soft shadow that
    // shows through them.
    Picture Trim(const Picture& picture)
    {
        const auto solid = [&](int x, int y) { return picture.alpha[static_cast<size_t>(y) * picture.width + x] >= 0.99f; };
        std::vector<int> rows(static_cast<size_t>(picture.height));
        std::vector<int> columns(static_cast<size_t>(picture.width));
        for (int y = 0; y < picture.height; ++y)
            for (int x = 0; x < picture.width; ++x)
                if (solid(x, y))
                {
                    ++rows[static_cast<size_t>(y)];
                    ++columns[static_cast<size_t>(x)];
                }
        // Half of the longest solid line, so a corner's curve or something small outside doesn't count as the edge.
        const auto edges = [](const std::vector<int>& lines) {
            const int half = *std::ranges::max_element(lines) / 2;
            const auto is = [half](int count) { return count > half; };
            const auto first = std::ranges::find_if(lines, is);
            const auto last = std::find_if(lines.rbegin(), lines.rend(), is);
            return std::pair{static_cast<int>(first - lines.begin()), static_cast<int>(lines.rend() - last)};
        };
        const auto [top, bottom] = edges(rows);
        const auto [left, right] = edges(columns);
        if (right <= left || bottom <= top)
            throw Bad("the menu isn't solid anywhere, so there's nothing to cut out");
        int bare = 0;
        while (left + bare < right && !solid(left + bare, top))
            ++bare;
        // In the middle of the first row a corner of radius r has already come in to r - sqrt(r).
        const float root = (1 + std::sqrt(1 + 4 * static_cast<float>(bare))) / 2;
        const float round = root * root;

        Picture cut = Crop(picture, left, top, right - left, bottom - top);
        for (int y = 0; y < cut.height; ++y)
            for (int x = 0; x < cut.width; ++x)
            {
                const float fromSide = static_cast<float>(std::min(x, cut.width - 1 - x)) + 0.5f;
                const float fromTop = static_cast<float>(std::min(y, cut.height - 1 - y)) + 0.5f;
                float cover = 1;
                if (fromSide < round && fromTop < round)
                    cover = std::clamp(round - std::hypot(round - fromSide, round - fromTop) + 0.5f, 0.0f, 1.0f);
                const size_t at = static_cast<size_t>(y) * cut.width + x;
                const float was = cut.alpha[at];
                for (size_t n = 0; n < 3; ++n)
                    cut.pixels[at * 3 + n] *= was > 0 ? cover / was : 0;
                cut.alpha[at] = cover;
            }
        return cut;
    }

    void Take(const json& shot, const fs::path& out)
    {
        const std::string file = shot.at("file");
        const std::string layout = shot.at("layout");
        if (layout != "keyboard" && layout != "controller")
            throw Bad(file + ": a layout is keyboard or controller");
        const std::string prompts = shot.value("prompts", "xbox");
        using xt::input::Device;
        const std::map<std::string, Device> devices = {
            {"keyboard", Device::Keyboard}, {"xbox", Device::Xbox}, {"playstation", Device::PlayStation}};
        if (!devices.contains(prompts))
            throw Bad(file + ": prompts are keyboard, xbox or playstation");
        stage::pad = devices.at(prompts);
        stage::desk = layout == "keyboard";
        stage::open = true;

        const std::string page = shot.value("page", "");
        const std::string tab = shot.value("tab", "");
        if (!page.empty())
            Show(page, tab);
        else if (!stage::desk)
        {
            // Out to the page list, however deep the last shot went. A frame first, since a change of layout keeps the
            // page.
            stage::Steps(1);
            int at = 0, inside = 0;
            for (int i = 0; i < 4 && xt::novus::pad::Where(at, inside); ++i)
                stage::Press(xt::input::Action::Back);
        }
        if (const std::string name = shot.value("select", ""); !name.empty())
            Select(page, tab, name);
        stage::Steps(100);

        const Picture picture = Trim(stage::Cutout());
        const fs::path to = out / Path(file + ".png");
        fs::create_directories(to.parent_path());
        if (!Save(picture, to))
            throw Bad("couldn't write " + xt::paths::Text(to));
        std::printf("shot  %s, %d x %d\n", xt::paths::Text(to).c_str(), picture.width, picture.height);
    }

    void Run(const fs::path& planFile, const fs::path& out)
    {
        const json plan = Load(planFile);
        const fs::path beside = fs::absolute(planFile).parent_path();

        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
        const xt::Setup setup = xt_ShotSetup();
        const bool every = plan.value("every", false);
        // Those pictures are compared from one version to the next, so the menu's own version stays out of them.
        xt::mod::Set(setup.game, every ? "1.0.0" : setup.version);
        xt::update::SetPage(setup.download);
        xt::novus::render::Fonts::Load();
        xt::novus::ThemeStore::Load("custom");
        if (setup.pages)
            setup.pages();
        xt::catalog::Page& settings = xt::pages::AddSettings();
        if (setup.settings)
            setup.settings(settings);
        xt::pages::AddReset(settings.tabs.front());
        // With no game every row would be locked or waiting for one.
        for (const auto& row : xt::catalog::All())
        {
            row->block = nullptr;
            row->wait = nullptr;
        }
        const std::string own = plan.value("settings", "");
        Settings(own.empty() ? fs::path() : beside / Path(own));
        xt::catalog::Find("settings.menu.welcomed")->Load(xt::Stored{true});
        xt::catalog::Find("settings.menu.hotkeytold")->Load(xt::Stored{true});
        // What the welcome picks for a player who leaves it alone.
        xt::input::SetCursorKey("MOUSE3");
        xt::novus::look::CheckNames();
        if (const std::string data = plan.value("data", ""); !data.empty())
            Fill(Load(beside / Path(data)));
        else if (every)
        {
            if (const auto clashes = xt::settings::Clashes(); !clashes.empty())
                throw Bad(clashes.front() + " goes on from another row's id, so settings.toml can't hold both");
            // A game does this a second after it starts.
            xt::settings::Touched();
            xt::settings::SaveNow();
            FillSamples();
        }

        stage::Start(out, {});
        stage::Size(plan.value("width", 3840), plan.value("height", 2160));
        for (const json& shot : every ? EveryShot() : plan.at("shots"))
            Take(shot, out);
        stage::Stop();
        ImGui::DestroyContext();
    }
}

int main(int argc, char** argv)
{
    if (argc != 3)
    {
        std::printf("Usage: %s PLAN.json OUTDIR\n", argc ? argv[0] : "shots");
        return 2;
    }
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    int result = 0;
    try
    {
        Run(argv[1], argv[2]);
    }
    catch (const std::exception& error)
    {
        std::printf("FAIL  %s\n", error.what());
        result = 1;
    }
    std::fflush(stdout);
    // The mod's own static objects expect a game to be there when they go.
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(result));
}
