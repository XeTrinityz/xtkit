#include "xt/features/browser.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <format>
#include <memory>
#include <utility>

#include "xt/features/catalog.h"
#include "xt/features/game.h"

namespace xt
{
    namespace
    {
        std::string Fold(std::string_view text)
        {
            std::string folded(text);
            for (char& c : folded)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return folded;
        }

        std::string Trimmed(std::string text)
        {
            const auto first = text.find_first_not_of(' ');
            if (first == std::string::npos)
                return {};
            return text.substr(first, text.find_last_not_of(' ') - first + 1);
        }

        int64_t Now()
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        // Off the screen for this long, the list sorts again when it's back. A game that stops to load draws nothing for
        // a moment, and that mustn't count.
        constexpr int64_t AwayMs = 3000;
        // What the mod sets this soon after that is what the list should have been sorted by.
        constexpr int64_t FreshMs = 2000;
    }

    std::vector<browse::AboutLine> browse::LinesOf(const std::string& about)
    {
        // Longer than this, or with punctuation in it, it's a sentence that happens to have a colon.
        constexpr size_t LongestName = 18;
        std::vector<AboutLine> lines;
        for (size_t at = 0; at < about.size();)
        {
            const size_t end = std::min(about.find('\n', at), about.size());
            const std::string line = Trimmed(about.substr(at, end - at));
            at = end + 1;
            if (line.empty())
                continue;
            const size_t colon = line.find(": ");
            if (colon != std::string::npos && colon <= LongestName && line.find_first_of(".,;!?") > colon)
                lines.push_back({Trimmed(line.substr(0, colon)), Trimmed(line.substr(colon + 2))});
            else
                lines.push_back({{}, line});
        }
        return lines;
    }

    Browser::Browser(std::string id, std::string label, std::string help)
        : Feature(std::move(id), std::move(label), std::move(help))
    {
        saved = false;
        preference = true;
    }

    void Browser::Set(std::vector<browse::Entry> list)
    {
        std::scoped_lock guard(offerLock);
        offered = std::move(list);
    }

    void Browser::Sync()
    {
        std::optional<std::vector<browse::Entry>> taken;
        {
            std::scoped_lock guard(offerLock);
            taken.swap(offered);
        }
        if (!taken)
            return;
        const uint64_t key = SelectedEntry() ? SelectedEntry()->key : 0;
        entries = std::move(*taken);
        if (!entries.empty() && Now() < sortUntil)
        {
            sortedBy.clear();
            sortUntil = 0;
        }
        folded.clear();
        folded.reserve(entries.size());
        counts.assign(categories.size(), 0);
        groupRank.clear();
        grouped = false;
        std::vector<std::string> groups;
        for (const auto& entry : entries)
        {
            auto at = std::find(groups.begin(), groups.end(), entry.group);
            if (at == groups.end())
                at = groups.insert(groups.end(), entry.group);
            groupRank.push_back(static_cast<int>(at - groups.begin()));
            grouped |= !entry.group.empty();
            folded.push_back(Fold(entry.name + "\n" + entry.detail + "\n" + entry.tags + "\n" + entry.group));
            if (entry.category >= 0 && entry.category < static_cast<int>(counts.size()))
                ++counts[static_cast<size_t>(entry.category)];
        }
        selected = -1;
        for (int i = 0; i < static_cast<int>(entries.size()); ++i)
            if (key && entries[static_cast<size_t>(i)].key == key)
                selected = i;
        // An empty list can still get its groups, and the player's sort has to last until then.
        if (sort && !entries.empty())
            sort->SetOptions(SortOptions(grouped));
        if (!marks.empty())
        {
            std::unordered_set<uint64_t> kept;
            for (const auto& entry : entries)
                if (marks.contains(entry.key))
                    kept.insert(entry.key);
            marks = std::move(kept);
        }
        MarksChanged();
        dirty = true;
    }

