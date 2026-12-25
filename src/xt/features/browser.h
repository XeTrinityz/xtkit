#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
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
        // The longer text in the detail pane. A line like "Gear: Smartgun" shows as a name and its value, so a few facts
        // take a line each.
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
        // Index into Browser::states, like Owned. -1 for none of them.
        int state = -1;
        // A hue by name for this entry's picture, like a weapon's condition. Empty uses the category's.
        std::string tone;
        // The game's own picture, as the graphics API keeps it: an ID3D11ShaderResourceView* under D3D11. The mod keeps
        // it alive for as long as the entry is listed. A one-channel picture is a shape and takes the tone. Other
        // graphics APIs show the glyph. Null for none, or while the game still loads it.
        void* texture = nullptr;
    };

    // A line of an entry's about text. The name is empty for plain words.
    struct AboutLine
    {
        std::string name;
        std::string text;
    };

    std::vector<AboutLine> LinesOf(const std::string& about);

    // The count an action gets when the player picked Max.
    inline constexpr int Max = -1;

    // What an action found, flashed on the browser and shown as a toast. A failure is a warning.
    struct Outcome
    {
        Outcome(std::string text = {}, bool failed = false) : text(std::move(text)), failed(failed)
        {
        }

        std::string text;
        bool failed = false;
        // The job isn't finished when the action returns, like a teleport that waits for the ground to load. Nothing
        // is shown for it, and the mod flashes the row itself once it knows.
        bool pending = false;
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
        // Adds Max past `most`, for as many as fit. The action then gets browse::Max as its count.
        bool max = false;
        // Also works on several entries at once, which gives the browser its Select mode. `run` is then called for each,
        // and one the action's button is locked for is left out. Not for an action that only makes sense once, like a
        // teleport.
        bool many = false;
    };

    // An action on every entry the filters show, like Give All.
    struct Bulk
    {
        std::string label;
        // Game thread. The entries are the ones shown when the player pressed it, in list order.
        std::function<Outcome(const std::vector<Entry>& shown, int count)> run;
        std::string confirm;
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
        // At most four, one for each of an entry's values.
        std::vector<browse::Column> columns;
        browse::Action primary;
        browse::Action secondary;
        // Buttons for the whole list and not one entry, like Max All. The menu shows them with the browser's controls.
        // Finish adds a button here for each bulk action.
        std::vector<Button*> extras;
        // What an empty list says, for one that fills some other way.
        std::string empty = "The list hasn't come in from the game yet";
        // Choices for the whole list and not one entry, like where a given item goes. The menu shows them with the
        // browser's controls.
        std::vector<Choice*> picks;
        // A second filter beside the categories, like Owned and Missing. Each entry names its own with Entry::state.
        std::vector<std::string> states;
        std::vector<browse::Bulk> bulk;
        // Reads one entry's art into the image. Runs on a kit thread, only for entries on screen. False when there is
        // none.
        std::function<bool(uint64_t key, ui::icons::Image& image)> art;
        // Why an entry can't be acted on right now, or empty. Asked every frame for each entry on screen, so it must be
        // cheap. Render thread.
        std::function<std::string(const browse::Entry& entry)> lock;
        // Rows for one entry alone, like a part's Health % or a stack's Repair. Render thread, for the selected entry
        // only, asked again each frame. The mod keeps the rows alive. The menu shows them with the entry's actions. A
        // Choice goes over the main action, or over the second when that one's label has its name in it, like Mood and
        // Set Mood.
        std::function<std::vector<Feature*>(const browse::Entry& entry)> more;

        // Any thread. The whole list, taken up on the next frame.
        void Set(std::vector<browse::Entry> list);
        // Any thread. Whether the menu drew the list in the last second, for a mod that only reads the game while its
        // list shows.
        bool Listed() const;
        // Any thread. The key of the entry the menu has selected while the list shows, or 0, for a mod that points at
        // it in the game.
        uint64_t SelectedKey() const;
        void Sync() override;
        std::string ValueText() const override;

        // The rest is for the menu, on the render thread.

        // Makes the rows the menu drives the browser with. From catalog::AddBrowser.
        void Finish();

        const std::vector<browse::Entry>& Entries() const;
        // Indexes into Entries that pass the search and category, in sort order. While the list is on screen an entry keeps
        // its place when its values change, so nothing moves under the player. It sorts again when the player changes the
        // sort or a filter, or comes back to the list.
        const std::vector<int>& Shown();
        // A column's value as the menu shows it, through the column's text when it has one. Render thread.
        std::string Format(int column, float value) const;
        // How many entries a category has, or all of them for -1.
        int CountIn(int category) const;
        // The state the list is filtered to, or -1 for all of them.
        int State() const;
        // How many entries are in a state, whatever their category.
        int CountInState(int state) const;
        // Whether the list is in its sections, each under a heading. Any other sort runs through the whole list. A heading
        // goes before each shown entry whose group differs from the one before it.
        bool Grouped() const;
        const std::string& GroupOf(int entry) const;
        // The small text by an entry's name: its detail, after its group when no heading says that.
        std::string NoteOf(const browse::Entry& entry) const;

        int Category() const;
        // -1 for every category.
        void SetCategory(int category);
        // Steps the category, through All. False at either end, for the caller to move on.
        bool StepCategory(int direction);
        std::string Query() const;
        // Sort 0 is by name, the rest by column. It's also 0 while the list is in its sections.
        int SortBy() const;
        // The name of what it's sorted by, without the way round.
        const std::string& SortName() const;
        bool Descending() const;
        bool Grid() const;

        // An index into Entries, or -1.
        int Selected() const;
        void Select(int entry);
        const browse::Entry* SelectedEntry() const;
        // Why the selected entry can't be acted on, or empty.
        std::string Locked() const;
        // The selected entry's own rows, or none.
        std::vector<Feature*> More() const;
        int Count() const;

        // Runs an action on the selected entry on the game thread, or on every marked one while selecting. Its result
        // flashes on the browser.
        void Run(bool second);

        // Select mode, for one action on several entries. While it's on the actions go by the marks and not by the
        // selected entry. Only for a browser with an action that takes many.
        bool CanSelect() const;
        bool Selecting() const;
        void SetSelecting(bool on);
        bool Marked(int entry) const;
        void Mark(int entry, bool on);
        // Marks everything shown from the last one marked, or the selected one, to this one.
        void MarkTo(int entry);
        // Adds everything the filters show.
        void MarkShown();
        void ClearMarks();
        int MarkCount() const;
        // Indexes into Entries, in the list's order. A filter doesn't leave any out.
        std::vector<int> MarkedEntries() const;

        // Back to every category, every state and no search.
        void ClearFilters();

        // The rows behind the controls, so both layouts reuse their own typing, picking and confirming.
        TextField* search = nullptr;
        Choice* sort = nullptr;
        Choice* view = nullptr;
        // The states filter, with All first. Null when the browser has no states.
        Choice* show = nullptr;
        Slider* amount = nullptr;
        Button* run = nullptr;
        Button* runSecond = nullptr;
        // Select mode's own, or null when no action takes many.
        Button* selectSeveral = nullptr;
        Button* selectAll = nullptr;
        Button* selectNone = nullptr;

    private:
        // What a mod gave an action's button, put aside while the marks decide.
        struct Aside
        {
            std::function<std::string()> block;
            std::function<std::string()> ask;
            std::string confirm;
            // Why no marked entry can take the action, kept for a moment since the menu asks every frame.
            std::string why;
            int64_t askedAt = 0;
        };

        void RunMarked(bool second);
        // Why the action can't run on one entry, or empty.
        std::string WhyNot(int entry, const Aside& aside);
        std::string WhyNoneMarked(bool second);
        std::string AskForMarked(bool second) const;
        void MarksChanged();
        void Refilter();
        std::vector<std::string> SortOptions(bool sections) const;

        // When the menu last asked for the shown list, in steady clock milliseconds.
        std::atomic<int64_t> listedAt = 0;
        std::atomic<uint64_t> selectedKey = 0;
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
        bool selecting = false;
        std::unordered_set<uint64_t> marks;
        uint64_t lastMarked = 0;
        // The main action's, then the second's.
        std::array<Aside, 2> asides;
        bool dirty = true;
        // The values each entry was sorted by, by key.
        std::unordered_map<uint64_t, std::array<float, 4>> sortedBy;
        // When a new list from the mod stops sorting again, in steady clock milliseconds.
        int64_t sortUntil = 0;
        // What the filter was made from, so it only runs again when one of them moves.
        int lastSort = -1;
        std::string lastQuery;
        int lastCategory = -2;
        int lastState = -2;

        std::mutex offerLock;
        std::optional<std::vector<browse::Entry>> offered;
    };
}
