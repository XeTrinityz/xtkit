#pragma once

#include <format>
#include <string_view>
#include <utility>

namespace xt::log
{
    enum class Level
    {
        Info,
        Warn,
        Error,
    };

    void Open();
    void Close();
    void Write(Level level, std::string_view message);

    template <class... Args>
    void Info(std::format_string<Args...> format, Args&&... args)
    {
        Write(Level::Info, std::format(format, std::forward<Args>(args)...));
    }

    template <class... Args>
    void Warn(std::format_string<Args...> format, Args&&... args)
    {
        Write(Level::Warn, std::format(format, std::forward<Args>(args)...));
    }

    template <class... Args>
    void Error(std::format_string<Args...> format, Args&&... args)
    {
        Write(Level::Error, std::format(format, std::forward<Args>(args)...));
    }
}
