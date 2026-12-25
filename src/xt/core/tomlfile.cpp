#include "xt/core/tomlfile.h"

#include <fstream>
#include <string>

#include "xt/core/log.h"
#include "xt/core/paths.h"

namespace xt::tomlfile
{
    std::filesystem::path Path(std::string_view name)
    {
        return paths::DataDir() / (std::string(name) + ".toml");
    }

    std::optional<toml::table> Load(std::string_view name, std::string_view instead)
    {
        const auto path = Path(name);
        std::error_code error;
        if (!std::filesystem::exists(path, error))
            return std::nullopt;
        try
        {
            // Opened by the wide path, so any folder name works.
            std::ifstream in(path, std::ios::binary);
            if (!in)
            {
                log::Error("{}: couldn't open {}", name, paths::Text(path));
                return std::nullopt;
            }
            return toml::parse(in, paths::Text(path));
        }
        catch (const toml::parse_error& problem)
        {
            const auto bad = std::string(name) + ".bad.toml";
            std::filesystem::copy_file(path, paths::DataDir() / bad, std::filesystem::copy_options::overwrite_existing, error);
            log::Error("{}: {} at line {}, {}. The file was copied to {}", name, problem.description(),
                problem.source().begin.line, instead, bad);
            return std::nullopt;
        }
    }

    void Save(std::string_view name, const toml::table& root)
    {
        const auto path = Path(name);
        auto temp = path;
        temp += ".tmp";
        {
            std::ofstream out(temp, std::ios::trunc);
            out << root << "\n";
            // A small file sits in the buffer until close, so only a checked close says it reached the disk.
            out.close();
            if (!out)
            {
                std::error_code ignored;
                std::filesystem::remove(temp, ignored);
                log::Error("{}: couldn't write {}", name, paths::Text(temp));
                return;
            }
        }
        std::error_code error;
        std::filesystem::rename(temp, path, error);
        if (error)
            log::Error("{}: couldn't replace {}: {}", name, paths::Text(path), error.message());
    }
}
