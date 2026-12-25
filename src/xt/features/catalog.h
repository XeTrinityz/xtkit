#pragma once

#include <deque>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "xt/features/feature.h"

namespace xt
{
    class Browser;
}

// Every page, tab and row of the menu. Built once at start, before the first frame, then only
// read by the menu on the render thread. A feature's id is its key in settings.toml, so it keeps
// its old id when it moves to another page or tab.
namespace xt::catalog
{
    // A live value from the game in a card's header, like your health, with a glyph before it.
    struct Stat
    {
        Readout* value = nullptr;
        std::string symbol;
    };

    struct Section
    {
        std::string heading;
        // Shown live beside the heading. It isn't a row, so it never takes focus.
        Readout* status = nullptr;
        // Shown live on the right of the header, after any status. Neither is a row.
        std::vector<Stat> stats;
        // A choice that sets what the card's rows do, like Refill or Empty. It sits in the header in the keyboard and
        // mouse layout, and as the card's first row on a pad.
        Choice* mode = nullptr;
        std::vector<Feature*> rows;
        // The card's icon by name, like "shield", and its hue, like "rose", for layouts that show them. Empty picks one.
        std::string symbol;
        std::string tone;

        // Adds a live value to the header, like Show(health, "heart"). The readout is read the way any readout is, while
        // the menu is open.
        Section& Show(Readout* value, std::string glyph)
        {
            stats.push_back({value, std::move(glyph)});
            return *this;
        }

        Section& Mode(Choice* choice)
        {
            mode = choice;
            return *this;
        }

        // Gives the card its glyph and hue, like Look("shield", "rose").
        Section& Look(std::string glyph, std::string hue)
        {
            symbol = std::move(glyph);
            tone = std::move(hue);
            return *this;
        }
    };

    struct Tab
    {
        std::string name;
        std::vector<Section> sections;
        // Why there's nothing to show once every row is hidden. Asked every frame, so it must be cheap. Render thread.
        std::function<std::string()> empty;
        // Sections that come and go, like one per map of saved spots, shown after the fixed ones. Asked whenever the
        // menu lists the tab, on the render thread. Their rows must stay alive for as long as the menu runs.
        std::function<const std::vector<Section>&()> more;
        // A tab that's one big list from the game takes its whole body for it, in place of sections.
        Browser* browser = nullptr;
    };

    // Deques, so the references AddPage and AddTab hand out stay valid as more are added.
    struct Page
    {
        std::string name;
        // Shown in place of the slash before the name, once the game's icons are read.
        ui::icons::Icon icon{};
        // The page's icon by name, like "user", for the rail. The game's icon wins when there is one.
        std::string symbol;
        std::deque<Tab> tabs;
    };

    // `symbol` is the page's glyph by name, like "user".
    Page& AddPage(std::string name, std::string symbol = {});
    Tab& AddTab(Page& page, std::string name);
    // A tab that's all one browser. Call it once the browser's categories, columns and actions are set.
    Tab& AddBrowser(Page& page, std::string name, Browser* browser);
    // The section, to give it an icon or a hue. Only until the tab's next Add, which can move it.
    Section& Add(Tab& tab, std::string heading, std::initializer_list<Feature*> rows);
    Section& Add(Tab& tab, std::string heading, Readout* status, std::initializer_list<Feature*> rows);

    const std::deque<Page>& Pages();
    Feature* Find(std::string_view id);
    const std::vector<std::unique_ptr<Feature>>& All();

    void Keep(std::unique_ptr<Feature> feature);

    template <class T, class... Args>
    T* Make(Args&&... args)
    {
        auto feature = std::make_unique<T>(std::forward<Args>(args)...);
        T* raw = feature.get();
        Keep(std::move(feature));
        return raw;
    }
}
