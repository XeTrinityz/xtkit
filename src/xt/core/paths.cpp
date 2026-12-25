#include "xt/core/paths.h"

#include <string>
#include <windows.h>

#include "xt/mod.h"

namespace xt::paths
{
    const std::filesystem::path& ExeDir()
    {
        static const std::filesystem::path dir = [] {
            std::wstring buffer(MAX_PATH, L'\0');
            for (;;)
            {
                const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
                if (length == 0)
                    return std::filesystem::current_path();
                if (length < buffer.size())
                {
                    buffer.resize(length);
                    return std::filesystem::path(buffer).parent_path();
                }
                buffer.resize(buffer.size() * 2);
            }
        }();
        return dir;
    }

    const std::filesystem::path& DataDir()
    {
        static const std::filesystem::path dir = [] {
            auto path = ExeDir() / "plugins" / mod::WideId();
            std::error_code error;
            std::filesystem::create_directories(path, error);
            return path;
        }();
        return dir;
    }

    std::string Text(const std::filesystem::path& path)
    {
        const auto utf8 = path.u8string();
        return std::string(utf8.begin(), utf8.end());
    }
}