    std::vector<std::string> Browser::SortOptions(bool sections) const
    {
        std::vector<std::string> sorts = {"Name A to Z", "Name Z to A"};
        for (const auto& column : columns)
        {
            sorts.push_back(column.name + " low to high");
            sorts.push_back(column.name + " high to low");
        }
        // Last, so mods can pick the others by number.
        if (sections)
            sorts.push_back("By section");
        return sorts;
    }

    std::string Browser::ValueText() const
    {
        return std::format("{} item{}", entries.size(), entries.size() == 1 ? "" : "s");
    }

    void Browser::Finish()
    {
        using catalog::Make;
        // An entry has no number for a column past these.
        columns.resize(std::min(columns.size(), browse::Entry{}.values.size()));
        search = Make<TextField>(Id() + ".search", "Search", "Matches names and kinds.", [this] { return query; },
            [this](std::string text) { query = Trimmed(std::move(text)); });
        search->blank = true;

        // Starts by section, before the entries say whether they have any, so a saved one loads.
        std::vector<std::string> sorts = SortOptions(true);
        const int last = static_cast<int>(sorts.size()) - 1;
        sort = Make<Choice>(Id() + ".sort", "Sort", "The order of the list.", std::move(sorts), last);
        view = Make<Choice>(Id() + ".view", "View", "A grid of pictures or a list.",
            std::vector<std::string>{"Grid", "List"}, 1);

        if (!states.empty())
        {
            std::vector<std::string> shows = {"All"};
            shows.insert(shows.end(), states.begin(), states.end());
            show = Make<Choice>(Id() + ".show", "Show", "Which ones the list shows.", std::move(shows));
        }

        if (primary.most > 1 || primary.max)
        {
            // Max is one step past the highest count.
            const float most = static_cast<float>(std::max(primary.most, 1));
            amount = Make<Slider>(Id() + ".amount", "Amount", "How many to do it to.", 1.0f,
                primary.max ? most + 1.0f : most, 1.0f, 1.0f, "");
            amount->saved = false;
            amount->preference = true;
            if (primary.max)
                amount->text = [most](float value) { return value > most ? std::string("Max") : std::string(); };
        }
        // The browser's own lock comes first, so a mod only has to lock the browser.
        const auto needs = [this]() -> std::string {
            if (std::string why = Blocked(); !why.empty())
                return why;
            if (!SelectedEntry())
                return "Pick something first";
            return Locked();
        };
        run = Make<Button>(Id() + ".run", primary.label.empty() ? std::string("Use") : primary.label, primary.help,
            [this] { Run(false); });
        run->block = needs;
        run->primary = true;
        if (!primary.confirm.empty())
            run->confirm = primary.confirm;
        run->value = [this] {
            return selecting ? std::format("{} selected", marks.size()) : SelectedEntry() ? SelectedEntry()->name : std::string();
        };
        options = {run};
        if (amount)
            options.push_back(amount);
        options.insert(options.end(), picks.begin(), picks.end());
        if (secondary.run)
        {
            runSecond = Make<Button>(Id() + ".second", secondary.label, secondary.help, [this] { Run(true); });
            runSecond->block = needs;
            runSecond->confirm = secondary.confirm;
            options.push_back(runSecond);
        }
        if (CanSelect())
        {
            selectSeveral = Make<Button>(Id() + ".several", "Select Several", "To do one thing to all of them",
                [this] { SetSelecting(!selecting); });
            selectSeveral->hidden = [this] { return entries.empty(); };
            selectAll = Make<Button>(Id() + ".mark", "Select All", "Everything the list shows now", [this] { MarkShown(); });
            selectAll->block = [this]() -> std::string { return Shown().empty() ? "Nothing is shown" : std::string(); };
            selectNone = Make<Button>(Id() + ".unmark", "Clear", "Nothing stays selected", [this] { ClearMarks(); });
            selectNone->block = [this]() -> std::string { return marks.empty() ? "Nothing is selected" : std::string(); };
            selectAll->hidden = selectNone->hidden = [this] { return !selecting; };
            options.insert(options.end(), {selectSeveral, selectAll, selectNone});
        }
        for (size_t i = 0; i < bulk.size(); ++i)
        {
            if (!bulk[i].run)
                continue;
            // The button flashes its own result, and it doesn't exist until Make returns.
            const auto self = std::make_shared<Button*>(nullptr);
            Button* button = Make<Button>(std::format("{}.bulk.{}", Id(), i), bulk[i].label, bulk[i].help, [this, i, self] {
                std::vector<browse::Entry> list;
                for (const int entry : Shown())
                    list.push_back(entries[static_cast<size_t>(entry)]);
                if (*self)
                    (*self)->Work();
                game::Post([row = *self, list = std::move(list), count = Count(), job = bulk[i].run] {
                    const browse::Outcome outcome = job(list, count);
                    if (row && !outcome.pending)
                        row->Flash(outcome.text, outcome.failed);
                });
            });
            *self = button;
            button->block = [this]() -> std::string { return Shown().empty() ? "Nothing is shown" : std::string(); };
            button->confirm = bulk[i].confirm;
            extras.push_back(button);
        }
        options.insert(options.end(), extras.begin(), extras.end());
        for (Feature* row : {static_cast<Feature*>(search), static_cast<Feature*>(sort), static_cast<Feature*>(view),
                 static_cast<Feature*>(show)})
        {
            if (!row)
                continue;
            row->preference = true;
            row->saved = row == sort || row == view;
        }
    }

