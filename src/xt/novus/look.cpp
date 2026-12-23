#include "xt/novus/look.h"

#include <cstdint>
#include <string>
#include <unordered_set>

#include "xt/core/log.h"
#include "xt/features/browser.h"

namespace xt::novus::look
{
    namespace
    {
        constexpr std::pair<std::string_view, Tile> Tones[] = {
            {"blue", Tile::Blue}, {"emerald", Tile::Emerald}, {"amber", Tile::Amber}, {"rose", Tile::Rose},
            {"cyan", Tile::Cyan}, {"purple", Tile::Purple}, {"teal", Tile::Teal}, {"nitro", Tile::Nitro},
        };

        bool KnownTone(std::string_view name, Tile& tone)
        {
            for (const auto& [each, value] : Tones)
                if (each == name)
                {
                    tone = value;
                    return true;
                }
            return false;
        }
    }

    Icon Glyph(std::string_view name)
    {
        const Icon icon = IconNamed(name);
        return icon == Icon::None ? Icon::Minus : icon;
    }

    IconRef IconOf(const catalog::Page& page)
    {
        return IconRef(page.symbol.empty() ? Icon::Sparkles : Glyph(page.symbol), page.icon);
    }

    IconRef IconOf(const catalog::Section& section)
    {
        if (!section.symbol.empty())
            return IconRef(Glyph(section.symbol));
        for (const Feature* row : section.rows)
            if (row->icon)
                return IconRef(Icon::Sparkles, row->icon);
        return IconRef(Icon::Sparkles);
    }

    IconRef IconOf(const Feature& row)
    {
        return ui::icons::Has(row.icon) ? IconRef(Icon::None, row.icon) : IconRef();
    }

    Tile ToneOf(const catalog::Section& section)
    {
        return ToneNamed(section.tone, section.heading);
    }

    Tile ToneNamed(std::string_view tone, std::string_view name)
    {
        Tile known{};
        if (KnownTone(tone, known))
            return known;
        uint32_t hash = 2166136261u;
        for (const char c : name)
            hash = (hash ^ static_cast<uint8_t>(c)) * 16777619u;
        return static_cast<Tile>(hash % (static_cast<uint32_t>(Tile::_Count) - 1));
    }

    void CheckNames()
    {
        std::unordered_set<std::string> told;
        const auto icon = [&](const std::string& name, const std::string& where) {
            if (!name.empty() && IconNamed(name) == Icon::None && told.insert(name).second)
                log::Warn("menu: no glyph called '{}', used on {}", name, where);
        };
        const auto tone = [&](const std::string& name, const std::string& where) {
            Tile ignored{};
            if (!name.empty() && !KnownTone(name, ignored) && told.insert(name).second)
                log::Warn("menu: no hue called '{}', used on {}", name, where);
        };
        for (const auto& page : catalog::Pages())
        {
            icon(page.symbol, page.name);
            for (const auto& tab : page.tabs)
            {
                for (const auto& section : tab.sections)
                {
                    icon(section.symbol, section.heading);
                    tone(section.tone, section.heading);
                }
                if (tab.browser)
                    for (const auto& category : tab.browser->categories)
                    {
                        icon(category.symbol, category.name);
                        tone(category.tone, category.name);
                    }
            }
        }
    }

    bool IsOn(const Feature* row)
    {
        if (row->preference || row->IsDefault())
            return false;
        if (const auto toggle = dynamic_cast<const xt::Toggle*>(row))
            return toggle->On();
        const auto choice = dynamic_cast<const xt::Choice*>(row);
        const bool value = dynamic_cast<const xt::Slider*>(row) || (choice && !choice->run);
        return value && (row->tick || row->restore);
    }

    bool HasOptions(const Feature* row)
    {
        for (const Feature* option : row->options)
            if (!option->hidden || !option->hidden())
                return true;
        return false;
    }
}
