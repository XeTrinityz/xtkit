#include "xt/core/log.h"

#include <cstdio>
#include <filesystem>
#include <mutex>
#include <share.h>
#include <windows.h>

#include "xt/core/paths.h"
#include "xt/mod.h"

namespace xt::log
{
    namespace
    {
        std::mutex lock;
        std::FILE* file = nullptr;

        const char* LevelName(Level level)
        {
            switch (level)
            {
            case Level::Warn:
                return "WARN ";
            case Level::Error:
                return "ERROR";
            default:
                return "INFO ";
            }
        }
    }

    void Open()
    {
        std::scoped_lock guard(lock);
        if (file)
            return;

        const auto dir = paths::DataDir() / "logs";
        std::error_code error;
        std::filesystem::create_directories(dir, error);

        const auto current = dir / (mod::Id() + ".log");
        if (std::filesystem::exists(current, error))
            std::filesystem::rename(current, dir / (mod::Id() + ".prev.log"), error);

        // Others may read the log while the game runs, but not write to it.
        file = _wfsopen(current.c_str(), L"w", _SH_DENYWR);
    }

    void Close()
    {
        std::scoped_lock guard(lock);
        if (file)
        {
            std::fclose(file);
            file = nullptr;
        }
    }

    void Write(Level level, std::string_view message)
    {
        SYSTEMTIME time;
        GetLocalTime(&time);

        std::scoped_lock guard(lock);
        if (!file)
            return;

        std::fprintf(file, "[%02u:%02u:%02u.%03u] [%5lu] %s %.*s\n", time.wHour, time.wMinute, time.wSecond,
            time.wMilliseconds, GetCurrentThreadId(), LevelName(level), static_cast<int>(message.size()),
            message.data());
        std::fflush(file);
    }
}
