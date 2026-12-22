#pragma once

#include <filesystem>
#include <optional>
#include <string_view>

#include <toml++/toml.hpp>

// TOML files the mod keeps in its data folder. `name` is the file name without .toml, like "settings", and also
// starts each log line about it.
namespace xt::tomlfile
{
    std::filesystem::path Path(std::string_view name);

    // Empty when there's no file yet or it doesn't parse. A broken file is copied to <name>.bad.toml, and the log line
    // ends with `instead`, what happens without it, like "using defaults".
    std::optional<toml::table> Load(std::string_view name, std::string_view instead);

    // Through a temp file, so a crash mid-write never leaves a half file behind.
    void Save(std::string_view name, const toml::table& root);
}