    const std::vector<browse::Entry>& Browser::Entries() const
    {
        return entries;
    }

    void Browser::Refilter()
    {
        const int sortIndex = sort ? sort->Index() : 0;
        const std::string wanted = Fold(query);
        const int state = State();
        if (!dirty && sortIndex == lastSort && wanted == lastQuery && category == lastCategory && state == lastState)
            return;
        if (sortIndex != lastSort || wanted != lastQuery || category != lastCategory || state != lastState)
            sortedBy.clear();
        dirty = false;
        lastSort = sortIndex;
        lastQuery = wanted;
        lastCategory = category;
        lastState = state;

        shown.clear();
        for (int i = 0; i < static_cast<int>(entries.size()); ++i)
        {
            const auto& entry = entries[static_cast<size_t>(i)];
            if (category >= 0 && entry.category != category)
                continue;
            if (state >= 0 && entry.state != state)
                continue;
            if (!wanted.empty() && folded[static_cast<size_t>(i)].find(wanted) == std::string::npos)
                continue;
            shown.push_back(i);
        }
        for (const int i : shown)
            sortedBy.try_emplace(entries[static_cast<size_t>(i)].key, entries[static_cast<size_t>(i)].values);
        const int by = SortBy();
        const bool down = Descending();
        const bool sections = Grouped();
        std::stable_sort(shown.begin(), shown.end(), [&](int a, int b) {
            // Sections in the mod's order.
            if (sections && groupRank[static_cast<size_t>(a)] != groupRank[static_cast<size_t>(b)])
                return groupRank[static_cast<size_t>(a)] < groupRank[static_cast<size_t>(b)];
            const auto& left = entries[static_cast<size_t>(a)];
            const auto& right = entries[static_cast<size_t>(b)];
            if (by > 0 && by <= static_cast<int>(left.values.size()))
            {
                const float x = sortedBy.at(left.key)[static_cast<size_t>(by - 1)];
                const float y = sortedBy.at(right.key)[static_cast<size_t>(by - 1)];
                if (x != y)
                    return down ? x > y : x < y;
            }
            const int order = folded[static_cast<size_t>(a)].compare(folded[static_cast<size_t>(b)]);
            return by == 0 && down ? order > 0 : order < 0;
        });
    }

