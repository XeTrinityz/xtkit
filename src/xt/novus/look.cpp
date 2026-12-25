#include "xt/novus/look.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

#include "xt/core/log.h"
#include "xt/features/browser.h"

namespace xt::novus::look
{
    namespace
    {
        constexpr std::pair<std::string_view, Tile> Tones[] = {
            {"blue", Tile::Blue}, {"emerald", Tile::Emerald}, {"amber", Tile::Amber}, {"rose", Tile::Rose},
            {"cyan", Tile::Cyan}, {"purple", Tile::Purple}, {"teal", Tile::Teal}, {"nitro", Tile::Nitro},
            {"slate", Tile::Slate}, {"orange", Tile::Orange},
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

        // No teal, which looks too much like emerald and cyan side by side.
        constexpr Tile PageTones[] = {Tile::Blue, Tile::Amber, Tile::Cyan, Tile::Emerald, Tile::Rose, Tile::Purple, Tile::Orange,
            Tile::Nitro};

        const catalog::Section* FirstCard(const catalog::Page& page)
        {
            for (const auto& tab : page.tabs)
                if (!tab.sections.empty())
                    return &tab.sections.front();
            return nullptr;
        }

        std::vector<Tile> TonesOfPages()
        {
            const auto& pages = catalog::Pages();
            std::vector<Tile> tones(pages.size(), Tile::_Count);
            std::array<int, static_cast<size_t>(Tile::_Count)> used{};
            const auto give = [&](size_t page, Tile tone) {
                tones[page] = tone;
                ++used[static_cast<size_t>(tone)];
            };
            for (size_t i = 0; i < pages.size(); ++i)
            {
                if (pages[i].name == "Settings")
                    give(i, Tile::Slate);
                else if (const auto card = FirstCard(pages[i]))
                {
                    const Tile tone = ToneOf(*card);
                    if (std::ranges::find(PageTones, tone) != std::end(PageTones) && !used[static_cast<size_t>(tone)])
                        give(i, tone);
                }
            }
            for (size_t i = 0; i < pages.size(); ++i)
                if (tones[i] == Tile::_Count)
                    give(i, *std::ranges::min_element(PageTones, {}, [&](Tile tone) { return used[static_cast<size_t>(tone)]; }));
            return tones;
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
        return static_cast<Tile>(hash % static_cast<uint32_t>(Tile::Nitro));
    }

    Tile ToneOf(const catalog::Page& page)
    {
        const auto& pages = catalog::Pages();
        static std::vector<Tile> tones;
        if (tones.size() != pages.size())
            tones = TonesOfPages();
        for (size_t i = 0; i < pages.size(); ++i)
            if (&pages[i] == &page)
                return tones[i];
        return Tile::Blue;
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
