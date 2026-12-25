#include "xt/novus/support.h"

#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <sstream>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SIZES_H
#include <imgui.h>
#include <imgui_freetype.h>
#include <imgui_internal.h>

#include "xt/core/paths.h"

extern const unsigned char NovusBodyRegular[];
extern const std::size_t NovusBodyRegular_size;
extern const unsigned char NovusBodyMedium[];
extern const std::size_t NovusBodyMedium_size;
extern const unsigned char NovusBodySemiBold[];
extern const std::size_t NovusBodySemiBold_size;
extern const unsigned char NovusDisplayRegular[];
extern const std::size_t NovusDisplayRegular_size;
extern const unsigned char NovusDisplayMedium[];
extern const std::size_t NovusDisplayMedium_size;
extern const unsigned char NovusDisplaySemiBold[];
extern const std::size_t NovusDisplaySemiBold_size;

namespace xt::novus
{
    namespace
    {
        // [face][weight]
        std::array<std::array<ImFont*, 3>, 2> faces{};
        // Per face, from its Regular file. See Fonts::EmScale.
        std::array<float, 2> emScales{1.0f, 1.0f};
        float scale = 1.0f;

        // Reads head.unitsPerEm and hhea ascender and descender from the compiled-in bytes. ImGui sizes a font by its
        // line height and the type scale is in ems, so type-scale text needs this factor. Anything unreadable is 1.
        float ReadEmScale(const unsigned char* data, std::size_t size)
        {
            const auto u16 = [](const unsigned char* p) { return static_cast<uint32_t>(p[0]) << 8 | p[1]; };
            const auto u32 = [](const unsigned char* p) {
                return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 |
                       static_cast<uint32_t>(p[2]) << 8 | p[3];
            };
            const auto at = [&](std::size_t offset, std::size_t length) -> const unsigned char* {
                return offset + length <= size ? data + offset : nullptr;
            };

            const unsigned char* header = at(0, 12);
            if (!header)
                return 1.0f;
            const uint32_t tables = u16(header + 4);
            if (tables == 0 || tables > 512)
                return 1.0f;

            std::size_t head = 0;
            std::size_t hhea = 0;
            for (uint32_t i = 0; i < tables && (head == 0 || hhea == 0); ++i)
            {
                const unsigned char* record = at(12 + 16 * static_cast<std::size_t>(i), 16);
                if (!record)
                    return 1.0f;
                if (std::memcmp(record, "head", 4) == 0)
                    head = u32(record + 8);
                if (std::memcmp(record, "hhea", 4) == 0)
                    hhea = u32(record + 8);
            }
            const unsigned char* upemBytes = head ? at(head + 18, 2) : nullptr;
            const unsigned char* metrics = hhea ? at(hhea + 4, 4) : nullptr;
            if (!upemBytes || !metrics)
                return 1.0f;

            const float upem = static_cast<float>(u16(upemBytes));
            const float ascent = static_cast<float>(static_cast<int16_t>(u16(metrics)));
            const float descent = static_cast<float>(static_cast<int16_t>(u16(metrics + 2)));
            if (upem <= 0.0f)
                return 1.0f;
            const float value = (ascent - descent) / upem;
            // Every real UI face lands between about 1.15 and 1.5. Outside that it's misread.
            return value > 0.8f && value < 2.5f ? value : 1.0f;
        }

        // ImGui's FreeType loader knows the size it used last by its address, and ImGui moves its sizes when an old one is
        // cleaned up. A letter could then be drawn at a size that's gone, which leaves it blank for good. So the right
        // size is put on before every letter.
        const ImFontLoader* Loader()
        {
            static const ImFontLoader loader = [] {
                ImFontLoader ours = *ImGuiFreeType::GetFontLoader();
                ours.FontBakedLoadGlyph = [](ImFontAtlas* atlas, ImFontConfig* source, ImFontBaked* baked, void* data, int glyph,
                                              ImFontGlyph* out, float* advance) {
                    // The loader's own data for a size is the FT_Size and nothing else.
                    FT_Activate_Size(*static_cast<FT_Size*>(data));
                    return ImGuiFreeType::GetFontLoader()->FontBakedLoadGlyph(atlas, source, baked, data, glyph, out, advance);
                };
                return ours;
            }();
            IM_ASSERT(loader.FontBakedSrcLoaderDataSize == sizeof(FT_Size));
            return &loader;
        }

        ImFont* Add(const unsigned char* data, std::size_t size, const char* name)
        {
            ImFontConfig config;
            // The bytes are compiled in, so the atlas must not free them.
            config.FontDataOwnedByAtlas = false;
            std::snprintf(config.Name, sizeof(config.Name), "%s", name);
            return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data), static_cast<int>(size),
                16.0f, &config);
        }
    }

    std::filesystem::path core::Paths::ThemesDir()
    {
        auto dir = paths::DataDir() / "themes";
        std::error_code error;
        std::filesystem::create_directories(dir, error);
        return dir;
    }

    std::filesystem::path core::Paths::ThemeFile(std::string_view name)
    {
        return ThemesDir() / (std::string(name) + ".json");
    }

    std::optional<std::string> platform::ReadTextFile(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
            return std::nullopt;
        std::ostringstream text;
        text << file.rdbuf();
        return text.str();
    }

    uint64_t platform::FileMTimeMs(const std::filesystem::path& path)
    {
        std::error_code error;
        const auto time = std::filesystem::last_write_time(path, error);
        if (error)
            return 0;
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count());
    }

    bool platform::WriteAtomic(const std::filesystem::path& path, std::string_view text)
    {
        auto temp = path;
        temp += ".tmp";
        {
            std::ofstream file(temp, std::ios::binary | std::ios::trunc);
            if (!file)
                return false;
            file.write(text.data(), static_cast<std::streamsize>(text.size()));
            if (!file)
                return false;
        }
        std::error_code error;
        std::filesystem::rename(temp, path, error);
        return !error;
    }

    void render::Fonts::Load()
    {
        ImGui::GetIO().Fonts->SetFontLoader(Loader());
        emScales[0] = ReadEmScale(NovusBodyRegular, NovusBodyRegular_size);
        emScales[1] = ReadEmScale(NovusDisplayRegular, NovusDisplayRegular_size);
        faces[0][0] = Add(NovusBodyRegular, NovusBodyRegular_size, "Manrope Regular");
        faces[0][1] = Add(NovusBodyMedium, NovusBodyMedium_size, "Manrope Medium");
        faces[0][2] = Add(NovusBodySemiBold, NovusBodySemiBold_size, "Manrope SemiBold");
        faces[1][0] = Add(NovusDisplayRegular, NovusDisplayRegular_size, "Space Grotesk Regular");
        faces[1][1] = Add(NovusDisplayMedium, NovusDisplayMedium_size, "Space Grotesk Medium");
        faces[1][2] = Add(NovusDisplaySemiBold, NovusDisplaySemiBold_size, "Space Grotesk SemiBold");
    }

    ImFont* render::Fonts::At(float, Weight weight, Face face)
    {
        ImFont* font = faces[static_cast<int>(face)][static_cast<int>(weight)];
        return font ? font : faces[static_cast<int>(face)][0];
    }

    float render::Fonts::Scale()
    {
        return scale;
    }

    void render::Fonts::SetScale(float value)
    {
        scale = value;
    }

    float render::Fonts::EmScale(Face face)
    {
        return emScales[static_cast<int>(face)];
    }

    bool render::Fonts::HasWeight(Weight weight, Face face)
    {
        return faces[static_cast<int>(face)][static_cast<int>(weight)] != nullptr;
    }
}