    const std::vector<int>& Browser::Shown()
    {
        const int64_t now = Now();
        if (now - listedAt > AwayMs)
        {
            sortedBy.clear();
            sortUntil = now + FreshMs;
            dirty = true;
        }
        listedAt = now;
        Refilter();
        const auto* entry = SelectedEntry();
        selectedKey = entry ? entry->key : 0;
        return shown;
    }

    uint64_t Browser::SelectedKey() const
    {
        return Listed() ? selectedKey.load() : 0;
    }

    bool Browser::Listed() const
    {
        const int64_t at = listedAt;
        return at && Now() - at < 1000;
    }

    int Browser::CountIn(int which) const
    {
        if (which < 0)
            return static_cast<int>(entries.size());
        return which < static_cast<int>(counts.size()) ? counts[static_cast<size_t>(which)] : 0;
    }

    int Browser::State() const
    {
        return show ? show->Index() - 1 : -1;
    }

    int Browser::CountInState(int state) const
    {
        return static_cast<int>(std::ranges::count(entries, state, &browse::Entry::state));
    }

    std::string Browser::Format(int column, float value) const
    {
        if (column < 0 || column >= static_cast<int>(columns.size()))
            return std::format("{:g}", value);
        const browse::Column& which = columns[static_cast<size_t>(column)];
        return which.text ? which.text(value) : std::format("{:g}{}", value, which.unit);
    }

    bool Browser::Grouped() const
    {
        return grouped && sort && sort->Index() == sort->Count() - 1;
    }

    const std::string& Browser::GroupOf(int entry) const
    {
        static const std::string none;
        return entry >= 0 && entry < static_cast<int>(entries.size()) ? entries[static_cast<size_t>(entry)].group : none;
    }

    std::string Browser::NoteOf(const browse::Entry& entry) const
    {
        const bool known = entry.category >= 0 && entry.category < static_cast<int>(categories.size()) &&
                           categories[static_cast<size_t>(entry.category)].name == entry.group;
        if (entry.group.empty() || known || Grouped())
            return entry.detail;
        return entry.detail.empty() ? entry.group : entry.group + "  \xC2\xB7  " + entry.detail;
    }

    int Browser::Category() const
    {
        return category;
    }

    void Browser::SetCategory(int which)
    {
        category = std::clamp(which, -1, static_cast<int>(categories.size()) - 1);
    }

    bool Browser::StepCategory(int direction)
    {
        const int next = category + direction;
        if (next < -1 || next >= static_cast<int>(categories.size()))
            return false;
        category = next;
        return true;
    }

    std::string Browser::Query() const
    {
        return query;
    }

    int Browser::SortBy() const
    {
        const int by = sort ? sort->Index() / 2 : 0;
        return by <= static_cast<int>(columns.size()) ? by : 0;
    }

    const std::string& Browser::SortName() const
    {
        static const std::string name = "Name";
        static const std::string section = "Section";
        if (Grouped())
            return section;
        const int by = SortBy() - 1;
        return by >= 0 && by < static_cast<int>(columns.size()) ? columns[static_cast<size_t>(by)].name : name;
    }

    bool Browser::Descending() const
    {
        return sort && sort->Index() % 2 == 1;
    }

    bool Browser::Grid() const
    {
        return !view || view->Index() == 0;
    }

    int Browser::Selected() const
    {
        return selected;
    }

    void Browser::Select(int entry)
    {
        selected = entry >= 0 && entry < static_cast<int>(entries.size()) ? entry : -1;
    }

    const browse::Entry* Browser::SelectedEntry() const
    {
        return selected >= 0 ? &entries[static_cast<size_t>(selected)] : nullptr;
    }

    std::string Browser::Locked() const
    {
        const auto* entry = SelectedEntry();
        return entry && lock ? lock(*entry) : std::string();
    }

    std::vector<Feature*> Browser::More() const
    {
        const auto* entry = SelectedEntry();
        return entry && more && !selecting ? more(*entry) : std::vector<Feature*>();
    }

