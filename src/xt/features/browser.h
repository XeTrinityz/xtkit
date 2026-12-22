#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "xt/features/feature.h"
#include "xt/ui/icons.h"

// A big list from the game, like every item or vehicle, to search, sort and act on. The mod gives the entries and
// their art. The kit draws it in both layouts.
namespace xt::browse
{
    struct Entry
    {
        // The mod's own id. The selection and the art follow it when the list is set again.
        uint64_t key = 0;
        std::string name;
        // One line under the name, like "Sidearm".
        std::string detail;
        // The longer text in the detail pane.
        std::string about;
        // More words the search matches, like other names for it.
        std::string tags;
        // Index into Browser::categories.
        int category = 0;
        // One per Browser::columns.
        std::array<float, 4> values{};
        // A kit glyph by name, shown when there's no art, like "crosshair". Empty uses the category's.
        std::string symbol;
        // A heading the list groups the entry under, like a storyline. Groups keep the order they first come in the
        // list the mod set, and the sort works inside each. A browser whose entries have no group has no headings.
        std::string group;
    };

    // What an action found, flashed on the browser and shown as a toast. A failure is a warning.
    struct Outcome
    {
        Outcome(std::string text = {}, bool failed = false) : text(std::move(text)), failed(failed)
        {
        }

        std::string text;
        bool failed = false;
    };

    struct Category
    {
        std::string name;
        // Glyph and hue by name, like the catalog's sections.
        std::string symbol;
        std::string tone;
    };

    // A number every entry has, like weight. It's a way to sort, a list column and a line in the detail.
    struct Column
    {
        std::string name;
        std::string unit;
        // Shows a value in place of the number and unit, like 1.9 km for 1888 metres. Empty shows the number.
        std::function<std::string(float value)> text;
    };

    struct Action
    {
        std::string label;
        // Game thread. Returns what the row flashes, or empty for Done.
        std::function<Outcome(const Entry& entry, int count)> run;
        // Above 1 shows how many to do it to.
        int most = 1;
        // Asked before it runs when not empty.
        std::string confirm;
        // One line under the action's name, like "Drops it at your feet".
        std::string help;
    };
}

namespace xt
{
    class Browser final : public Feature
    {
    public:
        Browser(std::string id, std::string label, std::string help);

        // Set these before the catalog is finished.
        std::vector<browse::Category> categories;
        std::vector<browse::Column> columns;
        browse::Action primary;
        browse::Action secondary;
        // Reads one entry's art into the image. Runs on a kit thread, only for entries on screen. False when there is
        // none.
        std::function<bool(uint64_t key, ui::icons::Image& image)> art;
        // Why an entry can't be acted on right now, or empty. Render thread, for the selected entry only.
        std::function<std::string(const browse::Entry& entry)> lock;

        // Any thread. The whole list, taken up on the next frame.
        void Set(std::vector<browse::Entry> list);
        void Sync() override;
        std::string ValueText() const override;

        // The rest is for the menu, on the render thread.

        // Makes the rows the menu drives the browser with. From catalog::AddBrowser.
        void Finish();

        const std::vector<browse::Entry>& Entries() const;
        // Indexes into Entries that pass the search and category, in sort order.
        const std::vector<int>& Shown();
        // A column's value as the menu shows it, through the column's text when it has one. Render thread.
        std::string Format(int column, float value) const;
        // How many entries a category has, or all of them for -1.
        int CountIn(int category) const;
        // Whether any entry has a group, so the list shows headings. A heading goes before each shown entry whose group
        // differs from the one before it.
        bool Grouped() const;
        const std::string& GroupOf(int entry) const;

        int Category() const;
        // -1 for every category.
        void SetCategory(int category);
        // Steps the category, through All. False at either end, for the caller to move on.
        bool StepCategory(int direction);
        std::string Query() const;
        // Sort 0 is by name, the rest by column.
        int SortBy() const;
        bool Descending() const;
        bool Grid() const;

        // An index into Entries, or -1.
        int Selected() const;
        void Select(int entry);
        const browse::Entry* SelectedEntry() const;
        // Why the selected entry can't be acted on, or empty.
        std::string Locked() const;
        int Count() const;

        // Runs an action on the selected entry on the game thread. Its result flashes on the browser.
        void Run(bool second);
        // Back to every category and no search.
        void ClearFilters();

        // The rows behind the controls, so both layouts reuse their own typing, picking and confirming.
        TextField* search = nullptr;
        Choice* sort = nullptr;
        Choice* view = nullptr;
        Slider* amount = nullptr;
        Button* run = nullptr;
        Button* runSecond = nullptr;

    private:
        void Refilter();

        std::vector<browse::Entry> entries;
        std::vector<int> shown;
        std::vector<int> counts;
        // Each entry's group's place in the list the mod set.
        std::vector<int> groupRank;
        bool grouped = false;
        // Lowercase name, detail and tags, for the search.
        std::vector<std::string> folded;
        std::string query;
        int category = -1;
        int selected = -1;
        bool dirty = true;
        // What the filter was made from, so it only runs again when one of them moves.
        int lastSort = -1;
        bool lastDescending = false;
        std::string lastQuery;
        int lastCategory = -2;

        std::mutex offerLock;
        std::optional<std::vector<browse::Entry>> offered;
    };
}
