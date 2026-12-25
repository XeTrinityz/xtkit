#include "xt/features/settings.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>

#include <toml++/toml.hpp>

#include "xt/core/log.h"
#include "xt/core/tomlfile.h"
#include "xt/features/catalog.h"
#include "xt/features/hotkeys.h"

namespace xt::settings
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        std::mutex lock;
        std::atomic<bool> dirty = false;
        Clock::time_point lastTouch;
        std::map<std::string, std::string, std::less<>> keys = {{"toggle", "F1"}, {"cursor", "F2"}};

        std::optional<Stored> FromNode(const toml::node& node)
        {
            if (const auto value = node.as_boolean())
                return Stored(value->get());
            if (const auto value = node.as_integer())
                return Stored(static_cast<double>(value->get()));
            if (const auto value = node.as_floating_point())
                return Stored(value->get());
            if (const auto value = node.as_string())
                return Stored(value->get());
            return std::nullopt;
        }

        void LoadKeys(const toml::table& table)
        {
            for (auto&& [name, node] : table)
            {
                const auto value = node.as_string();
                if (!value)
                {
                    log::Warn("settings: [keys] {} must be a key name in quotes", name.str());
                    continue;
                }
                if (!keys.contains(name.str()))
                {
                    log::Warn("settings: [keys] has no action called {}", name.str());
                    continue;
                }
                keys[std::string(name.str())] = value->get();
            }
        }

        // Each is a row's id and its keys, or a table with the keys and a slider's value.
        void LoadHotkeys(const toml::table& table)
        {
            std::vector<hotkeys::Saved> saved;
            for (auto&& [id, node] : table)
            {
                hotkeys::Saved each{std::string(id.str())};
                if (const auto both = node.as_table())
                {
                    each.combo = (*both)["keys"].value_or(std::string());
                    each.value = (*both)["value"].value<float>();
                }
                else
                    each.combo = node.value_or(std::string());
                saved.push_back(std::move(each));
            }
            hotkeys::Restore(std::move(saved));
        }

        // Rows that came out of the file not at their default. Their `changed` runs once on the first frame, so the
        // game hears about them the same way it would if the player had set them.
        std::vector<Feature*> loaded;

        void LoadFeature(std::string_view id, const toml::node& node)
        {
            Feature* feature = catalog::Find(id);
            if (!feature || !feature->saved)
            {
                log::Warn("settings: unknown setting {}", id);
                return;
            }
            const auto value = FromNode(node);
            if (!value || !feature->Load(*value))
                log::Warn("settings: {} has a value that doesn't fit, kept the default", id);
            else if (feature->changed && !feature->preference && !feature->IsDefault())
                loaded.push_back(feature);
        }

        // Every value under the table, by its dotted path.
        void LoadTable(const toml::table& table, const std::string& prefix)
        {
            for (auto&& [name, node] : table)
            {
                const std::string id = prefix + std::string(name.str());
                if (const auto inner = node.as_table())
                    LoadTable(*inner, id + ".");
                else
                    LoadFeature(id, node);
            }
        }

        void Write()
        {
            toml::table root;
            for (const auto& feature : catalog::All())
            {
                if (!feature->saved)
                    continue;
                const auto value = feature->Save();
                if (!value)
                    continue;

                // Each part of the id but the last is a table, so page.tab.name is [page.tab] name.
                const std::string& id = feature->Id();
                toml::table* table = &root;
                size_t start = 0;
                for (size_t dot = id.find('.'); dot != std::string::npos; dot = id.find('.', start))
                {
                    table = table->emplace<toml::table>(id.substr(start, dot - start)).first->second.as_table();
                    if (!table)
                        break;
                    start = dot + 1;
                }
                const std::string key = id.substr(start);
                // One of the Clashes.
                if (!table || table->contains(key))
                    continue;
                std::visit([&](const auto& stored) { table->insert_or_assign(key, stored); }, *value);
            }

            toml::table keyTable;
            for (const auto& [action, name] : keys)
                keyTable.insert_or_assign(action, name);
            root.insert_or_assign("keys", std::move(keyTable));

            toml::table hotkeyTable;
            for (const auto& each : hotkeys::All())
            {
                if (each.value)
                    hotkeyTable.insert_or_assign(each.id, toml::table{{"keys", each.combo}, {"value", *each.value}});
                else
                    hotkeyTable.insert_or_assign(each.id, each.combo);
            }
            if (!hotkeyTable.empty())
                root.insert_or_assign("hotkeys", std::move(hotkeyTable));
            tomlfile::Save("settings", root);
        }
    }

    std::vector<std::string> Clashes()
    {
        std::set<std::string, std::less<>> ids;
        for (const auto& feature : catalog::All())
            if (feature->saved && feature->Save())
                ids.insert(feature->Id());
        std::vector<std::string> found;
        for (const auto& id : ids)
            for (size_t dot = id.find('.'); dot != std::string::npos; dot = id.find('.', dot + 1))
                if (ids.contains(id.substr(0, dot)))
                {
                    found.push_back(id);
                    break;
                }
        return found;
    }

    void Load()
    {
        for (const auto& id : Clashes())
            log::Error("settings: {} goes on from another row's id, so one of them isn't saved", id);

        std::error_code error;
        if (!std::filesystem::exists(tomlfile::Path("settings"), error))
        {
            log::Info("settings: no file yet, using defaults");
            return;
        }

        auto root = tomlfile::Load("settings", "using defaults");
        if (!root)
            return;

        if (const auto keyTable = (*root)["keys"].as_table())
        {
            LoadKeys(*keyTable);
            // The Open Key row shows the saved key. One the row doesn't list, like Insert, joins its list.
            if (const auto openKey = dynamic_cast<Choice*>(catalog::Find("settings.menu.openkey")))
            {
                const std::string name = keys["toggle"];
                if (!openKey->Load(Stored(name)))
                {
                    auto options = openKey->Options();
                    options.push_back(name);
                    openKey->SetOptions(std::move(options));
                    openKey->Load(Stored(name));
                }
            }
        }
        root->erase("keys");
        if (const auto hotkeyTable = (*root)["hotkeys"].as_table())
            LoadHotkeys(*hotkeyTable);
        root->erase("hotkeys");
        LoadTable(*root, "");
        log::Info("settings: loaded");
    }

    void Touched()
    {
        std::scoped_lock guard(lock);
        lastTouch = Clock::now();
        dirty = true;
    }

    void Update()
    {
        if (!loaded.empty())
        {
            for (Feature* feature : loaded)
                feature->changed();
            loaded.clear();
        }
        if (!dirty)
            return;
        {
            std::scoped_lock guard(lock);
            if (Clock::now() - lastTouch < std::chrono::seconds(1))
                return;
        }
        SaveNow();
    }

    void SaveNow()
    {
        std::scoped_lock guard(lock);
        if (!dirty.exchange(false))
            return;
        Write();
    }

    void SetKey(std::string_view action, std::string name)
    {
        {
            std::scoped_lock guard(lock);
            const auto it = keys.find(action);
            if (it == keys.end() || it->second == name)
                return;
            it->second = std::move(name);
        }
        Touched();
    }

    std::string Key(std::string_view action)
    {
        std::scoped_lock guard(lock);
        const auto it = keys.find(action);
        return it == keys.end() ? std::string() : it->second;
    }
}