    int Browser::Count() const
    {
        if (!amount)
            return 1;
        const int count = static_cast<int>(amount->Value());
        return primary.max && count > std::max(primary.most, 1) ? browse::Max : count;
    }

    void Browser::Run(bool second)
    {
        if (selecting)
        {
            RunMarked(second);
            return;
        }
        const auto* entry = SelectedEntry();
        const browse::Action& action = second ? secondary : primary;
        Feature* row = second ? static_cast<Feature*>(runSecond) : static_cast<Feature*>(run);
        if (!entry || !action.run || !Locked().empty() || (row && row->Working()))
            return;
        MarkPressed();
        if (row)
            row->Work();
        game::Post([row, copy = *entry, count = Count(), job = action.run] {
            const browse::Outcome outcome = job(copy, count);
            if (row && !outcome.pending)
                row->Flash(outcome.text, outcome.failed);
        });
    }

    bool Browser::CanSelect() const
    {
        return (primary.run && primary.many) || (secondary.run && secondary.many);
    }

    bool Browser::Selecting() const
    {
        return selecting;
    }

    void Browser::SetSelecting(bool on)
    {
        if (on == selecting || !CanSelect() || !run)
            return;
        selecting = on;
        selectSeveral->SetLabel(on ? "Stop Selecting" : "Select Several");
        marks.clear();
        lastMarked = 0;
        for (const bool second : {false, true})
        {
            Button* button = second ? runSecond : run;
            if (!button)
                continue;
            Aside& aside = asides[second];
            if (on)
            {
                aside.block = std::exchange(button->block, [this, second] { return WhyNoneMarked(second); });
                aside.ask = std::exchange(button->ask, nullptr);
                aside.confirm = button->confirm;
            }
            else
            {
                button->block = std::move(aside.block);
                button->ask = std::move(aside.ask);
                button->confirm = std::move(aside.confirm);
            }
        }
        MarksChanged();
    }

    bool Browser::Marked(int entry) const
    {
        return !marks.empty() && entry >= 0 && entry < static_cast<int>(entries.size()) &&
               marks.contains(entries[static_cast<size_t>(entry)].key);
    }

    void Browser::Mark(int entry, bool on)
    {
        if (!selecting || entry < 0 || entry >= static_cast<int>(entries.size()))
            return;
        lastMarked = entries[static_cast<size_t>(entry)].key;
        if (on)
            marks.insert(lastMarked);
        else
            marks.erase(lastMarked);
        MarksChanged();
    }

    void Browser::MarkTo(int entry)
    {
        const auto& list = Shown();
        const auto to = std::ranges::find(list, entry);
        if (!selecting || to == list.end())
            return;
        auto from = std::ranges::find_if(list, [this](int at) {
            return lastMarked ? entries[static_cast<size_t>(at)].key == lastMarked : at == selected;
        });
        if (from == list.end())
            from = to;
        for (auto at = std::min(from, to); at <= std::max(from, to); ++at)
            marks.insert(entries[static_cast<size_t>(*at)].key);
        // Another one picks from the same end, like in a file list.
        lastMarked = entries[static_cast<size_t>(*from)].key;
        MarksChanged();
    }

    void Browser::MarkShown()
    {
        if (!selecting)
            return;
        for (const int entry : Shown())
            marks.insert(entries[static_cast<size_t>(entry)].key);
        MarksChanged();
    }

    void Browser::ClearMarks()
    {
        marks.clear();
        lastMarked = 0;
        MarksChanged();
    }

    int Browser::MarkCount() const
    {
        return static_cast<int>(marks.size());
    }

    std::vector<int> Browser::MarkedEntries() const
    {
        std::vector<int> marked;
        for (int i = 0; i < static_cast<int>(entries.size()); ++i)
            if (Marked(i))
                marked.push_back(i);
        return marked;
    }

