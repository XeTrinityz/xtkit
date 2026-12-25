#pragma once

#include <filesystem>
#include <string>

namespace xt::paths
{
    const std::filesystem::path& ExeDir();

    // Taken from the exe and not this module, so it stays right when the dev loader runs a temp copy.
    const std::filesystem::path& DataDir();

    // UTF-8, for the log. path.string() throws on a name the ANSI code page can't spell.
    std::string Text(const std::filesystem::path& path);
}
