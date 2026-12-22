#include "xt/features/catalog.h"

#include <algorithm>
#include <unordered_map>

#include "xt/core/log.h"
#include "xt/features/browser.h"

namespace xt::catalog
{
    namespace
    {
        std::deque<Page> pages;
        std::vector<std::unique_ptr<Feature>> owned;
        struct Hash
        {
            using is_transparent = void;
            size_t operator()(std::string_view text) const
            {
                return std::hash<std::string_view>{}(text);
            }
        };

        // Looked up by string_view without building a string.
        std::unordered_map<std::string, Feature*, Hash, std::equal_to<>> byId;
    }

    Page& AddPage(std::string name, std::string symbol)
    {
        Page& page = pages.emplace_back(Page{std::move(name), {}});
        page.symbol = std::move(symbol);
        return page;
    }

    Tab& AddTab(Page& page, std::string name)
    {
        return page.tabs.emplace_back(Tab{std::move(name), {}});
    }

    Tab& AddBrowser(Page& page, std::string name, Browser* browser)
    {
        Tab& tab = AddTab(page, std::move(name));
        tab.browser = browser;
        browser->Finish();
        return tab;
    }

    Section& Add(Tab& tab, std::string heading, std::initializer_list<Feature*> rows)
    {
        return Add(tab, std::move(heading), nullptr, rows);
    }

    Section& Add(Tab& tab, std::string heading, Readout* status, std::initializer_list<Feature*> rows)
    {
        Section section;
        section.heading = std::move(heading);
        section.status = status;
        section.rows = rows;
        tab.sections.push_back(std::move(section));
        return tab.sections.back();
    }

    const std::deque<Page>& Pages()
    {
        return pages;
    }

    Feature* Find(std::string_view id)
    {
        const auto it = byId.find(id);
        return it == byId.end() ? nullptr : it->second;
    }

    const std::vector<std::unique_ptr<Feature>>& All()
    {
        return owned;
    }

    void Keep(std::unique_ptr<Feature> feature)
    {
        if (!byId.emplace(feature->Id(), feature.get()).second)
            log::Error("feature id '{}' is used twice", feature->Id());
        const auto& help = feature->Help();
        const auto length = std::count_if(help.begin(), help.end(), [](char c) { return (c & 0xC0) != 0x80; });
        if (length > static_cast<std::ptrdiff_t>(HelpLimit))
            log::Warn("feature '{}' help is {} characters, the menu shows {}", feature->Id(), length, HelpLimit);
        owned.push_back(std::move(feature));
    }
}
