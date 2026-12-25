#pragma once

#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "xt/core/log.h"

struct ImFont;

// What the Novus widgets ask of the mod they run in: text, which passes through untranslated, the two font faces, a
// log, and the theme files on disk.
namespace xt::novus
{
    namespace core
    {
        struct I18n
        {
            static const char* Tr(const char* text)
            {
                return text;
            }

            static std::string_view Tr(std::string_view text)
            {
                return text;
            }

            static std::string TrCopy(std::string_view text)
            {
                return std::string(text);
            }
        };

        inline const char* Tr(const char* text)
        {
            return text;
        }

        inline std::string_view Tr(std::string_view text)
        {
            return text;
        }

        template <class... A>
        std::string TrF(std::format_string<A...> format, A&&... args)
        {
            return std::format(format, std::forward<A>(args)...);
        }

        struct Paths
        {
            // themes in the mod's data folder. Made on first use.
            static std::filesystem::path ThemesDir();
            static std::filesystem::path ThemeFile(std::string_view name);
        };
    }

    namespace platform
    {
        // Empty when the file can't be read.
        std::optional<std::string> ReadTextFile(const std::filesystem::path& path);
        // 0 when the file isn't there.
        uint64_t FileMTimeMs(const std::filesystem::path& path);
        // Through a temp file, so a crash never leaves half a file.
        bool WriteAtomic(const std::filesystem::path& path, std::string_view text);
    }

    namespace render
    {
        enum class Weight
        {
            Regular = 0,
            Medium,
            SemiBold,
        };

        enum class Face
        {
            Body = 0,
            Display,
        };

        // Manrope for body text and Space Grotesk for display, both compiled in.
        struct Fonts
        {
            // Once, right after the ImGui context is made.
            static void Load();
            // The face at a weight. ImGui draws it at any size, so the size is only for callers that measure.
            static ImFont* At(float pixels, Weight weight = Weight::Regular, Face face = Face::Body);
            // The menu scale on top of the theme's own.
            static float Scale();
            static void SetScale(float scale);
            // The face's line height over its em, from the font file. Type-scale text is drawn this much bigger.
            static float EmScale(Face face = Face::Body);
            static bool HasWeight(Weight weight, Face face = Face::Body);
        };
    }

    enum class Cat
    {
        Ui,
    };

    struct Log
    {
        template <class... A>
        static void Info(Cat, std::format_string<A...> format, A&&... args)
        {
            xt::log::Info(format, std::forward<A>(args)...);
        }

        template <class... A>
        static void Warn(Cat, std::format_string<A...> format, A&&... args)
        {
            xt::log::Warn(format, std::forward<A>(args)...);
        }

        template <class... A>
        static void Error(Cat, std::format_string<A...> format, A&&... args)
        {
            xt::log::Error(format, std::forward<A>(args)...);
        }
    };
}

#define XT_LOG_ONCE(level, category, ...)                                                                             \
    do                                                                                                                 \
    {                                                                                                                  \
        static bool logged = false;                                                                                    \
        if (!logged)                                                                                                   \
        {                                                                                                              \
            logged = true;                                                                                             \
            ::xt::novus::Log::level(category, __VA_ARGS__);                                                            \
        }                                                                                                              \
    } while (0)