    void Browser::MarksChanged()
    {
        for (Aside& aside : asides)
            aside.askedAt = 0;
        if (!selecting)
            return;
        run->confirm = AskForMarked(false);
        if (runSecond)
            runSecond->confirm = AskForMarked(true);
    }

    std::string Browser::WhyNot(int entry, const Aside& aside)
    {
        // A mod's lock on the button asks about the selected entry.
        const int before = std::exchange(selected, entry);
        std::string why = aside.block ? aside.block() : std::string();
        selected = before;
        return why;
    }

    std::string Browser::WhyNoneMarked(bool second)
    {
        constexpr int64_t KeptFor = 250;
        if (std::string why = Blocked(); !why.empty())
            return why;
        if (!(second ? secondary : primary).many)
            return "Only works on one at a time";
        if (marks.empty())
            return "Select something first";
        Aside& aside = asides[second];
        if (aside.askedAt && Now() - aside.askedAt < KeptFor)
            return aside.why;
        aside.askedAt = Now();
        aside.why.clear();
        for (const int entry : MarkedEntries())
        {
            std::string why = WhyNot(entry, aside);
            if (why.empty())
            {
                aside.why.clear();
                break;
            }
            if (aside.why.empty())
                aside.why = std::move(why);
        }
        return aside.why;
    }

    std::string Browser::AskForMarked(bool second) const
    {
        // A slip with this many is worth a question, even for an action that has none.
        constexpr size_t Lots = 20;
        const std::string& confirm = (second ? secondary : primary).confirm;
        if (marks.size() < 2 || (confirm.empty() && marks.size() <= Lots))
            return confirm;
        const std::string all = std::format("This is for the {} you selected.", marks.size());
        return confirm.empty() ? all : all + " " + confirm;
    }

    void Browser::RunMarked(bool second)
    {
        // How long one tick may work, so a long list doesn't freeze the game.
        constexpr int64_t TickMs = 8;
        struct Work
        {
            Button* row;
            std::function<browse::Outcome(const browse::Entry&, int)> job;
            int count;
            std::vector<browse::Entry> list;
            size_t next = 0;
            int done = 0;
            int failed = 0;
            std::string why;
            std::string said;
        };
        const browse::Action& action = second ? secondary : primary;
        Button* row = second ? runSecond : run;
        if (!row || !action.run || row->Working() || !WhyNoneMarked(second).empty())
            return;
        const auto work = std::make_shared<Work>(Work{row, action.run, Count(), {}});
        for (const int entry : MarkedEntries())
        {
            if (std::string why = WhyNot(entry, asides[second]); why.empty())
                work->list.push_back(entries[static_cast<size_t>(entry)]);
            else if (work->failed++ == 0)
                work->why = std::move(why);
        }
        if (work->list.empty())
            return;
        MarkPressed();
        row->Work();
        struct Step
        {
            static void Take(const std::shared_ptr<Work>& work)
            {
                const int64_t until = Now() + TickMs;
                do
                {
                    const browse::Outcome outcome = work->job(work->list[work->next++], work->count);
                    if (outcome.failed && work->failed++ == 0)
                        work->why = outcome.text;
                    if (!outcome.failed)
                    {
                        ++work->done;
                        work->said = outcome.text;
                    }
                } while (work->next < work->list.size() && Now() < until);
                if (work->next < work->list.size())
                {
                    work->row->Work();
                    game::Post([work] { Take(work); });
                    return;
                }
                std::string text = work->done == 1 && !work->failed ? work->said
                                   : work->failed == 0               ? std::format("{} done", work->done)
                                   : work->done == 0                 ? work->why
                                                                     : std::format("{} done, {} not", work->done, work->failed);
                if (work->done && work->failed && !work->why.empty())
                    text += ". " + work->why;
                work->row->Flash(std::move(text), work->done == 0);
            }
        };
        game::Post([work] { Step::Take(work); });
    }

    void Browser::ClearFilters()
    {
        category = -1;
        query.clear();
        if (show)
            show->Pick(0);
    }
}
