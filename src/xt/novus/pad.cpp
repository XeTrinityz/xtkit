#define IMGUI_DEFINE_MATH_OPERATORS
#include "xt/novus/pad.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <imgui.h>

#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/input/actions.h"
#include "xt/input/pad.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/novus/anim.h"
#include "xt/novus/browse.h"
#include "xt/novus/brand.h"
#include "xt/novus/chrome.h"
#include "xt/novus/color.h"
#include "xt/novus/icons.h"
#include "xt/novus/look.h"
#include "xt/novus/notify.h"
#include "xt/novus/panels/common.h"
#include "xt/novus/prompts.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"
#include "xt/ui/gameart.h"
#include "xt/ui/thumbs.h"

namespace xt::novus::pad
{
    namespace
    {
        using input::Action;
        using prompts::Hint;
        using prompts::Prompt;
        using render::Face;
        using render::Weight;

        // Sizes in reference pixels at 1080p. Bigger than the keyboard and mouse layout's, since a pad is read from
        // further away.
        constexpr float SheetWidth = 560;
        constexpr float Gutter = 24;
        constexpr float HeaderHeight = 72;
        constexpr float CrumbHeight = 44;
        constexpr float ToolbarHeight = 44;
        constexpr float ToolbarGap = 12;
        constexpr float CategoryHeight = 32;
        constexpr float CardPad = 12;
        constexpr float CardGap = 16;
        constexpr float SectionHead = 56;
        constexpr float RowHeight = 64;
        constexpr float PromptHeight = 28;
        constexpr float ValueSize = 17;
        constexpr float TitleSize = 24;
        constexpr float CardTitleSize = 20;
        constexpr float CaptionSize = 15;
        constexpr float PromptLabelSize = 16;
        constexpr float ArtSize = 30;
        constexpr float SearchHeight = 48;
        constexpr float TabHeight = 28;
        // The round button on a row that runs.
        constexpr float RunSize = 32;
        // How far up from the bottom a list that goes on fades.
        constexpr float FadeHeight = 40;
        // As wide as a card heading's tile, which a row's picture sits under.
        constexpr float ArtColumn = 34;

        enum class Kind
        {
            Home,
            Tab,
            Sub,
            // A choice's options, to pick one outright.
            Pick,
            // A tab that's one big browser.
            Browse,
            // Every row that has the words the player searched the menu for.
            Find,
        };

        struct Level
        {
            Kind kind = Kind::Home;
            int page = 0;
            int tab = 0;
            // The row whose own options this level lists.
            xt::Feature* of = nullptr;
            int focus = 0;
            // In a browser, which toolbar button has the focus, or -1 when it's on the entries. 0 at the top is its search.
            int bar = -1;
            // The row the focus was last on. Only compared, since the row may be gone.
            const xt::Feature* held = nullptr;
            // How far the list is scrolled. Each level keeps its own, so stepping back finds the list where it was.
            float scroll = 0;
        };

        std::vector<Level> stack;
        // Where the focus was in each tab, so coming back to one lands on the same row.
        std::unordered_map<int, int> tabFocus;
        // The tab each page was last on, which is the one it opens on.
        std::unordered_map<int, int> lastTab;
        // What the player searched the menu for.
        std::string findQuery;
        bool wasOpen = false;
        // The welcome is showing.
        bool welcoming = false;

        xt::Feature* WelcomeRow()
        {
            static xt::Feature* const row = catalog::Find("settings.menu.welcome");
            return row;
        }
        double clock = 0;

        // Asks before a button whose change stays in the save.
        struct Confirm
        {
            xt::Button* row = nullptr;
            bool sure = false;
            // The Sub level to close once it's answered, when the button was one of a row's options.
            bool closeSub = false;
        };
        Confirm confirm;

        // The on-screen keyboard, open over the sheet while a line of text is typed.
        struct Typing
        {
            xt::TextField* row = nullptr;
            // Set while a slider's number is typed, on the number pad.
            const xt::Slider* slider = nullptr;
            std::string text;
            int keyRow = 1;
            int keyColumn = 0;
            bool shift = false;
            bool closeSub = false;
        };
        Typing typing;

        // ---------------------------------------------------------------- what a level lists

        // One line of a level: a section's heading, or something that can take focus.
        struct Entry
        {
            const catalog::Section* section = nullptr;
            int page = -1;
            int tab = -1;
            xt::Feature* row = nullptr;
            bool focusable = false;
            // Starts a new card.
            bool cardStart = false;
            // Which option, in a Pick level.
            int option = -1;
            // A small heading with no section behind it.
            const char* heading = nullptr;
        };

        // The pad is read from a couch, so its size follows the screen's height and not the desktop's DPI. The menu
        // scale goes on top.
        float padScale = 1;

        float S(float reference)
        {
            return reference * padScale;
        }

        bool Opens(const xt::Feature* row)
        {
            return dynamic_cast<const xt::Group*>(row) || (dynamic_cast<const xt::Readout*>(row) && !row->options.empty());
        }

        // An option that holds a value changes in place. A button, a text field or a group runs and moves on.
        bool HoldsValue(const xt::Feature* option)
        {
            return !dynamic_cast<const xt::Button*>(option) && !dynamic_cast<const xt::TextField*>(option) &&
                   !dynamic_cast<const xt::Group*>(option);
        }

        // A row the player can act on. A choice whose options haven't come in yet shows a dash and does nothing.
        bool Usable(const xt::Feature* row)
        {
            const auto choice = dynamic_cast<const xt::Choice*>(row);
            return row && row->Blocked().empty() && (!choice || choice->Count() > 0);
        }

        const std::string& SelectedOf(const xt::Choice* choice)
        {
            static const std::string none = "--";
            return choice->Count() > 0 ? choice->Selected() : none;
        }

        // A job that's been running long enough to say so. Most are done at once, and a spinner for those would only
        // flicker.
        bool Busy(const xt::Feature* row)
        {
            return row->Working() && row->SincePressed() > 0.15f;
        }

        bool Focusable(const xt::Feature* row)
        {
            return !dynamic_cast<const xt::Readout*>(row) || !row->options.empty();
        }

        bool Hidden(xt::Feature* row)
        {
            row->Sync();
            return row->hidden && row->hidden();
        }

        // One of a browser's buttons for the whole list, not for the entry.
        bool Extra(const xt::Browser* browser, const xt::Feature* row)
        {
            return browser && row &&
                   (std::ranges::find(browser->extras, row) != browser->extras.end() || row == browser->selectSeveral ||
                       row == browser->selectAll || row == browser->selectNone);
        }

        // One of a browser's choices for the whole list, like where an added item goes.
        bool WholeListPick(const xt::Browser* browser, const xt::Feature* row)
        {
            return browser && std::ranges::find(browser->picks, row) != browser->picks.end();
        }

        // A browser's choices for the whole list that show right now.
        std::vector<xt::Choice*> PicksOf(const xt::Browser& browser)
        {
            std::vector<xt::Choice*> picks;
            for (xt::Choice* pick : browser.picks)
                if (!Hidden(pick))
                    picks.push_back(pick);
            return picks;
        }

        // The rows the mod gives for the selected entry alone, like a stack's count. Asked once a frame, since the mod
        // makes the list each time.
        const std::vector<xt::Feature*>& MoreOf(const xt::Browser* browser)
        {
            static std::vector<xt::Feature*> rows;
            static const xt::Browser* of = nullptr;
            static int selected = -1;
            static int frame = -1;
            static bool selecting = false;
            if (frame != ImGui::GetFrameCount() || of != browser || selected != browser->Selected() || selecting != browser->Selecting())
            {
                frame = ImGui::GetFrameCount();
                of = browser;
                selected = browser->Selected();
                selecting = browser->Selecting();
                rows = browser->More();
                std::erase(rows, nullptr);
            }
            return rows;
        }

        // Whether a browser's More has anything the list doesn't: the entry's longer text, a row of its own, or an
        // option past the main action, which A already runs. The entry's own options need an entry, the rest don't.
        bool HasMore(const xt::Browser* browser)
        {
            const browse::Entry* entry = browser->SelectedEntry();
            if (entry && !entry->about.empty() && !browser->Selecting())
                return true;
            if (std::ranges::any_of(MoreOf(browser), [](xt::Feature* row) { return !Hidden(row); }))
                return true;
            return std::ranges::any_of(browser->options, [&](xt::Feature* option) {
                return option != browser->run && !Hidden(option) &&
                       (entry || Extra(browser, option) || WholeListPick(browser, option));
            });
        }

        // A lone category only gives the list its glyph and hue, and an empty list has nothing in any. There's nothing to
        // step through or to name.
        bool Categorised(const xt::Browser* browser)
        {
            return browser && browser->categories.size() > 1 && !browser->Entries().empty();
        }

        // The categories LB and RB stop at, with -1 for all of them first. One with nothing in it leads to an empty
        // list, so it's left out unless it's the one picked, the same as in the other layout.
        std::vector<int> CategoriesOf(const xt::Browser& browser)
        {
            std::vector<int> listed{-1};
            for (int i = 0; i < static_cast<int>(browser.categories.size()); ++i)
                if (browser.CountIn(i) > 0 || browser.Category() == i)
                    listed.push_back(i);
            return listed;
        }

        // A browser's toolbar cells, left to right. The states filter sits beside the search when the browser has one.
        std::vector<xt::Feature*> BarOf(const xt::Browser& browser)
        {
            std::vector<xt::Feature*> cells{browser.search};
            if (browser.show)
                cells.push_back(browser.show);
            cells.push_back(browser.sort);
            cells.push_back(browser.view);
            return cells;
        }

        // Whether left and right set how many the browser's action does: on an entry, when the action takes a count.
        bool CountsHere(const xt::Browser& browser)
        {
            return browser.amount && browser.SelectedEntry() && browser.amount->Blocked().empty();
        }

        // Whether Y has a search, a category or a state to clear.
        bool Filtered(const xt::Browser& browser)
        {
            return !browser.Query().empty() || browser.Category() >= 0 || browser.State() >= 0;
        }

        // The word for what Y does to a row right now, or null when it would change nothing.
        const char* ResetWord(const xt::Feature* row)
        {
            if (!row || !row->Blocked().empty())
                return nullptr;
            if (const auto field = dynamic_cast<const xt::TextField*>(row))
                return field->blank && !field->ValueText().empty() ? "Clear" : nullptr;
            return row->IsDefault() ? nullptr : "Reset";
        }

        int OnIn(const catalog::Tab& tab)
        {
            int count = 0;
            for (const auto& section : tab.sections)
                for (const xt::Feature* row : section.rows)
                    count += look::IsOn(row);
            return count;
        }

        int OnIn(const catalog::Page& page)
        {
            int count = 0;
            for (const auto& tab : page.tabs)
                count += OnIn(tab);
            return count;
        }

        // The cards the menu search finds, each with only the rows that match and named with where it lives. Made once
        // a frame, so the cards stay put for everything that frame lists.
        const std::vector<catalog::Section>& Found()
        {
            static std::vector<catalog::Section> found;
            static std::string query;
            static int frame = -1;
            if (frame == ImGui::GetFrameCount() && query == findQuery)
                return found;
            frame = ImGui::GetFrameCount();
            query = findQuery;
            found.clear();
            for (const auto& page : catalog::Pages())
                for (const auto& tab : page.tabs)
                {
                    const auto take = [&](const catalog::Section& section) {
                        catalog::Section card = section;
                        // A row counts when one of its options does, the same as in the other layout's search.
                        const auto matches = [](const xt::Feature* row) {
                            return panels::Matches(row->Label(), query) || panels::Matches(row->Help(), query);
                        };
                        // A card whose own name matches is found whole.
                        if (!panels::Matches(section.heading, query))
                            std::erase_if(card.rows, [&](const xt::Feature* row) {
                                return !matches(row) && std::ranges::none_of(row->options, matches);
                            });
                        if (card.rows.empty())
                            return;
                        // The tab comes first, or the page when the tab's name would only repeat the card's.
                        const bool repeats = page.tabs.size() < 2 || tab.name == section.heading;
                        card.heading = (repeats ? page.name : tab.name) + "  \xE2\x80\xBA  " + section.heading;
                        found.push_back(std::move(card));
                    };
                    for (const auto& section : tab.sections)
                        take(section);
                    if (tab.more)
                        for (const auto& section : tab.more())
                            take(section);
                }
            return found;
        }

        std::vector<Entry> EntriesOf(const Level& level)
        {
            const auto& pages = catalog::Pages();
            std::vector<Entry> entries;
            const auto add = [&](const catalog::Section& section) {
                bool headed = false;
                const auto take = [&](xt::Feature* row) {
                    if (Hidden(row))
                        return;
                    if (!headed)
                        entries.push_back({&section, level.page, level.tab, nullptr, false, true});
                    headed = true;
                    entries.push_back({&section, level.page, level.tab, row, Focusable(row), false});
                };
                // A pad can't reach the header, so a card's mode is its first row.
                if (section.mode)
                    take(section.mode);
                for (xt::Feature* row : section.rows)
                    take(row);
            };
            switch (level.kind)
            {
            case Kind::Find:
                for (const auto& section : Found())
                    add(section);
                break;
            case Kind::Home:
                for (int i = 0; i < static_cast<int>(pages.size()); ++i)
                    entries.push_back({nullptr, i, -1, nullptr, true, i == 0});
                break;
            case Kind::Tab:
            {
                if (pages[level.page].tabs.empty())
                    break;
                const auto& tab = pages[level.page].tabs[level.tab];
                for (const auto& section : tab.sections)
                    add(section);
                if (tab.more)
                    for (const auto& section : tab.more())
                        add(section);
                break;
            }
            case Kind::Pick:
                if (const auto choice = dynamic_cast<const xt::Choice*>(level.of))
                    for (int i = 0; i < choice->Count(); ++i)
                    {
                        Entry entry{nullptr, level.page, level.tab, nullptr, true, i == 0};
                        entry.option = i;
                        entries.push_back(entry);
                    }
                break;
            case Kind::Sub:
            {
                const auto browser = dynamic_cast<const xt::Browser*>(level.of);
                std::vector<xt::Feature*> rows = level.of->options;
                // The entry's own rows go with its actions, before anything for the whole list. A choice is what an action
                // goes by, like who gets a job, so it comes before the second one.
                if (browser && browser->SelectedEntry())
                    for (xt::Feature* row : MoreOf(browser))
                    {
                        const bool choice = dynamic_cast<const xt::Choice*>(row) != nullptr;
                        rows.insert(std::ranges::find_if(rows, [&](const xt::Feature* option) {
                            return Extra(browser, option) || (choice && option == browser->runSecond);
                        }), row);
                    }
                bool whole = false;
                for (xt::Feature* option : rows)
                {
                    if (Hidden(option))
                        continue;
                    const bool extra = Extra(browser, option);
                    // With nothing picked the entry's own actions have nothing to act on. A choice for the whole list
                    // still does.
                    if (browser && !extra && !WholeListPick(browser, option) && !browser->SelectedEntry() && !browser->Selecting())
                        continue;
                    // The buttons for the whole list get a card and a heading of their own, apart from the entry's.
                    if (extra && !whole)
                    {
                        Entry heading{nullptr, level.page, level.tab, nullptr, false, true};
                        heading.heading = "Whole list";
                        entries.push_back(heading);
                        whole = true;
                    }
                    entries.push_back({nullptr, level.page, level.tab, option, Focusable(option), entries.empty()});
                }
                break;
            }
            }
            return entries;
        }

        // The index of the n-th focusable entry, or -1.
        int EntryOfFocus(const std::vector<Entry>& entries, int focus)
        {
            int seen = 0;
            for (int i = 0; i < static_cast<int>(entries.size()); ++i)
                if (entries[static_cast<size_t>(i)].focusable && seen++ == focus)
                    return i;
            return -1;
        }

        int FocusCount(const std::vector<Entry>& entries)
        {
            return static_cast<int>(std::count_if(entries.begin(), entries.end(), [](const Entry& e) { return e.focusable; }));
        }

        // ---------------------------------------------------------------- moving through the stack

        xt::Browser* BrowserOf(int page, int tab)
        {
            const auto& tabs = catalog::Pages()[page].tabs;
            return tab >= 0 && tab < static_cast<int>(tabs.size()) ? tabs[tab].browser : nullptr;
        }

        int TabKey(int page, int tab)
        {
            return page * 1024 + tab;
        }

        // The level a tab opens as. A browser keeps its own place through its selection.
        Level TabLevel(int page, int tab)
        {
            lastTab[page] = tab;
            if (BrowserOf(page, tab))
                return {Kind::Browse, page, tab, nullptr, 0};
            const auto kept = tabFocus.find(TabKey(page, tab));
            return {Kind::Tab, page, tab, nullptr, kept != tabFocus.end() ? kept->second : 0};
        }

        // The line the menu search is typed in, empty each time. It isn't in the catalog, so it's never listed or saved.
        xt::TextField* FindRow()
        {
            static xt::TextField row(
                "menu.find", "Search", "Finds rows by name, on every page.", [] { return std::string(); },
                [](std::string text) {
                    findQuery = std::move(text);
                    if (stack.empty() || stack.back().kind != Kind::Find)
                        stack.push_back({Kind::Find, 0, 0, nullptr, 0});
                    stack.back().focus = 0;
                });
            return &row;
        }

        // A page opens straight on the tab it was last on.
        void PushPage(int page)
        {
            const int tabs = static_cast<int>(catalog::Pages()[page].tabs.size());
            if (tabs < 1)
                return;
            const auto kept = lastTab.find(page);
            stack.push_back(TabLevel(page, kept != lastTab.end() ? std::min(kept->second, tabs - 1) : 0));
        }

        // The chain of levels down to a page's tab, as if the player had stepped in from the top.
        void RebuildTo(int page, int tab)
        {
            stack.clear();
            if (catalog::Pages().size() > 1)
                stack.push_back({Kind::Home, 0, 0, nullptr, page});
            stack.push_back(TabLevel(page, tab));
        }

        void Root()
        {
            stack.clear();
            const auto& pages = catalog::Pages();
            if (pages.size() > 1)
                stack.push_back({Kind::Home, 0, 0, nullptr, 0});
            else if (!pages.empty())
                PushPage(0);
        }

        // Keeps every level pointing at something that's still there.
        void Settle()
        {
            const auto& pages = catalog::Pages();
            if (pages.empty())
            {
                stack.clear();
                return;
            }
            if (stack.empty())
                Root();
            for (size_t i = 0; i < stack.size(); ++i)
            {
                Level& level = stack[i];
                level.page = std::clamp(level.page, 0, static_cast<int>(pages.size()) - 1);
                const int tabs = static_cast<int>(pages[level.page].tabs.size());
                level.tab = std::clamp(level.tab, 0, std::max(tabs - 1, 0));
                // A row whose options are open went away, like a spot that was deleted.
                if ((level.kind == Kind::Sub || level.kind == Kind::Pick) && (!level.of || Hidden(level.of)))
                {
                    stack.resize(i);
                    break;
                }
                // A browser's More with nothing left to list closes too, like after its entry was removed.
                if (const auto browser = level.kind == Kind::Sub ? dynamic_cast<const xt::Browser*>(level.of) : nullptr;
                    browser && !HasMore(browser))
                {
                    stack.resize(i);
                    break;
                }
            }
            if (stack.empty())
                Root();
            Level& top = stack.back();
            xt::Browser* browser = top.kind == Kind::Browse ? BrowserOf(top.page, top.tab) : nullptr;
            const int count = browser ? static_cast<int>(browser->Shown().size()) : FocusCount(EntriesOf(top));
            top.focus = std::clamp(top.focus, 0, std::max(count - 1, 0));
        }

        // The focus moves with the browser's selection when the list was set again in another order, or when the other
        // layout picked something.
        void FollowSelection()
        {
            if (stack.empty() || stack.back().kind != Kind::Browse || stack.back().bar >= 0)
                return;
            Level& top = stack.back();
            xt::Browser* browser = BrowserOf(top.page, top.tab);
            if (!browser || browser->Selected() < 0)
                return;
            const auto& shown = browser->Shown();
            if (const auto at = std::ranges::find(shown, browser->Selected()); at != shown.end())
                top.focus = static_cast<int>(at - shown.begin());
        }

        // The entry with focus is the browser's selection, so the strip and the actions follow it. Only while this layout
        // is up, since the other one has its own way to pick.
        void SelectFocused()
        {
            const Level* top = stack.empty() ? nullptr : &stack.back();
            xt::Browser* browser = top && top->kind == Kind::Browse ? BrowserOf(top->page, top->tab) : nullptr;
            if (!browser)
                return;
            const auto& shown = browser->Shown();
            browser->Select(!shown.empty() && top->bar < 0 ? shown[static_cast<size_t>(top->focus)] : -1);
        }

        // The focus stays on its row when the list changes around it, like a stack above it that's used up. Otherwise
        // the same press would land on whatever moved into its place.
        void FollowRow()
        {
            if (stack.empty() || !stack.back().held)
                return;
            Level& top = stack.back();
            const auto entries = EntriesOf(top);
            if (const int at = EntryOfFocus(entries, top.focus); at >= 0 && entries[static_cast<size_t>(at)].row == top.held)
                return;
            int focus = 0;
            for (const Entry& entry : entries)
            {
                if (!entry.focusable)
                    continue;
                if (entry.row == top.held)
                {
                    top.focus = focus;
                    return;
                }
                ++focus;
            }
        }

        void HoldRow()
        {
            if (stack.empty())
                return;
            Level& top = stack.back();
            const auto entries = EntriesOf(top);
            const int at = EntryOfFocus(entries, top.focus);
            top.held = at >= 0 ? entries[static_cast<size_t>(at)].row : nullptr;
        }

        // LB or RB was pressed at the end of a page's tabs, and another press goes on to the next page.
        struct Leaving
        {
            int from = -1;
            int to = -1;
            int direction = 0;
            double until = 0;
        };
        Leaving leaving;

        // Presses closer together than this are a run through the tabs, and a run never leaves the page.
        constexpr double RunGap = 0.35;
        constexpr double LeavingSeconds = 3.0;

        bool Asking()
        {
            const Level& top = stack.back();
            return (top.kind == Kind::Tab || top.kind == Kind::Browse) && leaving.from == top.page && ImGui::GetTime() < leaving.until;
        }

        // LB and RB walk a page's tabs. Past either end the first press says which page is next, and one more goes there.
        void StepRing(int direction)
        {
            const auto& pages = catalog::Pages();
            Level& top = stack.back();
            const int pageCount = static_cast<int>(pages.size());
            static double steppedAt = -RunGap;
            const double now = ImGui::GetTime();
            const bool run = now - std::exchange(steppedAt, now) < RunGap;
            const bool asked = Asking() && leaving.direction == direction;
            leaving = {};
            if (top.kind == Kind::Browse)
            {
                // LB and RB step the browser's categories first, and past either end go on to the next tab.
                if (xt::Browser* browser = BrowserOf(top.page, top.tab); Categorised(browser))
                {
                    const auto listed = CategoriesOf(*browser);
                    const auto next = std::ranges::find(listed, browser->Category()) - listed.begin() + direction;
                    if (next >= 0 && next < static_cast<ptrdiff_t>(listed.size()))
                    {
                        browser->SetCategory(listed[static_cast<size_t>(next)]);
                        top.focus = 0;
                        return;
                    }
                }
            }
            else if (top.kind != Kind::Tab)
                return;
            int page = top.page;
            int tab = top.tab + direction;
            if (tab < 0 || tab >= static_cast<int>(pages[page].tabs.size()))
            {
                if (pageCount < 2 && pages[page].tabs.size() < 2)
                    return;
                const int next = (page + direction + pageCount) % pageCount;
                // A page with nothing to step through is left at once, since its prompt already says Page.
                const bool asks = pages[page].tabs.size() > 1 || (top.kind == Kind::Browse && Categorised(BrowserOf(top.page, top.tab)));
                if (pageCount > 1 && (run || (asks && !asked)))
                {
                    if (asks)
                        leaving = {page, next, direction, now + LeavingSeconds};
                    return;
                }
                page = next;
                tab = direction > 0 ? 0 : std::max(static_cast<int>(pages[page].tabs.size()) - 1, 0);
                if (pageCount < 2)
                    tab = (top.tab + direction + static_cast<int>(pages[page].tabs.size())) %
                          static_cast<int>(pages[page].tabs.size());
            }
            RebuildTo(page, tab);
        }

        bool CanRing()
        {
            const auto& pages = catalog::Pages();
            const Level& top = stack.back();
            if (top.kind == Kind::Browse && Categorised(BrowserOf(top.page, top.tab)))
                return true;
            if (top.kind != Kind::Tab && top.kind != Kind::Browse)
                return false;
            return pages.size() > 1 || pages[top.page].tabs.size() > 1;
        }

        // ---------------------------------------------------------------- acting on rows

        // How many steps a press is worth. A direction that stays held speeds up, so a long list or a wide slider
        // doesn't take a minute to cross.
        int heldRun = 0;

        int Stride(const input::Press& press)
        {
            static Action held = Action::Up;
            if (!press.repeat || press.action != held)
            {
                held = press.action;
                heldRun = 0;
                return 1;
            }
            ++heldRun;
            return heldRun < 8 ? 1 : heldRun < 20 ? 2 : heldRun < 40 ? 4 : 8;
        }

        // A focus moved through `count` places. A held direction stops at either end and a fresh press wraps around.
        int Moved(int focus, int by, int count, bool held)
        {
            if (count < 1)
                return focus;
            const int next = focus + by;
            if (next >= 0 && next < count)
                return next;
            return held ? std::clamp(next, 0, count - 1) : (next % count + count) % count;
        }

        // How far left and right jump in a choice's list. Under a screen of it at any size, so the place isn't lost.
        constexpr int PickJump = 6;

        // Only a slider takes more than one step at a time.
        void StepValue(xt::Feature* row, int direction, bool held, int stride = 1)
        {
            if (const auto choice = dynamic_cast<xt::Choice*>(row))
            {
                const int next = choice->Index() + direction;
                if (held && (next < 0 || next >= choice->Count()))
                    return;
            }
            const auto slider = dynamic_cast<xt::Slider*>(row);
            if (!slider)
            {
                row->Step(direction);
                return;
            }
            // A held slider lands on its default on the way past and starts slow again from there, so the big steps
            // can't jump it.
            const float from = slider->Value();
            const float to = slider->Snapped(from + slider->StepSize() * static_cast<float>(direction * stride));
            const float rest = slider->Default();
            if (stride > 1 && !slider->Live() && from != rest && (from - rest) * (to - rest) <= 0)
            {
                slider->SetValue(rest);
                heldRun = 0;
                return;
            }
            slider->Step(direction * stride);
        }

        // A choice that runs keeps A for running, so X lists its options to pick one outright. Picking never runs it,
        // the same as in the other layout. A row with options of its own keeps X for those.
        bool ListsOnOptions(const xt::Feature* row)
        {
            const auto choice = dynamic_cast<const xt::Choice*>(row);
            return choice && choice->run && choice->Count() > 1 && !look::HasOptions(row) && row->Blocked().empty();
        }

        void StartTyping(xt::TextField* row, bool closeSub)
        {
            typing = Typing{row, nullptr, row->ValueText(), 1, 0, false, closeSub};
            input::SetTyping(true);
        }

        // The line a slider's number is typed in, made for the slider in hand. It starts empty, since a number is
        // quicker typed fresh than edited. It isn't in the catalog, so it's never listed or saved.
        xt::TextField* NumberRow(xt::Slider* slider)
        {
            static std::optional<xt::TextField> row;
            std::string unit = slider->Unit();
            std::erase(unit, ' ');
            row.emplace(
                "menu.number", unit.empty() ? slider->Label() : std::format("{} ({})", slider->Label(), unit), std::string(),
                [] { return std::string(); },
                [slider](const std::string& text) {
                    // The slider's own reading comes first, like 14:30 on a clock.
                    float value = 0;
                    if (const auto read = slider->parse ? slider->parse(text) : std::nullopt)
                        slider->SetValue(*read);
                    else if (std::from_chars(text.data(), text.data() + text.size(), value).ec == std::errc())
                        slider->SetValue(value);
                });
            return &*row;
        }

        void StopTyping(bool keep)
        {
            xt::TextField* row = typing.row;
            std::string text = std::move(typing.text);
            const bool closeSub = typing.closeSub;
            typing = {};
            input::SetTyping(false);
            const auto first = text.find_first_not_of(' ');
            if (keep && row && first != std::string::npos)
                row->Set(text.substr(first, text.find_last_not_of(' ') - first + 1));
            else if (keep && row && row->blank)
                row->Set({});
            if (keep && closeSub && !stack.empty() && stack.back().kind == Kind::Sub)
                stack.pop_back();
        }

        void Activate(xt::Feature* row, bool inSub)
        {
            // A job that's still running takes no second press, so it gets no question and closes nothing either.
            if (row->Working())
                return;
            const auto button = dynamic_cast<xt::Button*>(row);
            if (button && button->ask)
                button->confirm = button->ask();
            if (button && !button->confirm.empty())
            {
                confirm = Confirm{button, false, inSub};
                return;
            }
            if (const auto field = dynamic_cast<xt::TextField*>(row))
            {
                StartTyping(field, inSub);
                return;
            }
            // Left and right nudge a slider. A types its number outright, on a number pad. One that reads its own text,
            // like 14:30, needs more than digits, so it gets the whole keyboard, on its row of digits.
            if (const auto slider = dynamic_cast<xt::Slider*>(row))
            {
                StartTyping(NumberRow(slider), false);
                typing.keyRow = 0;
                if (!slider->parse)
                    typing.slider = slider;
                return;
            }
            if (Opens(row))
            {
                const Level& top = stack.back();
                stack.push_back({Kind::Sub, top.page, top.tab, row, 0});
                return;
            }
            // A choice that only holds a value opens its options as a list, so a long one is quick to get through.
            if (const auto choice = dynamic_cast<xt::Choice*>(row); choice && !choice->run)
            {
                const Level& top = stack.back();
                stack.push_back({Kind::Pick, top.page, top.tab, row, choice->Index()});
                return;
            }
            row->Press();
            // A button among a row's options does its job and the options close, like a menu item.
            if (inSub && !HoldsValue(row))
                stack.pop_back();
        }

        void Answer(bool sure)
        {
            xt::Button* row = confirm.row;
            const bool closeSub = confirm.closeSub;
            confirm = {};
            if (!sure || !row->Blocked().empty())
                return;
            row->Press();
            if (closeSub && !stack.empty() && stack.back().kind == Kind::Sub)
                stack.pop_back();
        }

        // ---------------------------------------------------------------- the on-screen keyboard

        struct Key
        {
            const char* lower;
            const char* upper;
            // Width in letter keys.
            int span = 1;
        };

        enum Special
        {
            KeyShift = 1,
            KeySpace,
            KeyDelete,
            KeyDone,
        };

        const std::vector<std::vector<Key>>& Keys()
        {
            static const std::vector<std::vector<Key>> rows = [] {
                std::vector<std::vector<Key>> made;
                const char* lines[][2] = {{"1234567890", "!@#$%&*()?"}, {"qwertyuiop", "QWERTYUIOP"},
                    {"asdfghjkl'", "ASDFGHJKL\""}, {"zxcvbnm,.-", "ZXCVBNM;:_"}};
                static std::vector<std::string> keep;
                keep.reserve(80);
                for (const auto& line : lines)
                {
                    std::vector<Key> row;
                    for (size_t i = 0; i < 10; ++i)
                    {
                        keep.push_back(std::string(1, line[0][i]));
                        const char* lower = keep.back().c_str();
                        keep.push_back(std::string(1, line[1][i]));
                        row.push_back({lower, keep.back().c_str(), 1});
                    }
                    made.push_back(std::move(row));
                }
                made.push_back({{"Shift", "Shift", 2}, {"Space", "Space", 4}, {"Delete", "Delete", 2}, {"Done", "Done", 2}});
                return made;
            }();
            return rows;
        }

        // Which key sits under a column of letters, so moving up or down keeps to the same spot.
        int KeyAtColumn(const std::vector<Key>& row, int column)
        {
            int at = 0;
            for (int i = 0; i < static_cast<int>(row.size()); ++i)
            {
                at += row[static_cast<size_t>(i)].span;
                if (column < at)
                    return i;
            }
            return static_cast<int>(row.size()) - 1;
        }

        int ColumnOfKey(const std::vector<Key>& row, int index)
        {
            int at = 0;
            for (int i = 0; i < index; ++i)
                at += row[static_cast<size_t>(i)].span;
            return at;
        }

        void TypeChar(const char* text)
        {
            if (typing.text.size() < xt::TextField::Limit)
                typing.text += text;
            typing.shift = false;
        }

        void Backspace()
        {
            if (!typing.text.empty())
                typing.text.pop_back();
        }

        // The number pad's keys, on four rows of four. Delete and Done stand two rows tall.
        struct NumberKey
        {
            // '\b' for Delete and '\r' for Done.
            char key;
            int column;
            int row;
            int columns = 1;
            int rows = 1;
        };

        bool TakesMinus(const xt::Slider& slider)
        {
            return slider.Min() < 0;
        }

        bool TakesPoint(const xt::Slider& slider)
        {
            const auto whole = [](float value) { return std::fabs(value - std::round(value)) < 1e-4f; };
            return !whole(slider.Min()) || !whole(slider.Max()) || !whole(slider.StepSize());
        }

        // Zero takes the room of a sign the slider has no use for.
        std::vector<NumberKey> NumberKeys(const xt::Slider& slider)
        {
            std::vector<NumberKey> keys;
            for (int i = 0; i < 9; ++i)
                keys.push_back({static_cast<char>('1' + i), i % 3, i / 3});
            const bool point = TakesPoint(slider), minus = TakesMinus(slider);
            if (point)
                keys.push_back({'.', 0, 3});
            keys.push_back({'0', point ? 1 : 0, 3, 3 - point - minus});
            if (minus)
                keys.push_back({'-', 2, 3});
            keys.push_back({'\b', 3, 0, 1, 2});
            keys.push_back({'\r', 3, 2, 1, 2});
            return keys;
        }

        size_t NumberKeyAt(const std::vector<NumberKey>& keys, int column, int row)
        {
            return static_cast<size_t>(std::ranges::find_if(keys, [&](const NumberKey& key) {
                return column >= key.column && column < key.column + key.columns && row >= key.row && row < key.row + key.rows;
            }) - keys.begin());
        }

        // Only what makes a number the slider can take. The minus goes on or off, wherever the line is.
        void TypeNumber(char c)
        {
            constexpr size_t most = 10;
            if (c == '-' && TakesMinus(*typing.slider))
            {
                if (typing.text.starts_with('-'))
                    typing.text.erase(0, 1);
                else
                    typing.text.insert(0, 1, '-');
            }
            else if (typing.text.size() < most && ((c >= '0' && c <= '9') || (c == '.' && TakesPoint(*typing.slider) &&
                                                                              typing.text.find('.') == std::string::npos)))
                typing.text += c;
        }

        void MoveNumberKey(input::Press press)
        {
            const auto keys = NumberKeys(*typing.slider);
            const size_t from = NumberKeyAt(keys, typing.keyColumn, typing.keyRow);
            int column = typing.keyColumn, row = typing.keyRow;
            do
            {
                column += (press.action == Action::Right) - (press.action == Action::Left);
                row += (press.action == Action::Down) - (press.action == Action::Up);
                if (press.repeat && (column < 0 || column > 3 || row < 0 || row > 3))
                    return;
                column = (column + 4) % 4;
                row = (row + 4) % 4;
            } while (NumberKeyAt(keys, column, row) == from);
            typing.keyColumn = column;
            typing.keyRow = row;
        }

        void PressKey()
        {
            if (typing.slider)
            {
                const auto keys = NumberKeys(*typing.slider);
                const char key = keys[NumberKeyAt(keys, typing.keyColumn, typing.keyRow)].key;
                if (key == '\r')
                    StopTyping(true);
                else if (key == '\b')
                    Backspace();
                else
                    TypeNumber(key);
                return;
            }
            const auto& rows = Keys();
            const auto& row = rows[static_cast<size_t>(typing.keyRow)];
            const Key& key = row[static_cast<size_t>(typing.keyColumn)];
            if (typing.keyRow == static_cast<int>(rows.size()) - 1)
            {
                switch (typing.keyColumn + 1)
                {
                case KeyShift: typing.shift = !typing.shift; break;
                case KeySpace: TypeChar(" "); break;
                case KeyDelete: Backspace(); break;
                case KeyDone: StopTyping(true); break;
                }
                return;
            }
            TypeChar(typing.shift ? key.upper : key.lower);
        }

        void ApplyTyping(input::Press press)
        {
            const auto& rows = Keys();
            const int rowCount = static_cast<int>(rows.size());
            // A keyboard types straight into the line, so its Enter keeps it.
            const bool keyboard = input::LastDevice() == input::Device::Keyboard;
            if (typing.slider)
                switch (press.action)
                {
                case Action::Up:
                case Action::Down:
                case Action::Left:
                case Action::Right: MoveNumberKey(press); return;
                // A number has no space and no capitals.
                case Action::Reset:
                case Action::PrevTab: return;
                default: break;
                }
            switch (press.action)
            {
            case Action::Up:
            case Action::Down:
            {
                const int column = ColumnOfKey(rows[static_cast<size_t>(typing.keyRow)], typing.keyColumn);
                int next = typing.keyRow + (press.action == Action::Up ? -1 : 1);
                // Past the top or the bottom a fresh press comes round, so Done is two presses up from the letters.
                if (next < 0 || next >= rowCount)
                {
                    if (press.repeat)
                        break;
                    next = (next + rowCount) % rowCount;
                }
                typing.keyRow = next;
                typing.keyColumn = KeyAtColumn(rows[static_cast<size_t>(next)], column);
                break;
            }
            case Action::Left:
            case Action::Right:
            {
                const int count = static_cast<int>(rows[static_cast<size_t>(typing.keyRow)].size());
                const int next = typing.keyColumn + (press.action == Action::Left ? -1 : 1);
                if (next >= 0 && next < count)
                    typing.keyColumn = next;
                else if (!press.repeat)
                    typing.keyColumn = (next + count) % count;
                break;
            }
            case Action::Select:
                if (keyboard)
                    StopTyping(true);
                else
                    PressKey();
                break;
            case Action::Back:
                StopTyping(false);
                break;
            case Action::Options:
                Backspace();
                break;
            case Action::Reset:
                TypeChar(" ");
                break;
            case Action::PrevTab:
                if (!press.repeat)
                    typing.shift = !typing.shift;
                break;
            // Done from anywhere on the keys, so a short word doesn't end with a walk to the corner.
            case Action::NextTab:
                if (!press.repeat)
                    StopTyping(true);
                break;
            }
        }

        void TakeTyped(const std::wstring& typed)
        {
            for (const wchar_t c : typed)
            {
                if (c == L'\b')
                    Backspace();
                else if (typing.slider)
                    TypeNumber(c == L',' ? '.' : c < 127 ? static_cast<char>(c) : ' ');
                else if (c >= 32 && c < 127 && typing.text.size() < xt::TextField::Limit)
                    typing.text += static_cast<char>(c);
            }
        }

        // ---------------------------------------------------------------- presses

        // How many cells across a browser's grid has, or 1 for its list.
        int Across(const xt::Browser& browser)
        {
            return browser.Grid() ? 3 : 1;
        }

        // A browser's shown entries in rows. Each group starts a new row, under its heading.
        struct BrowseRows
        {
            // The first shown index of each row, then the count.
            std::vector<int> first;
            // Whether a group's heading sits above each row.
            std::vector<bool> headed;

            int Count() const
            {
                return static_cast<int>(headed.size());
            }

            int RowOf(int index) const
            {
                return static_cast<int>(std::upper_bound(first.begin(), first.end() - 1, index) - first.begin()) - 1;
            }
        };

        BrowseRows RowsOf(xt::Browser& browser)
        {
            BrowseRows rows;
            const auto& shown = browser.Shown();
            const int count = static_cast<int>(shown.size());
            const int across = Across(browser);
            const bool grouped = browser.Grouped();
            for (int i = 0; i < count; ++i)
            {
                const bool heading = grouped && (i == 0 || browser.GroupOf(shown[static_cast<size_t>(i)]) !=
                                                               browser.GroupOf(shown[static_cast<size_t>(i - 1)]));
                if (heading || rows.first.empty() || i - rows.first.back() == across)
                {
                    rows.first.push_back(i);
                    rows.headed.push_back(heading);
                }
            }
            rows.first.push_back(count);
            return rows;
        }

        void ApplyBrowse(Level& top, input::Press press, int stride)
        {
            xt::Browser* browser = BrowserOf(top.page, top.tab);
            if (!browser)
                return;
            const int count = static_cast<int>(browser->Shown().size());
            const int across = Across(*browser);
            const BrowseRows rows = RowsOf(*browser);
            const int row = count > 0 ? rows.RowOf(top.focus) : 0;
            const int column = count > 0 ? top.focus - rows.first[static_cast<size_t>(row)] : 0;
            // The same column in another row, or that row's last entry when it's shorter.
            const auto columnIn = [&](int other) {
                return std::min(rows.first[static_cast<size_t>(other)] + column, rows.first[static_cast<size_t>(other) + 1] - 1);
            };
            const auto bar = BarOf(*browser);
            const int buttons = static_cast<int>(bar.size());
            xt::Feature* cell = top.bar >= 0 && top.bar < buttons ? bar[static_cast<size_t>(top.bar)] : nullptr;
            switch (press.action)
            {
            case Action::Up:
                // The toolbar and the list are one ring: up from the toolbar lands on the last entry, and down from
                // the last entry on the toolbar.
                if (top.bar >= 0)
                {
                    if (!press.repeat && count > 0)
                    {
                        top.bar = -1;
                        top.focus = count - 1;
                    }
                }
                else if (row > 0)
                    top.focus = columnIn(std::max(row - stride, 0));
                else if (!press.repeat)
                    top.bar = std::min(column, buttons - 1);
                break;
            case Action::Down:
                if (top.bar >= 0)
                    top.bar = -1;
                else if (row + 1 < rows.Count())
                    top.focus = columnIn(std::min(row + stride, rows.Count() - 1));
                else if (!press.repeat)
                {
                    top.bar = std::min(column, buttons - 1);
                    top.focus = 0;
                }
                break;
            case Action::Left:
            case Action::Right:
            {
                const int direction = press.action == Action::Left ? -1 : 1;
                if (top.bar >= 0)
                    top.bar = std::clamp(top.bar + direction, 0, buttons - 1);
                else if (across > 1 && count > 0 && top.focus + direction >= rows.first[static_cast<size_t>(row)] &&
                         top.focus + direction < rows.first[static_cast<size_t>(row) + 1])
                    top.focus += direction;
                // A list has no columns to cross, so left and right set how many the action does.
                else if (across == 1 && CountsHere(*browser))
                    StepValue(browser->amount, direction, press.repeat);
                break;
            }
            case Action::Select:
                if (press.repeat)
                    break;
                if (cell == browser->search)
                    StartTyping(browser->search, false);
                else if (cell == browser->view)
                {
                    browser->view->Step(1);
                    top.focus = 0;
                }
                else if (const auto choice = dynamic_cast<xt::Choice*>(cell))
                    stack.push_back({Kind::Pick, top.page, top.tab, choice, choice->Index()});
                else if (top.bar < 0 && count > 0 && browser->Selecting())
                {
                    const int entry = browser->Shown()[static_cast<size_t>(top.focus)];
                    browser->Mark(entry, !browser->Marked(entry));
                }
                else if (top.bar < 0 && count > 0 && browser->run->Blocked().empty())
                    Activate(browser->run, false);
                break;
            case Action::Options:
                if (!press.repeat && HasMore(browser))
                    stack.push_back({Kind::Sub, top.page, top.tab, browser, 0});
                break;
            case Action::Reset:
                if (press.repeat)
                    break;
                if (Filtered(*browser))
                {
                    browser->ClearFilters();
                    top.focus = 0;
                }
                // With nothing to clear Y starts a search, from anywhere in the list.
                else
                    StartTyping(browser->search, false);
                break;
            case Action::Back:
                if (press.repeat)
                    break;
                if (top.bar >= 0)
                    top.bar = -1;
                else if (browser->Selecting())
                    browser->SetSelecting(false);
                else if (stack.size() > 1)
                    stack.pop_back();
                else
                    input::Close();
                break;
            case Action::PrevTab:
            case Action::NextTab:
                if (!press.repeat)
                    StepRing(press.action == Action::PrevTab ? -1 : 1);
                break;
            }
        }

        void Apply(input::Press press)
        {
            const int stride = Stride(press);
            if (press.action != Action::PrevTab && press.action != Action::NextTab)
                leaving = {};
            if (typing.row)
            {
                ApplyTyping(press);
                return;
            }
            if (confirm.row)
            {
                if (press.repeat)
                    return;
                if (press.action == Action::Left)
                    confirm.sure = false;
                else if (press.action == Action::Right)
                    confirm.sure = true;
                else if (press.action == Action::Select)
                    Answer(confirm.sure);
                else if (press.action == Action::Back)
                    Answer(false);
                return;
            }

            Level& top = stack.back();
            if (top.kind == Kind::Browse)
            {
                ApplyBrowse(top, press, stride);
                return;
            }
            const auto entries = EntriesOf(top);
            const int count = FocusCount(entries);
            const int at = EntryOfFocus(entries, top.focus);
            xt::Feature* focused = at >= 0 ? entries[static_cast<size_t>(at)].row : nullptr;
            const bool usable = Usable(focused);
            // A row's options close once one runs, like a menu item. A browser entry's stay open, to spawn again. A
            // button for the whole list closes them, so the list it changed is back in view.
            const auto ofBrowser = dynamic_cast<const xt::Browser*>(top.of);
            const bool inSub = top.kind == Kind::Sub && (!ofBrowser || Extra(ofBrowser, focused));
            if (top.kind == Kind::Pick)
            {
                if (press.action == Action::Up || press.action == Action::Down)
                    top.focus = Moved(top.focus, (press.action == Action::Up ? -1 : 1) * stride, count, press.repeat);
                // Left and right jump most of a screen and stop at the ends.
                else if (press.action == Action::Left || press.action == Action::Right)
                    top.focus = Moved(top.focus, press.action == Action::Left ? -PickJump : PickJump, count, true);
                else if (press.action == Action::Select && !press.repeat)
                {
                    if (const auto choice = dynamic_cast<xt::Choice*>(top.of); choice && choice->Blocked().empty())
                        choice->Pick(top.focus);
                    stack.pop_back();
                }
                else if (press.action == Action::Back && !press.repeat)
                    stack.pop_back();
                return;
            }

            switch (press.action)
            {
            case Action::Up:
            case Action::Down:
            {
                const int by = (press.action == Action::Up ? -1 : 1) * stride;
                if (top.kind != Kind::Home)
                {
                    top.focus = Moved(top.focus, by, count, press.repeat);
                    break;
                }
                // The search comes before the first page, in the same ring.
                const int next = Moved(top.bar >= 0 ? 0 : top.focus + 1, by, count + 1, press.repeat);
                top.bar = next == 0 ? 0 : -1;
                top.focus = std::max(next - 1, 0);
                break;
            }
            case Action::Left:
            case Action::Right:
                if (usable)
                    StepValue(focused, press.action == Action::Left ? -1 : 1, press.repeat, stride);
                break;
            case Action::Select:
                if (press.repeat || at < 0)
                    break;
                if (top.kind == Kind::Home && top.bar >= 0)
                    StartTyping(FindRow(), false);
                else if (top.kind == Kind::Home)
                    PushPage(entries[static_cast<size_t>(at)].page);
                else if (usable)
                    Activate(focused, inSub);
                break;
            case Action::Back:
                if (press.repeat)
                    break;
                // The welcome stays until Done, so Back does nothing there.
                if (top.of == WelcomeRow())
                    break;
                if (stack.size() > 1)
                    stack.pop_back();
                else
                    input::Close();
                break;
            case Action::PrevTab:
            case Action::NextTab:
                if (!press.repeat)
                    StepRing(press.action == Action::PrevTab ? -1 : 1);
                break;
            case Action::Reset:
                // The page list has nothing to reset, so Y searches every row for a word.
                if (top.kind == Kind::Home)
                {
                    if (!press.repeat)
                        StartTyping(FindRow(), false);
                    break;
                }
                if (!ResetWord(focused))
                    break;
                if (const auto field = dynamic_cast<xt::TextField*>(focused))
                    field->Set({});
                else
                    focused->Reset();
                break;
            case Action::Options:
                // A locked row still opens its options, so a locked spot can still be renamed or deleted.
                if (focused && look::HasOptions(focused) && !Opens(focused))
                    stack.push_back({Kind::Sub, top.page, top.tab, focused, 0});
                else if (ListsOnOptions(focused))
                    stack.push_back(
                        {Kind::Pick, top.page, top.tab, focused, static_cast<const xt::Choice*>(focused)->Index()});
                break;
            }
        }

        // ---------------------------------------------------------------- drawing helpers

        ImFont* FontOf(Weight weight, Face face = Face::Body)
        {
            return render::Fonts::At(16, weight, face);
        }

        // Text is drawn at its size times the face's em correction, the same as in the other layout.
        float Em(float size, Face face = Face::Body)
        {
            return size * render::Fonts::EmScale(face);
        }

        ImVec2 Measure(ImFont* font, float size, const std::string& text, Face face = Face::Body)
        {
            return font->CalcTextSizeA(Em(size, face), FLT_MAX, 0.0f, text.c_str());
        }

        // As much as fits the width with an ellipsis after it.
        std::string Cut(ImFont* font, float size, std::string text, float width, Face face)
        {
            while (!text.empty() && Measure(font, size, text + "...", face).x > width)
            {
                // A whole letter at a time, since the game's own text can have ones of several bytes.
                while (text.size() > 1 && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80)
                    text.pop_back();
                text.pop_back();
            }
            while (!text.empty() && text.back() == ' ')
                text.pop_back();
            return text + "...";
        }

        std::string Fit(ImFont* font, float size, const std::string& text, float width, Face face)
        {
            return width <= 0 || Measure(font, size, text, face).x <= width ? text : Cut(font, size, text, width, face);
        }

        // Wrapped names, since a big browser needs every row's height each frame.
        std::unordered_map<uint64_t, std::vector<std::string>> wrapped;

        // Text broken at its words into as few lines as it needs, of about the same length. Past `most` lines the last is
        // cut short. The lines stay valid until the next frame.
        const std::vector<std::string>& Wrap(Weight weight, float size, const std::string& text, float width, int most,
            Face face = Face::Body)
        {
            ImFont* font = FontOf(weight, face);
            uint64_t key = std::hash<std::string>{}(text);
            for (const uint64_t part : {static_cast<uint64_t>(reinterpret_cast<uintptr_t>(font)),
                     static_cast<uint64_t>(std::lround(size * 64)), static_cast<uint64_t>(std::lround(width * 64)),
                     static_cast<uint64_t>(most)})
                key = (key ^ part) * 0x9E3779B97F4A7C15ull + (key >> 29);
            const auto [found, fresh] = wrapped.try_emplace(key);
            std::vector<std::string>& lines = found->second;
            if (!fresh)
                return lines;
            const auto broken = [&](float room) {
                std::vector<std::string> made(1);
                for (size_t at = 0; at < text.size();)
                {
                    const size_t end = std::min(text.find(' ', at), text.size());
                    const std::string word = text.substr(at, end - at);
                    at = end + 1;
                    std::string& line = made.back();
                    const std::string longer = line.empty() ? word : line + " " + word;
                    if (line.empty() || Measure(font, size, longer, face).x <= room)
                        line = longer;
                    else
                        made.push_back(word);
                }
                return made;
            };
            lines = broken(width);
            if (lines.size() > static_cast<size_t>(most))
            {
                for (size_t i = static_cast<size_t>(most); i < lines.size(); ++i)
                    lines[static_cast<size_t>(most) - 1] += " " + lines[i];
                lines.resize(static_cast<size_t>(most));
            }
            else if (lines.size() > 1)
                // The narrowest room that takes no more lines evens them out.
                for (float room = width - S(4); room > 0; room -= S(4))
                {
                    auto tighter = broken(room);
                    if (tighter.size() > lines.size() || std::ranges::any_of(tighter, [&](const std::string& line) {
                            return Measure(font, size, line, face).x > room;
                        }))
                        break;
                    lines = std::move(tighter);
                }
            for (std::string& line : lines)
                line = Fit(font, size, line, width, face);
            return lines;
        }

        float Widest(Weight weight, float size, const std::vector<std::string>& lines)
        {
            float widest = 0;
            for (const std::string& line : lines)
                widest = std::max(widest, Measure(FontOf(weight), size, line).x);
            return widest;
        }

        // Left edge at x, centred on y. Returns the width drawn.
        float Text(ImDrawList* dl, const std::string& text, float x, float y, float size, ImU32 colour,
            Weight weight = Weight::Regular, Face face = Face::Body, float width = 0)
        {
            ImFont* font = FontOf(weight, face);
            // Nearly all of it fits, and then it's measured once and drawn as it is.
            ImVec2 extent = Measure(font, size, text, face);
            std::string cut;
            if (width > 0 && extent.x > width)
            {
                cut = Cut(font, size, text, width, face);
                extent = Measure(font, size, cut, face);
            }
            const std::string& shown = cut.empty() ? text : cut;
            dl->AddText(font, Em(size, face), ImVec2(std::round(x), std::round(y - extent.y * 0.5f)), colour, shown.c_str());
            return extent.x;
        }

        float TextRight(ImDrawList* dl, const std::string& text, float right, float y, float size, ImU32 colour,
            Weight weight = Weight::Regular, Face face = Face::Body, float width = 0)
        {
            ImFont* font = FontOf(weight, face);
            // Nearly all of it fits, and then it's measured once and drawn as it is.
            ImVec2 extent = Measure(font, size, text, face);
            std::string cut;
            if (width > 0 && extent.x > width)
            {
                cut = Cut(font, size, text, width, face);
                extent = Measure(font, size, cut, face);
            }
            const std::string& shown = cut.empty() ? text : cut;
            dl->AddText(font, Em(size, face), ImVec2(std::round(right - extent.x), std::round(y - extent.y * 0.5f)), colour,
                shown.c_str());
            return extent.x;
        }

        // Lines from the left edge, centred on y as a block.
        void TextLines(ImDrawList* dl, const std::vector<std::string>& lines, float x, float y, float size, float pitch,
            ImU32 colour, Weight weight = Weight::Medium, Face face = Face::Body)
        {
            y -= pitch * 0.5f * static_cast<float>(lines.size() - 1);
            for (const std::string& line : lines)
            {
                Text(dl, line, x, y, size, colour, weight, face);
                y += pitch;
            }
        }

        // What an entry is about, broken into the lines it takes. The names of its facts share a column.
        struct Story
        {
            struct Line
            {
                std::string name;
                std::string text;
                bool fact = false;
            };
            std::vector<Line> lines;
            float column = 0;
        };

        constexpr float StoryPitch = 22;

        Story StoryOf(const std::string& about, float width)
        {
            Story story;
            ImFont* font = FontOf(Weight::Regular);
            const auto parts = browse::LinesOf(about);
            for (const auto& part : parts)
                if (!part.name.empty())
                    story.column = std::max(story.column, Measure(font, S(HelpSize), part.name).x + S(16));
            for (const auto& part : parts)
            {
                const bool fact = !part.name.empty();
                const float room = fact ? width - story.column : width;
                const char* at = part.text.c_str();
                const char* const end = at + part.text.size();
                do
                {
                    const char* const stop = font->CalcWordWrapPosition(Em(S(HelpSize)), at, end, room);
                    story.lines.push_back({at == part.text.c_str() ? part.name : std::string(), {at, stop}, fact});
                    at = stop;
                    while (at < end && *at == ' ')
                        ++at;
                } while (at < end);
            }
            return story;
        }

        float StoryHeight(size_t lines)
        {
            return S(StoryPitch) * static_cast<float>(lines);
        }

        // Up to `most` lines, the last one cut short when there are more.
        void DrawStory(ImDrawList* dl, const Story& story, ImVec2 min, float width, size_t most)
        {
            const Theme& t = T();
            const size_t count = std::min(story.lines.size(), most);
            for (size_t i = 0; i < count; ++i)
            {
                const Story::Line& line = story.lines[i];
                const float y = min.y + StoryHeight(i) + S(StoryPitch) * 0.5f;
                const float x = min.x + (line.fact ? story.column : 0.0f);
                const float room = min.x + width - x;
                if (!line.name.empty())
                    Text(dl, line.name, min.x, y, S(HelpSize), t.color.inkFaint);
                const bool cut = i + 1 == count && count < story.lines.size();
                Text(dl, cut ? Cut(FontOf(Weight::Regular), S(HelpSize), line.text, room, Face::Body) : line.text, x, y, S(HelpSize),
                    line.fact ? t.color.ink : t.color.inkMute);
            }
        }

        // Stable while the level is open, so its scroll and focus ring keep their place.
        ImGuiID LevelId(const Level& level, int salt)
        {
            const auto depth = static_cast<unsigned>(&level - stack.data());
            ImGuiID id = SubId(0x51ED270Bu, depth);
            id = SubId(id, static_cast<unsigned>(level.kind) * 977u + static_cast<unsigned>(level.page) * 131u +
                               static_cast<unsigned>(level.tab));
            id = SubId(id, static_cast<unsigned>(reinterpret_cast<uintptr_t>(level.of) & 0xFFFFFFFFu));
            return SubId(id, static_cast<unsigned>(salt));
        }

        ImGuiID IdOf(const void* thing, int salt = 0)
        {
            return SubId(static_cast<ImGuiID>(reinterpret_cast<uintptr_t>(thing) * 2654435761u), static_cast<unsigned>(salt));
        }

        float Motion(float seconds)
        {
            static const auto motion = dynamic_cast<const xt::Toggle*>(catalog::Find("settings.menu.motion"));
            return motion && !motion->On() ? 0.0f : seconds;
        }

        // How bright a colour looks, from 0 to 1.
        float Luma(ImU32 colour)
        {
            const ImVec4 c = ImGui::ColorConvertU32ToFloat4(colour);
            return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
        }

        // The accent for text, rings and arrows. The player can pick one too dark to read on the sheet, so that one is
        // brought up.
        ImU32 Lit()
        {
            constexpr float least = 0.55f;
            const ImU32 accent = T().color.accent;
            const float luma = Luma(accent);
            return luma >= least ? accent : Col::Mix(accent, Col::White(), (least - luma) / (1.0f - luma));
        }

        // The soft fill behind a tab or a count, from the same colour.
        ImU32 Wash()
        {
            return Lit() == T().color.accent ? T().color.accentWash : Col::Alpha(Lit(), 0.16f);
        }

        // Help and details on the plate, where the mute ink is too dim.
        ImU32 PlateMute()
        {
            return Col::Mix(T().color.inkMute, Col::White(), 0.42f);
        }

        // What the focus is on. A filled plate, so it reads as an area from across the room. A locked one stays grey, since
        // nothing on it can change.
        void Plate(ImDrawList* dl, ImVec2 min, ImVec2 max, float radius, bool locked = false)
        {
            const float line = S(2);
            if (locked)
            {
                dl->AddRectFilled(min, max, Col::White(0.06f), radius);
                dl->AddRect(min, max, T().color.inkFaint, radius, 0, line);
                return;
            }
            const ImU32 accent = Lit();
            for (const auto& [out, glow] : {std::pair{2.0f, 0.07f}, {1.0f, 0.10f}})
                dl->AddRect(min - ImVec2(line * out, line * out), max + ImVec2(line * out, line * out), Col::Alpha(accent, glow),
                    radius + line * out, 0, line);
            // A pale accent fills less, so the white text on it still stands out.
            const float share = std::min(1.0f, 0.64f / Luma(accent));
            const int first = dl->VtxBuffer.Size;
            const ImU32 from = Col::Alpha(accent, 0.36f * share);
            dl->AddRectFilled(min, max, from, radius);
            GradientPaint(dl, first, min, ImVec2(max.x, min.y), from, Col::Alpha(accent, 0.20f * share));
            dl->AddRect(min, max, accent, radius, 0, line);
        }

        // The focus on a button that's already filled, where the accent wouldn't show.
        void ButtonRing(ImDrawList* dl, ImVec2 min, ImVec2 max, float radius)
        {
            const float out = S(3);
            FocusRing(dl, min - ImVec2(out, out), max + ImVec2(out, out), radius + out, S(2), Col::White());
        }

        // Fades out the bottom of what was drawn since the vertex and the index given, when there's `more` under it. The
        // fade goes by vertex and a card only has some at its corners, so a triangle across the fade's top is cut there
        // first.
        void FadeBottom(ImDrawList* dl, int firstVertex, int firstIndex, float bottom, float more)
        {
            if (more <= 1)
                return;
            const float fade = S(FadeHeight);
            const float top = bottom - fade;
            std::vector<ImDrawIdx> made;
            made.reserve(static_cast<size_t>(dl->IdxBuffer.Size - firstIndex) * 5 / 4);
            for (ImDrawCmd& cmd : dl->CmdBuffer)
            {
                const int end = static_cast<int>(cmd.IdxOffset + cmd.ElemCount);
                const int start = std::max(static_cast<int>(cmd.IdxOffset), firstIndex);
                if (end < firstIndex)
                    continue;
                const size_t had = made.size();
                const auto vertex = [&](ImDrawIdx index) -> ImDrawVert& {
                    return dl->VtxBuffer[static_cast<int>(cmd.VtxOffset + index)];
                };
                const auto cutAt = [&](ImDrawIdx a, ImDrawIdx b) {
                    const ImDrawVert from = vertex(a), to = vertex(b);
                    const float t = (top - from.pos.y) / (to.pos.y - from.pos.y);
                    dl->VtxBuffer.push_back({from.pos + (to.pos - from.pos) * t, from.uv + (to.uv - from.uv) * t, Col::Mix(from.col, to.col, t)});
                    ++dl->_VtxCurrentIdx;
                    return static_cast<ImDrawIdx>(dl->VtxBuffer.Size - 1 - static_cast<int>(cmd.VtxOffset));
                };
                // Most triangles stay as they are, so they're copied a run at a time.
                int whole = start;
                const auto keep = [&](int upTo) { made.insert(made.end(), dl->IdxBuffer.Data + whole, dl->IdxBuffer.Data + upTo); };
                int i = start;
                for (; i + 2 < end; i += 3)
                {
                    ImDrawIdx three[3] = {dl->IdxBuffer[i], dl->IdxBuffer[i + 1], dl->IdxBuffer[i + 2]};
                    const auto over = [&](ImDrawIdx index) { return vertex(index).pos.y <= top; };
                    const int count = over(three[0]) + over(three[1]) + over(three[2]);
                    const bool room = dl->VtxBuffer.Size + 2 - static_cast<int>(cmd.VtxOffset) <= std::numeric_limits<ImDrawIdx>::max();
                    if (count == 0 || count == 3 || !room)
                        continue;
                    keep(i);
                    whole = i + 3;
                    // The corner that's alone on its side goes first.
                    while (over(three[0]) != (count == 1))
                        std::rotate(three, three + 1, three + 3);
                    const ImDrawIdx p = cutAt(three[0], three[1]), q = cutAt(three[0], three[2]);
                    made.insert(made.end(), {three[0], p, q, p, three[1], three[2], p, three[2], q});
                }
                keep(i);
                if (static_cast<int>(cmd.IdxOffset) >= firstIndex)
                    cmd.IdxOffset = static_cast<unsigned>(firstIndex) + static_cast<unsigned>(had);
                cmd.ElemCount = static_cast<unsigned>(firstIndex) + static_cast<unsigned>(made.size()) - cmd.IdxOffset;
            }
            dl->IdxBuffer.resize(firstIndex + static_cast<int>(made.size()));
            std::ranges::copy(made, dl->IdxBuffer.Data + firstIndex);
            // Near the end of the list it fades less, so the last row comes up whole.
            FadeOut(dl, firstVertex, ImVec2(0, top), ImVec2(0, top + fade / std::min(1.0f, more / fade)));
        }

        // How far a line of tabs is slid, to keep the one that's on in the middle while there's more on either side.
        float SlideTo(ImGuiID id, float middle, float total, float room)
        {
            return Anim::ToSnapFirst(id, std::clamp(middle - room * 0.5f, 0.0f, std::max(0.0f, total - room)), Motion(T().motion.fast));
        }

        // Everything drawn since a vertex, let through by this much.
        void Dim(ImDrawList* dl, int firstVertex, float alpha)
        {
            if (alpha < 0.999f)
                for (int i = firstVertex; i < dl->VtxBuffer.Size; ++i)
                    dl->VtxBuffer[i].col = Col::Alpha(dl->VtxBuffer[i].col, alpha);
        }

        // An end with more past it lets the tabs out softly, in place of through the middle of a word.
        void FadeEnds(ImDrawList* dl, int firstVertex, float left, float right, float fade, float slide, float total)
        {
            const float after = total - (right - left) - slide;
            if (slide > 0.5f)
                FadeOut(dl, firstVertex, ImVec2(left + fade, 0), ImVec2(left + fade - fade / std::min(1.0f, slide / S(10)), 0));
            if (after > 0.5f)
                FadeOut(dl, firstVertex, ImVec2(right - fade, 0), ImVec2(right - fade + fade / std::min(1.0f, after / S(10)), 0));
        }

        // How much is on, like "2 on". Returns its width, and draws only when asked.
        float OnPill(ImDrawList* dl, int on, float x, float y, float height, bool lit, bool draw)
        {
            const std::string text = std::format("{} on", on);
            const float width = Measure(FontOf(Weight::SemiBold), S(14), text).x + S(18);
            if (draw)
            {
                dl->AddRectFilled(ImVec2(x, y - height * 0.5f), ImVec2(x + width, y + height * 0.5f),
                    lit ? Col::White(0.14f) : Wash(), height * 0.5f);
                Text(dl, text, x + S(9), y, S(14), Col::Mix(Lit(), Col::White(), lit ? 0.75f : 0.4f), Weight::SemiBold);
            }
            return width;
        }

        // A press leaves a white wash and edge on what ran, so the accent ring always means the focus. The edge is the
        // warning colour when the job said it failed. A result that comes late shows it again.
        void PressPulse(ImDrawList* dl, const xt::Feature* row, ImVec2 min, ImVec2 max, float alpha = 1.0f)
        {
            constexpr float lasts = 0.7f;
            const float since = row->SincePressed();
            if (!(since >= 0) || since >= lasts)
                return;
            const Theme& t = T();
            const float left = (1.0f - Ease::OutCubic(since / lasts)) * alpha;
            dl->AddRectFilled(min, max, Col::White(0.10f * left), S(12));
            dl->AddRect(min, max, row->FlashFailed() ? Col::Alpha(t.color.warn, 0.9f * left) : Col::White(0.26f * left), S(12), 0, S(2));
        }

        // ---------------------------------------------------------------- controls

        void Switch(ImDrawList* dl, const xt::Feature* row, bool on, ImVec2 right, float alpha)
        {
            const Theme& t = T();
            const ImVec2 size(S(52), S(32));
            const ImVec2 min(right.x - size.x, right.y - size.y * 0.5f);
            const ImVec2 max = min + size;
            const float knob = Anim::To(IdOf(row, 1), on ? 1.0f : 0.0f, Motion(t.motion.fast));
            if (knob > 0.01f)
            {
                const int first = dl->VtxBuffer.Size;
                dl->AddRectFilled(min, max, Col::Alpha(t.color.accent, knob * alpha), size.y * 0.5f);
                GradientPaint(dl, first, min, ImVec2(max.x, min.y), Col::Alpha(t.color.accent, knob * alpha),
                    Col::Alpha(t.color.accentDeep, knob * alpha));
            }
            dl->AddRectFilled(min, max, Col::White(0.10f * (1.0f - knob) * alpha), size.y * 0.5f);
            dl->AddRect(min, max, Col::White(0.12f * alpha), size.y * 0.5f, 0, S(1));
            const float r = size.y * 0.5f - S(4);
            const float x = min.x + size.y * 0.5f + (size.x - size.y) * knob;
            dl->AddCircleFilled(ImVec2(x, right.y), r,
                Col::Alpha(Col::Mix(t.color.inkMute, Col::White(), knob), alpha), 0);
        }

        // A value the player sets. One that's off its default is in the accent, or near white on the plate.
        ImU32 SetInk(const xt::Feature* row, bool lit)
        {
            if (row->IsDefault())
                return lit ? Col::White() : T().color.ink;
            return lit ? Col::Mix(Lit(), Col::White(), 0.6f) : Lit();
        }

        void SliderBar(ImDrawList* dl, const xt::Slider* slider, ImVec2 right, float alpha, bool lit)
        {
            const Theme& t = T();
            const float valueWidth = S(64);
            const float width = S(160);
            const float x1 = right.x - valueWidth - S(12);
            const float x0 = x1 - width;
            const float span = slider->Max() - slider->Min();
            const auto fraction = [&](float value) { return span > 0 ? std::clamp((value - slider->Min()) / span, 0.0f, 1.0f) : 0.0f; };
            const float shown = Anim::To(IdOf(slider, 2), fraction(slider->Value()), Motion(t.motion.fast));
            const float h = S(6);
            dl->AddRectFilled(ImVec2(x0, right.y - h * 0.5f), ImVec2(x1, right.y + h * 0.5f), Col::White(0.10f * alpha), h);
            const float fillX = x0 + width * shown;
            if (fillX > x0 + 1)
            {
                const int first = dl->VtxBuffer.Size;
                dl->AddRectFilled(ImVec2(x0, right.y - h * 0.5f), ImVec2(fillX, right.y + h * 0.5f), t.color.accent, h);
                GradientPaint(dl, first, ImVec2(x0, 0), ImVec2(x1, 0), Col::Alpha(t.color.accentDeep, alpha),
                    Col::Alpha(t.color.accent, alpha));
            }
            // A tick at the default, so it's easy to find again. A live value has none.
            if (!slider->Live())
            {
                const float tick = x0 + width * fraction(slider->Default());
                dl->AddLine(ImVec2(tick, right.y - S(8)), ImVec2(tick, right.y + S(8)), Col::Alpha(t.color.ink, 0.62f * alpha), S(2));
            }
            if (lit)
                dl->AddCircleFilled(ImVec2(fillX, right.y), S(13), Col::Alpha(Lit(), 0.38f * alpha), 0);
            dl->AddCircleFilled(ImVec2(fillX, right.y), S(9), Col::Alpha(Col::White(), alpha), 0);
            // A slider's own wording can be empty for the values it doesn't name, and those show the number.
            std::string value = slider->ValueText();
            if (value.empty())
                value = std::format("{:g}{}", slider->Value(), slider->Unit());
            TextRight(dl, value, right.x, right.y, S(ValueSize), Col::Alpha(SetInk(slider, lit), alpha), Weight::SemiBold);
        }

        // The value at the right of a row, between the chevrons for left and right. A long one takes two lines. Returns the
        // width used. Draws only when asked, so a row can be measured first.
        float Value(ImDrawList* dl, const xt::Choice* choice, const std::string& text, ImVec2 right, float alpha, float width,
            bool lit, bool draw)
        {
            const float chevron = S(18);
            const auto& lines = Wrap(Weight::SemiBold, S(ValueSize), text, width - (chevron + S(4)) * 2, 2);
            const float used = Widest(Weight::SemiBold, S(ValueSize), lines);
            if (!draw)
                return used + (chevron + S(4)) * 2;
            const ImU32 mark = Col::Alpha(lit ? Lit() : T().color.inkFaint, alpha);
            const ImU32 ink = Col::Alpha(SetInk(choice, lit), alpha);
            const float edge = right.x - chevron - S(4);
            DrawIconCentred(dl, Icon::ChevronRight, ImVec2(right.x - chevron * 0.5f, right.y), chevron, mark, 1.3f);
            float y = right.y - S(10) * static_cast<float>(lines.size() - 1);
            for (const std::string& line : lines)
            {
                TextRight(dl, line, edge, y, S(ValueSize), ink, Weight::SemiBold);
                y += S(20);
            }
            DrawIconCentred(dl, Icon::ChevronLeft, ImVec2(edge - used - S(4) - chevron * 0.5f, right.y), chevron, mark, 1.3f);
            return used + (chevron + S(4)) * 2;
        }

        // How far through a list the view is, in the right gutter: a pill between two chevrons, like the other layout's
        // scrollbar. Nothing when the list fits. An arrow with nowhere left to go dims.
        void ScrollMark(ImDrawList* dl, float x, float top, float bottom, float scroll, float content)
        {
            const float most = content - (bottom - top);
            if (most <= 1 || bottom - top < S(72))
                return;
            const ImU32 accent = Lit();
            const float end = S(14);
            const float track = bottom - top - end * 2;
            const float pill = std::min(std::max(track * (bottom - top) / content, S(28)), track);
            const float at = top + end + (track - pill) * std::clamp(scroll / most, 0.0f, 1.0f);
            const float half = S(2);
            dl->AddRectFilled(ImVec2(x - half, at), ImVec2(x + half, at + pill), Col::Alpha(accent, 0.55f), half);
            DrawIconCentred(dl, Icon::ChevronUp, ImVec2(x, top + end * 0.5f), S(14),
                Col::Alpha(accent, scroll > 1 ? 0.6f : 0.25f), 1.2f);
            DrawIconCentred(dl, Icon::ChevronDown, ImVec2(x, bottom - end * 0.5f), S(14),
                Col::Alpha(accent, scroll < most - 1 ? 0.6f : 0.25f), 1.2f);
        }

        // ---------------------------------------------------------------- rows

        // The focused row, when its help or lock reason didn't fit under its label this frame. The strip over the
        // prompts shows it whole then, and only then, so it never repeats what the row already says.
        const xt::Feature* cutFocus = nullptr;

        bool HasArt(const xt::Feature* row)
        {
            return row && !look::IconOf(*row).Empty();
        }

        // The mark at the right edge of a row that A does something with: a chevron where it goes deeper, a round button
        // where it runs.
        Icon TrailOf(const xt::Feature* row)
        {
            if (Opens(row))
                return Icon::ChevronRight;
            const auto choice = dynamic_cast<const xt::Choice*>(row);
            return dynamic_cast<const xt::Button*>(row) || (choice && choice->run) ? Icon::Play : Icon::None;
        }

        float TrailRoom(const xt::Feature* row)
        {
            const Icon trail = TrailOf(row);
            return trail == Icon::Play ? S(RunSize + 12) : trail != Icon::None ? S(24) : 0.0f;
        }

        // As high as a switch, red all the time when it can't be undone. The focus fills it. A job that's still running
        // spins inside.
        void RunButton(ImDrawList* dl, const xt::Feature* row, ImVec2 centre, bool lit, float alpha)
        {
            const Theme& t = T();
            const auto button = dynamic_cast<const xt::Button*>(row);
            const bool danger = button && button->danger;
            const float r = S(RunSize) * 0.5f;
            const bool busy = Busy(row);
            if (lit && !busy)
            {
                const ImU32 from = danger ? t.color.danger : t.color.accent;
                const int first = dl->VtxBuffer.Size;
                dl->AddCircleFilled(centre, r, from, 0);
                GradientPaint(dl, first, centre - ImVec2(r, 0), centre + ImVec2(r, 0), from,
                    danger ? Col::Darken(t.color.danger, 0.15f) : t.color.accentDeep);
            }
            else
            {
                dl->AddCircleFilled(centre, r, danger ? Col::Alpha(t.color.danger, 0.10f * alpha) : Col::White(0.07f * alpha), 0);
                dl->AddCircle(centre, r - S(0.5f), danger ? Col::Alpha(t.color.danger, 0.50f * alpha) : Col::White(0.14f * alpha), 0, S(1));
            }
            if (busy)
                DrawSpinner(dl, centre, S(8), Lit());
            else
                DrawIconCentred(dl, Icon::Play, centre, S(14),
                    Col::Alpha(lit ? (danger ? Col::White() : t.color.onAccent) : danger ? t.color.danger : t.color.inkMute, alpha), 1.3f);
        }

        // What a line of text's well holds besides the text: the room at both ends, the gap and the pencil.
        constexpr float WellPad = 48;

        // How a row shares its width and how tall that makes it. The list lays out with it and the row draws with it,
        // so the two always agree.
        struct RowFit
        {
            float control = 0;
            // The most room the value's text gets.
            float valueRoom = 0;
            float labelWidth = 0;
            // What a row without a control of its own shows at the right, on up to two lines. Null for nothing.
            const std::vector<std::string>* value = nullptr;
            const std::vector<std::string>* label = nullptr;
            // The help, or why the row is locked. Null for neither.
            const std::vector<std::string>* under = nullptr;
            // The line under the label didn't fit whole, even on two lines.
            bool cut = false;
            float height = 0;
        };

        // `art` is set when a row of the card has a picture. Every row of that card then keeps the picture's column, so
        // the labels line up with each other and with the card's title.
        RowFit FitRow(const xt::Feature* row, float width, bool art)
        {
            RowFit fit;
            fit.height = S(RowHeight);
            if (const auto button = dynamic_cast<const xt::Button*>(row); button && button->primary)
                return fit;
            const float inner = width - S(16) - (art ? S(12) + S(ArtColumn) + S(12) : S(16));
            const float trail = TrailRoom(row);
            ImFont* medium = FontOf(Weight::Medium);
            if (dynamic_cast<const xt::Toggle*>(row))
                fit.control = S(52);
            else if (dynamic_cast<const xt::Slider*>(row))
                fit.control = S(236);
            else if (const auto choice = dynamic_cast<const xt::Choice*>(row))
            {
                // The room goes by the widest option and not the one shown, so the row keeps its shape as the choice
                // steps.
                const std::string* widest = &SelectedOf(choice);
                float most = 0;
                for (const std::string& option : choice->Options())
                    if (const float each = Measure(FontOf(Weight::SemiBold), S(ValueSize), option).x; each > most)
                    {
                        most = each;
                        widest = &option;
                    }
                // The value gets what the label leaves. A label that leaves too little goes on two lines first.
                const float room = inner - S(16) - trail;
                float label = Measure(medium, S(LabelSize), row->Label()).x + S(2);
                if (label + most + S(46) > room)
                    label = S(2) + Widest(Weight::Medium, S(LabelSize),
                                       Wrap(Weight::Medium, S(LabelSize), row->Label(), room * 0.5f, 2));
                fit.valueRoom = room - label;
                fit.control = trail + Value(nullptr, choice, *widest, {}, 0.0f, fit.valueRoom, false, false);
            }
            else
            {
                // A value gets whatever the label leaves, and a second line past that. A readout takes no focus, so
                // what the row cuts could never be read.
                const std::string text = row->ValueText();
                const float labelNeeds = Measure(medium, S(LabelSize), row->Label()).x + S(24);
                fit.valueRoom = std::max(S(170), inner - trail - labelNeeds);
                if (dynamic_cast<const xt::TextField*>(row))
                    fit.control = std::clamp(Measure(FontOf(Weight::SemiBold), S(ValueSize), text).x + S(WellPad), S(120), fit.valueRoom);
                else if (!text.empty())
                    fit.value = &Wrap(Weight::Medium, S(ValueSize), text, fit.valueRoom, 2);
                if (fit.control <= 0)
                    fit.control = trail + (fit.value ? Widest(Weight::Medium, S(ValueSize), *fit.value) : 0.0f);
            }

            // The label, then the help or the reason the row is locked, each on up to two lines. The row grows to hold
            // them, so help that doesn't fit beside a wide control is still on the row.
            fit.labelWidth = inner - fit.control - S(16);
            fit.label = &Wrap(Weight::Medium, S(LabelSize), row->Label(), fit.labelWidth, 2);
            const std::string blocked = row->Blocked();
            const std::string& under = blocked.empty() ? row->Help() : blocked;
            size_t lines = 0;
            if (!under.empty())
            {
                fit.under = &Wrap(Weight::Regular, S(HelpSize), under, fit.labelWidth - (blocked.empty() ? 0.0f : S(20)), 2);
                lines = fit.under->size();
                // Whole, the lines hold every character and a space between each two.
                size_t held = lines - 1;
                for (const std::string& line : *fit.under)
                    held += line.size();
                fit.cut = held != under.size();
            }
            fit.height = std::max(S(RowHeight),
                S(24) * static_cast<float>(fit.label->size()) + S(20) * static_cast<float>(lines) + S(20));
            return fit;
        }

        void DrawFeature(ImDrawList* dl, xt::Feature* row, ImVec2 min, ImVec2 max, bool focused, float alpha, bool art)
        {
            const Theme& t = T();
            const bool locked = !row->Blocked().empty();
            const float pad = S(16);
            const float left = art ? min.x + S(12) + S(ArtColumn) + S(12) : min.x + pad;
            const float cy = (min.y + max.y) * 0.5f;
            const ImVec2 right(max.x - pad, cy);
            const float controlAlpha = alpha * (locked ? 0.45f : 1.0f);
            const bool lit = focused && !locked;

            // The main action of a list is a filled accent button, so it can't be mistaken for a row to step into.
            if (const auto button = dynamic_cast<xt::Button*>(row); button && button->primary)
            {
                const ImVec2 a(min.x + S(4), min.y + S(8)), b(max.x - S(4), max.y - S(8));
                const int first = dl->VtxBuffer.Size;
                // A job that's still running dims the button, since it takes no press until it's done.
                const float fill = controlAlpha * (Busy(row) ? 0.6f : 1.0f);
                dl->AddRectFilled(a, b, Col::Alpha(t.color.accent, fill), S(12));
                GradientPaint(dl, first, a, ImVec2(b.x, a.y), Col::Alpha(t.color.accent, fill), Col::Alpha(t.color.accentDeep, fill));
                // A result shows as a toast, so the button keeps its name.
                const std::string& label = row->Label();
                const ImVec2 extent = Measure(FontOf(Weight::SemiBold), S(LabelSize), label);
                Text(dl, label, (a.x + b.x) * 0.5f - extent.x * 0.5f, cy, S(LabelSize), Col::Alpha(t.color.onAccent, alpha),
                    Weight::SemiBold);
                PressPulse(dl, row, a, b, alpha);
                if (focused)
                    ButtonRing(dl, a, b, S(12));
                // The button has no room for a second line, so the strip over the prompts says what it does or why it
                // can't.
                if (focused && (locked || !row->Help().empty()))
                    cutFocus = row;
                return;
            }
            const RowFit fit = FitRow(row, max.x - min.x, art);
            PressPulse(dl, row, ImVec2(min.x, min.y + S(3)), ImVec2(max.x, max.y - S(3)), alpha);

            float edge = right.x;
            if (const Icon trail = TrailOf(row); trail != Icon::None)
            {
                if (trail == Icon::Play)
                    RunButton(dl, row, ImVec2(edge - S(RunSize) * 0.5f, cy), lit, controlAlpha);
                else
                    DrawIconCentred(dl, trail, ImVec2(edge - S(9), cy), S(18), Col::Alpha(lit ? Lit() : t.color.inkFaint, controlAlpha),
                        1.3f);
                edge -= TrailRoom(row);
            }
            if (const auto toggle = dynamic_cast<xt::Toggle*>(row))
                Switch(dl, row, toggle->On(), right, controlAlpha);
            else if (const auto slider = dynamic_cast<xt::Slider*>(row))
                SliderBar(dl, slider, right, controlAlpha, lit);
            else if (const auto choice = dynamic_cast<xt::Choice*>(row))
                Value(dl, choice, SelectedOf(choice), ImVec2(edge, cy), controlAlpha, fit.valueRoom, lit, true);
            else if (dynamic_cast<const xt::TextField*>(row))
            {
                const ImVec2 a(right.x - fit.control, cy - S(18)), b(right.x, cy + S(18));
                dl->AddRectFilled(a, b, Col::Alpha(t.color.well, controlAlpha), S(8));
                dl->AddRect(a, b, Col::Alpha(t.color.stroke, controlAlpha), S(8), 0, S(1));
                const std::string text = row->ValueText();
                Text(dl, text.empty() ? "Empty" : text, a.x + S(12), cy, S(ValueSize),
                    Col::Alpha(text.empty() ? t.color.inkFaint : t.color.ink, controlAlpha), text.empty() ? Weight::Medium : Weight::SemiBold,
                    Face::Body, fit.control - S(WellPad - 1));
                DrawIconCentred(dl, Icon::Pencil, ImVec2(b.x - S(18), cy), S(15), Col::Alpha(lit ? Lit() : t.color.inkFaint, controlAlpha),
                    1.3f);
            }
            // A result shows as a toast, never here, since most don't fit a row.
            else if (fit.value)
            {
                float y = cy - S(10) * static_cast<float>(fit.value->size() - 1);
                for (const std::string& line : *fit.value)
                {
                    TextRight(dl, line, edge, y, S(ValueSize), Col::Alpha(lit ? PlateMute() : t.color.inkMute, controlAlpha), Weight::Medium);
                    y += S(20);
                }
            }

            // A picture in its own colours only takes the alpha, so a locked one dims by that and not by the faint ink.
            if (const IconRef icon = look::IconOf(*row); !icon.Empty())
                ui::icons::Draw(icon.game, ImVec2(min.x + S(12) + S(ArtColumn) * 0.5f, cy), S(ArtSize),
                    Col::Alpha(t.color.ink, controlAlpha), S(ArtColumn), dl);

            // The strip over the prompts has the focused row's help or reason whole when two lines still cut it.
            if (fit.cut && focused)
                cutFocus = row;
            const ImU32 labelColour = Col::Alpha(locked ? t.color.inkFaint : lit ? Col::White() : t.color.ink, alpha);
            if (!fit.under)
            {
                TextLines(dl, *fit.label, left, cy, S(LabelSize), S(24), labelColour);
                return;
            }
            const float block = S(24) * static_cast<float>(fit.label->size()) + S(20) * static_cast<float>(fit.under->size());
            float y = cy - block * 0.5f + S(11);
            for (const std::string& line : *fit.label)
            {
                Text(dl, line, left, y, S(LabelSize), labelColour, Weight::Medium);
                y += S(24);
            }
            y -= S(1);
            float x = left;
            if (locked)
            {
                DrawIconCentred(dl, Icon::Lock, ImVec2(x + S(8), y), S(16), Col::Alpha(t.color.inkMute, alpha));
                x += S(20);
            }
            for (const std::string& line : *fit.under)
            {
                Text(dl, line, x, y, S(HelpSize), Col::Alpha(lit ? PlateMute() : t.color.inkMute, alpha));
                y += S(20);
            }
        }

        void PageTile(ImDrawList* dl, const catalog::Page& page, ImVec2 min, float size, float radius)
        {
            DrawIconTile(dl, min, min + ImVec2(size, size), look::ToneOf(page), look::IconOf(page), radius);
        }

        // A page in the list: its tile and its name. The focused one also has its tabs, how much is on and a chevron.
        void DrawPageItem(ImDrawList* dl, const catalog::Page& page, ImVec2 min, ImVec2 max, bool focused)
        {
            const Theme& t = T();
            const float cy = (min.y + max.y) * 0.5f;
            const float tile = S(40);
            const float shown = Anim::ToSnapFirst(IdOf(&page), focused ? 1.0f : 0.0f, Motion(t.motion.fast));
            float x = min.x + S(14);
            PageTile(dl, page, ImVec2(x, cy - tile * 0.5f), tile, S(12));
            x += tile + S(14);
            float right = max.x - S(16);
            std::string tabs;
            if (page.tabs.size() > 1)
                for (const auto& tab : page.tabs)
                    tabs += (tabs.empty() ? "" : "  \xC2\xB7  ") + tab.name;
            if (shown > 0.01f)
            {
                const int first = dl->VtxBuffer.Size;
                DrawIconCentred(dl, Icon::ChevronRight, ImVec2(right - S(9), cy), S(18), Lit(), 1.3f);
                right -= S(18) + S(14);
                if (const int on = OnIn(page); on > 0)
                {
                    right -= OnPill(dl, on, 0, cy, S(24), true, false);
                    OnPill(dl, on, right, cy, S(24), true, true);
                    right -= S(14);
                }
                if (!tabs.empty())
                    Text(dl, tabs, x, cy + S(12), S(HelpSize), PlateMute(), Weight::Medium, Face::Body, right - x);
                Dim(dl, first, shown);
            }
            const float lift = tabs.empty() ? 0.0f : S(11) * shown;
            Text(dl, page.name, x, cy - lift, S(CardTitleSize), Col::Mix(t.color.ink, Col::White(), shown), Weight::Medium, Face::Display,
                right - x);
        }

        // ---------------------------------------------------------------- the sheet

        struct Sheet
        {
            ImVec2 min;
            ImVec2 max;
        };

        // How tall the list's content wanted the sheet last frame. Zero takes the whole height.
        float neededHeight = 0;

        Sheet Place(ImVec2 screen, float shown)
        {
            const bool rightSide = OnRight();
            const float margin = S(Margin);
            const float width = std::min(S(SheetWidth), screen.x - margin * 2);
            const float slide = (1.0f - shown) * S(24) * (rightSide ? 1.0f : -1.0f);
            const float x = (rightSide ? screen.x - margin - width : margin) + slide;
            return {ImVec2(std::round(x), margin), ImVec2(std::round(x + width), screen.y - margin)};
        }

        // The levels past a tab, like "Basics › Saved Spot". When it's too long the first parts go, so the one the player
        // is on always shows.
        void DrawPath(ImDrawList* dl, float left, float right, float cy)
        {
            const Theme& t = T();
            const auto& pages = catalog::Pages();
            std::vector<std::string> parts;
            for (const Level& level : stack)
            {
                if (level.kind == Kind::Tab || level.kind == Kind::Browse)
                    parts.push_back(pages[level.page].tabs.size() > 1 ? pages[level.page].tabs[level.tab].name : pages[level.page].name);
                else if (level.kind == Kind::Find)
                    parts.insert(parts.end(), {"Search", findQuery});
                else if (const auto browser = dynamic_cast<const xt::Browser*>(level.of))
                    parts.push_back(browser->Selecting()        ? std::format("{} Selected", browser->MarkCount())
                                    : browser->SelectedEntry() ? browser->SelectedEntry()->name
                                                               : "More");
                else if (level.of)
                    parts.push_back(level.of->Label());
            }
            const float size = S(CaptionSize + 1), arrow = S(14), gap = S(8);
            ImFont* font = FontOf(Weight::SemiBold);
            float x = left;
            // The welcome has nothing to go back to.
            if (stack.back().of != WelcomeRow())
            {
                DrawIconCentred(dl, Icon::ChevronLeft, ImVec2(x + arrow * 0.5f, cy), arrow, t.color.inkFaint, 1.3f);
                x += arrow + gap;
            }
            const auto needs = [&] {
                float width = -(arrow + gap * 2);
                for (const std::string& part : parts)
                    width += Measure(font, size, part).x + arrow + gap * 2;
                return width;
            };
            for (bool whole = true; parts.size() > 1 && needs() > right - x; whole = false)
            {
                if (!whole)
                    parts.erase(parts.begin());
                if (parts.size() > 1)
                    parts.front() = "...";
            }
            for (size_t i = 0; i < parts.size(); ++i)
            {
                const bool last = i + 1 == parts.size();
                x += Text(dl, parts[i], x, cy, size, last ? t.color.ink : t.color.inkFaint, Weight::SemiBold, Face::Body,
                         last ? right - x : 0.0f) +
                     gap;
                if (!last)
                    DrawIconCentred(dl, Icon::ChevronRight, ImVec2(x + arrow * 0.5f, cy), arrow, t.color.inkFaint, 1.3f);
                x += arrow + gap;
            }
        }

        // One of the bumpers at the end of what it steps through. It dims while a question or the keyboard is up, since it
        // doesn't step then.
        void DrawBumper(ImDrawList* dl, Hint hint, float x, float cy, float alpha)
        {
            prompts::DrawHint(dl, prompts::Device(), hint, ImVec2(x, cy), S(PromptHeight),
                alpha * (typing.row || confirm.row ? 0.35f : 1.0f));
        }

        // Where LB and RB are, from 0 at the ends of the tabs to 1 at the ends of a browser's categories, which they step
        // first. They glide between the two when the tab changes. Asked once a frame.
        float BumpersDown()
        {
            static bool stepped = false;
            const Level& top = stack.back();
            const bool steps = top.kind == Kind::Tab || top.kind == Kind::Browse;
            const bool down = top.kind == Kind::Browse && Categorised(BrowserOf(top.page, top.tab));
            const float at = Anim::ToSnapFirst(ImGui::GetID("##padbumpers"), down ? 1.0f : 0.0f, stepped ? Motion(T().motion.fast) : 0.0f);
            stepped = steps;
            return at;
        }

        // The page LB or RB goes to on one more press, where the tabs are. It stays inside left and right.
        void DrawLeaving(ImDrawList* dl, const Leaving& to, float left, float right, float cy, float alpha)
        {
            const auto& pages = catalog::Pages();
            if (alpha <= 0.0f || to.to < 0 || to.to >= static_cast<int>(pages.size()))
                return;
            const Theme& t = T();
            const auto& page = pages[to.to];
            const Hint hint = to.direction > 0 ? Hint::NextTab : Hint::PrevTab;
            const char* words = "Press again for";
            // A key fills its whole height and a bumper doesn't, so a key is smaller and has more room around it.
            const bool key = prompts::Device() == input::Device::Keyboard;
            const float hintH = S(key ? 24.0f : PromptHeight), half = S(key ? 34.0f : TabHeight) * 0.5f;
            const float inset = S(12), end = S(key ? 6.0f : 8.0f), gap = S(8), tile = S(20);
            const float cap = prompts::HintWidth(prompts::Device(), hint, hintH);
            const float wordsW = Measure(FontOf(Weight::Medium), S(CaptionSize), words).x + gap;
            const float nameW = Measure(FontOf(Weight::SemiBold), S(CaptionSize), page.name).x + S(1);
            const float rest = inset + tile + gap + gap + cap + end;
            const bool whole = wordsW + nameW + rest <= right - left;
            const float width = std::min((whole ? wordsW : 0.0f) + nameW + rest, right - left);
            const int first = dl->VtxBuffer.Size;
            const ImVec2 a(std::round(right - width), cy - half), b(right, cy + half);
            dl->AddRectFilled(a, b, Wash(), S(8));
            dl->AddRect(a, b, Lit(), S(8), 0, S(1));
            float x = a.x + inset;
            if (whole)
            {
                Text(dl, words, x, cy, S(CaptionSize), t.color.inkMute, Weight::Medium);
                x += wordsW;
            }
            PageTile(dl, page, ImVec2(x, cy - tile * 0.5f), tile, S(6));
            x += tile + gap;
            const float capX = right - end - cap;
            Text(dl, page.name, x, cy, S(CaptionSize), t.color.ink, Weight::SemiBold, Face::Body, capX - gap - x);
            prompts::DrawHint(dl, prompts::Device(), hint, ImVec2(capX, cy), hintH);
            Dim(dl, first, alpha);
        }

        // How far the next page's name has taken the place of the tabs, from 0 to 1. Asked once a frame, and `shown` keeps
        // the page while it goes away again.
        float LeavingShown(Leaving& shown)
        {
            const bool asking = Asking() && !typing.row && !confirm.row;
            if (asking)
                shown = leaving;
            const bool gone = !asking && stack.back().page != shown.from;
            return Anim::To(ImGui::GetID("##padleaving"), asking ? 1.0f : 0.0f, gone ? 0.0f : Motion(T().motion.fast));
        }

        // The page and its tabs, with room at their ends for LB and RB while those are up here. Past a tab it's the way
        // back. Returns where LB goes, or nothing when there are no tabs to step.
        std::optional<float> DrawWhere(ImDrawList* dl, float left, float right, float cy, float bumpersDown, const Leaving& next,
            float leaves)
        {
            const Theme& t = T();
            const Level& top = stack.back();
            if (top.kind != Kind::Tab && top.kind != Kind::Browse)
            {
                DrawPath(dl, left, right, cy);
                return std::nullopt;
            }
            const auto& page = catalog::Pages()[top.page];
            const float tile = S(24), nameSize = S(18), end = S(14), inset = S(10), gap = S(2);
            PageTile(dl, page, ImVec2(left, cy - tile * 0.5f), tile, S(7));
            const float x = left + tile + S(10);
            // The tabs go before the next page's name comes, so the two are never mixed.
            const float cue = std::clamp(leaves * 2.0f - 1.0f, 0.0f, 1.0f);
            const auto name = [&](float room) {
                const float used = Text(dl, page.name, x, cy, nameSize, t.color.ink, Weight::Medium, Face::Display, room);
                DrawLeaving(dl, next, x + used + S(16), right, cy, cue);
            };
            if (page.tabs.size() < 2)
            {
                if (CanRing() && !Categorised(BrowserOf(top.page, top.tab)) && !typing.row && !confirm.row)
                    right -= prompts::DrawRow(dl, {{Hint::Tabs, "Page"}}, ImVec2(right, cy), S(PromptHeight), S(CaptionSize), true) + S(16);
                name(right - x);
                return std::nullopt;
            }

            ImFont* font = FontOf(Weight::SemiBold);
            const float capW = prompts::HintWidth(prompts::Device(), Hint::NextTab, S(PromptHeight));
            const float ends = (capW + end) * (1.0f - bumpersDown);
            const float avail = right - x - ends * 2 - S(16);
            const float wanted = avail - Measure(FontOf(Weight::Medium, Face::Display), nameSize, page.name, Face::Display).x - S(1);
            // The other tabs say how much is on in them, when there's room for that. The one that's open shows it itself.
            std::vector<std::string> counts(page.tabs.size());
            for (size_t i = 0; i < counts.size(); ++i)
                if (const int on = static_cast<int>(i) == top.tab ? 0 : OnIn(page.tabs[i]))
                    counts[i] = std::to_string(on);
            const auto widthOf = [&](size_t i) {
                return inset * 2 + Measure(font, S(CaptionSize), page.tabs[i].name).x +
                       (counts[i].empty() ? 0.0f : S(6) + Measure(font, S(CaptionSize), counts[i]).x);
            };
            const auto widthOfAll = [&] {
                float width = -gap;
                for (size_t i = 0; i < counts.size(); ++i)
                    width += widthOf(i) + gap;
                return width;
            };
            float total = widthOfAll();
            if (total > wanted)
            {
                std::ranges::fill(counts, std::string());
                total = widthOfAll();
            }
            // A long page name gives way until the open tab and some of its neighbours show.
            const float least = std::min({total, std::max(S(200), widthOf(static_cast<size_t>(top.tab)) + S(112)), avail - S(48)});
            const float room = std::min(total, std::max(wanted, least));
            name(avail - room);
            const float x1 = right - ends, x0 = x1 - room;

            float middle = 0;
            for (size_t i = 0; i <= static_cast<size_t>(top.tab); ++i)
                middle += i == static_cast<size_t>(top.tab) ? widthOf(i) * 0.5f : widthOf(i) + gap;
            const float slide = SlideTo(SubId(0x7A65D31Fu, static_cast<unsigned>(top.page)), middle, total, room);
            const float half = S(TabHeight) * 0.5f;
            const int first = dl->VtxBuffer.Size;
            dl->PushClipRect(ImVec2(x0, cy - half), ImVec2(x1, cy + half), true);
            float at = std::round(x0 - slide);
            for (size_t i = 0; i < counts.size(); ++i)
            {
                const bool on = static_cast<int>(i) == top.tab;
                const ImVec2 a(at, cy - half), b(at + widthOf(i), cy + half);
                if (on)
                {
                    dl->AddRectFilled(a, b, Wash(), S(8));
                    // The same shape cut down to its bottom edge, so the line follows the corners.
                    dl->PushClipRect(ImVec2(a.x, b.y - S(2)), b, true);
                    dl->AddRectFilled(a, b, Lit(), S(8));
                    dl->PopClipRect();
                }
                const float used = Text(dl, page.tabs[i].name, at + inset, cy, S(CaptionSize), on ? t.color.ink : t.color.inkFaint,
                    Weight::SemiBold);
                if (!counts[i].empty())
                    Text(dl, counts[i], at + inset + used + S(6), cy, S(CaptionSize), Lit(), Weight::SemiBold);
                at = b.x + gap;
            }
            dl->PopClipRect();
            FadeEnds(dl, first, x0, x1, S(56), slide, total);
            Dim(dl, first, std::clamp(1.0f - leaves * 2.0f, 0.0f, 1.0f));
            return x0 - capW - end;
        }

        // The menu search, over the page list. The plate is drawn before it.
        void DrawFind(ImDrawList* dl, ImVec2 min, ImVec2 max, bool focused)
        {
            const Theme& t = T();
            const float cy = (min.y + max.y) * 0.5f;
            dl->AddRectFilled(min, max, Col::White(0.04f), S(12));
            if (!focused)
                dl->AddRect(min, max, t.color.strokeSoft, S(12), 0, S(1));
            const ImU32 ink = focused ? PlateMute() : t.color.inkFaint;
            DrawIconCentred(dl, Icon::Search, ImVec2(min.x + S(25), cy), S(18), ink, 1.2f);
            const float cap = prompts::HintWidth(prompts::Device(), Hint::Reset, S(PromptHeight));
            prompts::DrawHint(dl, prompts::Device(), Hint::Reset, ImVec2(max.x - S(12) - cap, cy), S(PromptHeight));
            Text(dl, "Search every page", min.x + S(46), cy, S(ValueSize), ink, Weight::Medium, Face::Body, max.x - S(24) - cap - min.x - S(46));
        }

        std::vector<Prompt> saidPrompts;

        // What A does, what the D-pad changes, X, Y, then B. Moving the focus goes without saying.
        std::vector<Prompt> PromptsFor(xt::Feature* focused)
        {
            const Level& top = stack.back();
            std::vector<Prompt> list;
            const bool keyboard = prompts::Device() == input::Device::Keyboard;
            if (typing.row)
            {
                if (keyboard)
                    return {{Hint::Enter, "Keep"}, {Hint::Escape, "Cancel"}};
                // The other buttons are on the keys they press.
                return {{Hint::Select, "Type"}, {Hint::Back, "Cancel"}};
            }
            if (confirm.row)
                return {{Hint::Select, "Select"}, {Hint::Change, "Choose"}, {Hint::Back, "Cancel"}};
            if (top.kind == Kind::Pick)
            {
                const auto choice = dynamic_cast<const xt::Choice*>(top.of);
                list.push_back({Hint::Select, "Pick"});
                if (choice && choice->Count() > PickJump * 2)
                    list.push_back({Hint::Change, "Jump"});
                list.push_back({Hint::Back, "Back"});
                return list;
            }
            if (top.kind == Kind::Browse)
            {
                xt::Browser* browser = BrowserOf(top.page, top.tab);
                if (!browser)
                    return {{Hint::Back, "Back"}};
                if (top.bar >= 0)
                {
                    const auto bar = BarOf(*browser);
                    const xt::Feature* cell = bar[static_cast<size_t>(std::min(top.bar, static_cast<int>(bar.size()) - 1))];
                    list.push_back(
                        {Hint::Select, cell == browser->search ? "Search" : cell == browser->view ? "Switch" : cell->Label()});
                }
                else
                {
                    if (browser->Selecting() && browser->SelectedEntry())
                        list.push_back({Hint::Select, browser->Marked(browser->Selected()) ? "Deselect" : "Select"});
                    else if (browser->SelectedEntry() && browser->run->Blocked().empty() && !Busy(browser->run))
                        list.push_back({Hint::Select, browser->run->Label()});
                    if (!browser->Grid() && CountsHere(*browser))
                        list.push_back({Hint::Change, browser->amount->Label()});
                }
                if (HasMore(browser))
                    list.push_back({Hint::Options, browser->Selecting() ? "Actions" : "More"});
                // An empty list has room for the same words its line and the other layout's button use.
                list.push_back({Hint::Reset, !Filtered(*browser)       ? "Search"
                                             : browser->Shown().empty() ? "Show Everything"
                                                                        : "Clear"});
                list.push_back({Hint::Back, browser->Selecting() && top.bar < 0 ? "Stop" : stack.size() > 1 ? "Back" : "Close"});
                return list;
            }

            // Y is on the search itself.
            if (top.kind == Kind::Home)
                list.push_back({Hint::Select, top.bar >= 0 ? "Search" : "Open"});
            else if (focused)
            {
                const bool usable = Usable(focused);
                const auto button = dynamic_cast<xt::Button*>(focused);
                const auto choice = dynamic_cast<xt::Choice*>(focused);
                if (usable && !Busy(focused))
                {
                    const char* select = button && !button->link.empty()   ? "Open"
                                       : button || (choice && choice->run) ? "Run"
                                       : Opens(focused)                    ? "Open"
                                       : dynamic_cast<xt::TextField*>(focused) ? "Edit"
                                       : dynamic_cast<xt::Toggle*>(focused)    ? "Toggle"
                                       : dynamic_cast<xt::Slider*>(focused)    ? "Type"
                                                                           : "List";
                    list.push_back({Hint::Select, select});
                }
                // A toggle only has the one thing to do, so it gets the one prompt.
                if (usable && (dynamic_cast<xt::Slider*>(focused) || choice))
                    list.push_back({Hint::Change, "Change"});
                if (look::HasOptions(focused) && !Opens(focused))
                    list.push_back({Hint::Options, "Options"});
                else if (ListsOnOptions(focused))
                    list.push_back({Hint::Options, "List"});
                if (const char* word = ResetWord(focused))
                    list.push_back({Hint::Reset, word});
            }
            // The welcome stays until Done, so there's no going back from it. It's also where a new player learns to move.
            if (top.of == WelcomeRow())
                list.push_back({Hint::Move, "Move"});
            else
                list.push_back({Hint::Back, stack.size() > 1 ? "Back" : "Close"});
            // LB and RB show on the line under the title, beside the tab they change.
            return list;
        }

        // Lays the prompts out on one line at the bottom, never two, so the list keeps its height. What A does is bright, and
        // Back keeps its place at the right end. A line that doesn't fit closes its gaps, then shrinks a little, then drops
        // prompts from before Back. Returns the height used.
        float DrawPrompts(ImDrawList* dl, const std::vector<Prompt>& list, ImVec2 bottomLeft, float width, bool draw)
        {
            std::vector<Prompt> line;
            for (Prompt prompt : list)
                if (prompts::HintWidth(prompts::Device(), prompt.hint, S(PromptHeight)) > 0)
                {
                    prompt.strong = prompt.hint == Hint::Select || prompt.hint == Hint::Enter;
                    line.push_back(std::move(prompt));
                }

            float scale = 1.0f;
            float gap = 0;
            const auto widthOf = [&](const Prompt& prompt) {
                return prompts::RowWidth({prompt}, S(PromptHeight) * scale, S(PromptLabelSize) * scale);
            };
            const auto fits = [&](float least) {
                for (scale = 1.0f; scale > least - 0.01f; scale -= 0.05f)
                    for (gap = 22; gap >= 12; gap -= 5)
                    {
                        float used = -S(gap);
                        for (const Prompt& prompt : line)
                            used += S(gap) + widthOf(prompt);
                        if (used <= width)
                            return true;
                    }
                scale = least;
                gap = 12;
                return false;
            };
            while (!fits(0.85f) && line.size() > 2)
                line.erase(line.end() - 2);

            const float h = S(PromptHeight) * scale;
            const float height = h + S(10);
            if (draw)
            {
                float x = bottomLeft.x;
                for (const Prompt& prompt : line)
                {
                    if (prompt.hint == Hint::Back || prompt.hint == Hint::Escape)
                        x = bottomLeft.x + width - widthOf(prompt);
                    x += prompts::DrawRow(dl, {prompt}, ImVec2(x, bottomLeft.y - height * 0.5f), h, S(PromptLabelSize) * scale) + S(gap);
                }
            }
            return height;
        }

        // Dims the sheet down to the prompts, which stay readable since they're what the dialog uses.
        void Veil(ImDrawList* dl, const Sheet& sheet, float listBottom)
        {
            dl->AddRectFilled(sheet.min, ImVec2(sheet.max.x, listBottom), Col::Alpha(T().color.veil, 0.6f), S(12),
                ImDrawFlags_RoundCornersTop);
        }

        // How tall the question's box is in a sheet this wide.
        float ConfirmHeight(float sheetWidth)
        {
            const float pad = S(24);
            const float width = sheetWidth - S(Gutter) * 2;
            const ImVec2 textExtent = FontOf(Weight::Regular)->CalcTextSizeA(Em(S(HelpSize + 1)), FLT_MAX, width - pad * 2,
                confirm.row->confirm.c_str());
            return pad * 2 + S(30) + S(12) + textExtent.y + S(24) + S(52);
        }

        void DrawConfirm(ImDrawList* dl, const Sheet& sheet, float listBottom)
        {
            const Theme& t = T();
            const float pad = S(24);
            const float width = sheet.max.x - sheet.min.x - S(Gutter) * 2;
            ImFont* body = FontOf(Weight::Regular);
            const float textSize = S(HelpSize + 1);
            const float height = ConfirmHeight(sheet.max.x - sheet.min.x);
            const ImVec2 min(sheet.min.x + S(Gutter), (sheet.min.y + listBottom) * 0.5f - height * 0.5f);
            const ImVec2 max(min.x + width, min.y + height);
            Veil(dl, sheet, listBottom);
            DropShadow(dl, min, max, S(16), t.elev.modal);
            dl->AddRectFilled(min, max, t.color.surface, S(16));
            dl->AddRect(min, max, t.color.stroke, S(16), 0, S(1));
            float y = min.y + pad + S(15);
            Text(dl, confirm.row->Label(), min.x + pad, y, S(TitleSize), t.color.ink, Weight::SemiBold, Face::Display,
                width - pad * 2);
            y += S(15) + S(12);
            dl->AddText(body, Em(textSize), ImVec2(min.x + pad, y), t.color.inkMute, confirm.row->confirm.c_str(), nullptr,
                width - pad * 2);
            const float buttonY = max.y - pad - S(52);
            // Half each, unless the action's name needs more. Then Cancel gives up what it doesn't need, and a name that
            // still doesn't fit is drawn smaller.
            const float room = width - pad * 2 - S(12);
            ImFont* labelFont = FontOf(Weight::SemiBold);
            const float cancelNeeds = Measure(labelFont, S(LabelSize - 2), "Cancel").x + S(48);
            const float sureNeeds = Measure(labelFont, S(LabelSize - 2), confirm.row->Label()).x + S(48);
            const float sureW = std::clamp(sureNeeds, room * 0.5f, std::max(room * 0.5f, room - cancelNeeds));
            const float widths[2] = {room - sureW, sureW};
            for (int i = 0; i < 2; ++i)
            {
                const bool sure = i == 1;
                const ImVec2 a(min.x + pad + (sure ? widths[0] + S(12) : 0.0f), buttonY);
                const ImVec2 b(a.x + widths[i], buttonY + S(52));
                const bool focusedButton = confirm.sure == sure;
                if (sure)
                {
                    // Red only for what can't be undone.
                    const ImU32 from = confirm.row->danger ? t.color.danger : t.color.accent;
                    const ImU32 to = confirm.row->danger ? Col::Darken(t.color.danger, 0.15f) : t.color.accentDeep;
                    const int first = dl->VtxBuffer.Size;
                    dl->AddRectFilled(a, b, from, S(12));
                    GradientPaint(dl, first, a, ImVec2(b.x, a.y), from, to);
                }
                else
                    dl->AddRectFilled(a, b, Col::White(0.07f), S(12));
                if (focusedButton && sure)
                    ButtonRing(dl, a, b, S(12));
                else if (focusedButton)
                    Plate(dl, a, b, S(12));
                // The button says what it does, like the other layout's.
                const std::string label = sure ? confirm.row->Label() : "Cancel";
                const float inside = widths[i] - S(32);
                float size = S(LabelSize - 2);
                ImVec2 extent = Measure(labelFont, size, label);
                if (extent.x > inside)
                {
                    size = std::max(size * 0.8f, size * inside / extent.x);
                    extent = Measure(labelFont, size, label);
                }
                Text(dl, label, std::max(a.x + S(16), (a.x + b.x) * 0.5f - extent.x * 0.5f), (a.y + b.y) * 0.5f, size,
                    sure && !confirm.row->danger ? t.color.onAccent : sure || focusedButton ? Col::White() : t.color.ink,
                    Weight::SemiBold, Face::Body, inside);
            }
        }

        constexpr float KeyHeight = 48;
        constexpr float NumberKeyHeight = 56;

        // One key of the keyboard or the number pad. A key that a button also presses shows that button.
        struct KeyLook
        {
            std::string label;
            float size = 0;
            Face face = Face::Body;
            Hint hint = Hint::Move;
            bool focused = false;
            bool done = false;
            bool on = false;
        };

        void DrawKey(ImDrawList* dl, ImVec2 a, ImVec2 b, const KeyLook& key)
        {
            const Theme& t = T();
            const bool special = key.done || key.hint != Hint::Move;
            if (key.done)
            {
                const int first = dl->VtxBuffer.Size;
                dl->AddRectFilled(a, b, t.color.accent, S(8));
                GradientPaint(dl, first, a, ImVec2(b.x, a.y), t.color.accent, t.color.accentDeep);
            }
            else
                dl->AddRectFilled(a, b, key.on ? Wash() : Col::White(special ? 0.05f : 0.07f), S(8));
            if (key.focused && key.done)
                ButtonRing(dl, a, b, S(8));
            else if (key.focused)
                Plate(dl, a, b, S(8));

            // A keyboard types straight into the line, so it has no buttons for these.
            const input::Device device = prompts::Device();
            const bool hinted = special && device != input::Device::Keyboard;
            const Weight weight = special ? Weight::SemiBold : Weight::Medium;
            float hintH = hinted ? S(23) : 0.0f, gap = hinted ? S(7) : 0.0f, size = key.size;
            const auto needs = [&] {
                const float cap = hinted ? prompts::HintWidth(device, key.hint, hintH) + gap : 0.0f;
                return cap + Measure(FontOf(weight, key.face), size, key.label, key.face).x;
            };
            if (const float share = (b.x - a.x - S(8)) / needs(); share < 1)
            {
                hintH *= share;
                gap *= share;
                size *= share;
            }
            float x = (a.x + b.x - needs()) * 0.5f;
            const float cy = (a.y + b.y) * 0.5f;
            if (hinted)
            {
                const int first = dl->VtxBuffer.Size;
                const float used = prompts::DrawHint(dl, device, key.hint, ImVec2(x, cy), hintH);
                // The button is drawn light, which is lost on Done under a pale accent.
                if (key.done)
                    GradientPaint(dl, first, ImVec2(x, cy), ImVec2(x + used, cy), t.color.onAccent, t.color.onAccent);
                x += used + gap;
            }
            Text(dl, key.label, x, cy, size, key.done ? t.color.onAccent : key.focused ? Col::White() : t.color.ink, weight, key.face);
        }

        // What the number pad takes, like "50 to 300", with the default after it.
        std::string RangeOf(const xt::Slider& slider)
        {
            const auto named = [&](float value) {
                const std::string text = slider.text ? slider.text(value) : std::string();
                return text.empty() ? std::format("{:g}", value) : text;
            };
            const std::string range = std::format("{} to {}", named(slider.Min()), named(slider.Max()));
            return slider.Live() ? range : std::format("{}  \xC2\xB7  Default {}", range, named(slider.Default()));
        }

        // How tall the on-screen keyboard's box is.
        float KeyboardHeight()
        {
            const auto rows = static_cast<float>(typing.slider ? 4 : Keys().size());
            const float gridH = S(typing.slider ? NumberKeyHeight : KeyHeight) * rows + S(8) * (rows - 1);
            return S(20) * 2 + S(30) + S(10) + S(56) + S(16) + gridH;
        }

        void DrawKeyboard(ImDrawList* dl, const Sheet& sheet, float listBottom)
        {
            const Theme& t = T();
            const float pad = S(20);
            const float width = sheet.max.x - sheet.min.x - S(Gutter) * 2;
            const xt::Slider* slider = typing.slider;
            const float keyGap = S(8);
            const float fieldH = S(56);
            const float height = KeyboardHeight();
            const ImVec2 min(sheet.min.x + S(Gutter), std::max(sheet.min.y + S(HeaderHeight), listBottom - S(16) - height));
            const ImVec2 max(min.x + width, min.y + height);
            Veil(dl, sheet, listBottom);
            DropShadow(dl, min, max, S(16), t.elev.modal);
            dl->AddRectFilled(min, max, t.color.surface, S(16));
            dl->AddRect(min, max, t.color.stroke, S(16), 0, S(1));

            float y = min.y + pad + S(15);
            const std::string limit = slider ? RangeOf(*slider) : std::format("{} / {}", typing.text.size(), xt::TextField::Limit);
            // A number past an end of the range is kept at that end, so the range lights up. One that's still too small may
            // only be half typed.
            float typed = 0;
            const bool read = std::from_chars(typing.text.data(), typing.text.data() + typing.text.size(), typed).ec == std::errc();
            const bool outside = slider && read && (typed > slider->Max() || (typed < 0 && typed < slider->Min()));
            const float limitW =
                TextRight(dl, limit, max.x - pad, y, S(CaptionSize), outside ? t.color.warn : slider ? t.color.inkMute : t.color.inkFaint);
            Text(dl, slider ? slider->Label() : typing.row->Label(), min.x + pad, y, S(CardTitleSize), t.color.ink, Weight::Medium,
                Face::Display, width - pad * 2 - limitW - S(16));
            y += S(15) + S(10);
            const ImVec2 fieldMin(min.x + pad, y);
            const ImVec2 fieldMax(max.x - pad, y + fieldH);
            dl->AddRectFilled(fieldMin, fieldMax, t.color.well, S(12));
            dl->AddRect(fieldMin, fieldMax, t.color.accent, S(12), 0, S(1.5f));
            const float textX = fieldMin.x + S(14);
            const float used = Text(dl, typing.text, textX, (fieldMin.y + fieldMax.y) * 0.5f, S(LabelSize), t.color.ink,
                Weight::Medium, Face::Body, fieldMax.x - textX - S(20));
            if (std::fmod(clock, 1.0) < 0.6)
                dl->AddLine(ImVec2(textX + used + S(2), fieldMin.y + S(14)), ImVec2(textX + used + S(2), fieldMax.y - S(14)),
                    t.color.accent, S(2));
            // The unit after the number, or what the slider is at until there is one.
            if (slider)
            {
                std::string after = typing.text.empty() ? slider->ValueText() : slider->Unit();
                after.erase(0, after.find_first_not_of(' '));
                Text(dl, after, textX + used + S(10), (fieldMin.y + fieldMax.y) * 0.5f, S(LabelSize), t.color.inkFaint, Weight::Medium);
            }
            y = fieldMax.y + S(16);

            if (slider)
            {
                const float w = std::floor((width - pad * 2 - keyGap * 3) / 4), h = S(NumberKeyHeight);
                const auto keys = NumberKeys(*slider);
                const size_t focused = NumberKeyAt(keys, typing.keyColumn, typing.keyRow);
                for (size_t i = 0; i < keys.size(); ++i)
                {
                    const NumberKey& key = keys[i];
                    const auto span = [&](float each, int count) {
                        return each * static_cast<float>(count) + keyGap * static_cast<float>(count - 1);
                    };
                    const ImVec2 a(min.x + pad + (w + keyGap) * static_cast<float>(key.column), y + (h + keyGap) * static_cast<float>(key.row));
                    KeyLook look{std::string(1, key.key), S(22), Face::Display};
                    if (key.key == '\b')
                        look = {"Delete", S(CaptionSize), Face::Body, Hint::Options};
                    if (key.key == '\r')
                        look = {"Done", S(CaptionSize), Face::Body, Hint::NextTab};
                    look.done = key.key == '\r';
                    look.focused = i == focused;
                    DrawKey(dl, a, a + ImVec2(span(w, key.columns), span(h, key.rows)), look);
                }
                return;
            }

            const auto& rows = Keys();
            const float key = std::floor((width - pad * 2 - keyGap * 9) / 10);
            const float keyH = S(KeyHeight);
            constexpr Hint shortcuts[] = {Hint::PrevTab, Hint::Reset, Hint::Options, Hint::NextTab};
            for (size_t r = 0; r < rows.size(); ++r)
            {
                float x = min.x + pad;
                for (size_t c = 0; c < rows[r].size(); ++c)
                {
                    const Key& each = rows[r][c];
                    const float w = key * static_cast<float>(each.span) + keyGap * static_cast<float>(each.span - 1);
                    const bool special = r + 1 == rows.size();
                    KeyLook look{typing.shift ? each.upper : each.lower, special ? S(CaptionSize) : S(LabelSize)};
                    if (special)
                        look.hint = shortcuts[c];
                    look.done = special && c + 1 == rows[r].size();
                    look.on = special && c == 0 && typing.shift;
                    look.focused = static_cast<int>(r) == typing.keyRow && static_cast<int>(c) == typing.keyColumn;
                    DrawKey(dl, ImVec2(x, y), ImVec2(x + w, y + keyH), look);
                    x += w + keyGap;
                }
                y += keyH + keyGap;
            }
        }

        // A browser category as a section, so it takes the same glyph and hue lookups.
        catalog::Section LookOf(const xt::Browser& browser, int category)
        {
            catalog::Section look;
            if (category >= 0 && category < static_cast<int>(browser.categories.size()))
            {
                const auto& each = browser.categories[static_cast<size_t>(category)];
                look.heading = each.name;
                look.symbol = each.symbol;
                look.tone = each.tone;
            }
            return look;
        }

        // An entry's art, or its category's tile when there is none.
        void EntryArt(ImDrawList* dl, xt::Browser& browser, const browse::Entry& entry, ImVec2 min, ImVec2 max)
        {
            catalog::Section look = LookOf(browser, entry.category);
            if (!entry.tone.empty())
                look.tone = entry.tone;
            if (entry.texture)
            {
                // The game's pictures are wide shapes on no tile, so one gets a quiet plate. The plate goes under the
                // picture, but is only drawn once the picture is known to draw.
                const float size = max.x - min.x;
                const float inset = size * 0.1f;
                const ThemeTile* tone = entry.tone.empty() ? nullptr : &Tone(look::ToneOf(look));
                ImDrawListSplitter layers;
                layers.Split(dl, 2);
                layers.SetCurrentChannel(dl, 1);
                const bool drawn = ui::gameart::Draw(entry.texture, ImVec2(min.x + inset, min.y + inset),
                    ImVec2(max.x - inset, max.y - inset), tone ? tone->text : T().color.ink, dl);
                layers.SetCurrentChannel(dl, 0);
                if (drawn)
                    dl->AddRectFilled(min, max, tone ? tone->soft : Col::White(0.06f), size * 0.22f);
                layers.Merge(dl);
                if (drawn)
                    return;
            }
            if (ui::thumbs::Draw(browser, entry.key, min, max, Col::White(), dl))
                return;
            // A quiet pulsing tile while the art is read, so it doesn't flash the stand-in first.
            if (ui::thumbs::Loading(browser, entry.key))
            {
                dl->AddRectFilled(min, max, Col::White(0.04f + 0.03f * Anim::Pulse(1.2f)), (max.x - min.x) * 0.22f);
                return;
            }
            const IconRef icon = entry.symbol.empty() ? look::IconOf(look) : IconRef(look::Glyph(entry.symbol));
            DrawIconTile(dl, min, max, look::ToneOf(look), icon, (max.x - min.x) * 0.22f);
        }

        // The number a list row shows: the one the list is sorted by, or the first. The strip has them all. -1 for none.
        int RowColumn(const xt::Browser& browser)
        {
            return browser.columns.empty() ? -1 : std::max(browser.SortBy() - 1, 0);
        }

        // The room that number needs, from the column's lowest and highest. One with only a few values can show words, so
        // each of those is measured.
        float ValueWidth(const xt::Browser& browser, float most)
        {
            const auto& entries = browser.Entries();
            const int column = RowColumn(browser);
            if (column < 0 || entries.empty())
                return 0;
            constexpr size_t Few = 8;
            const auto values = entries | std::views::transform([column](const browse::Entry& entry) {
                return entry.values[static_cast<size_t>(column)];
            });
            std::vector<float> measured;
            for (const float value : values)
            {
                if (std::ranges::find(measured, value) == measured.end())
                    measured.push_back(value);
                if (measured.size() > Few)
                {
                    const auto [low, high] = std::ranges::minmax(values);
                    measured = {low, high};
                    break;
                }
            }
            float width = 0;
            for (const float value : measured)
                width = std::max(width, Measure(FontOf(Weight::Medium), S(HelpSize), browser.Format(column, value)).x);
            // In steps with some slack, so a distance ticking over doesn't move the names.
            return std::min(std::ceil((width + S(8)) / S(16)) * S(16), most);
        }

        // `growth` is how much taller the sheet is about to be. What fits is worked out for that height, so nothing changes
        // size on the way.
        void DrawBrowse(ImDrawList* dl, Level& top, ImVec2 min, ImVec2 max, float growth, float bumpersDown)
        {
            const Theme& t = T();
            xt::Browser* browser = BrowserOf(top.page, top.tab);
            if (!browser)
                return;
            const auto& shown = browser->Shown();
            const auto& entries = browser->Entries();
            const int count = static_cast<int>(shown.size());
            const int across = Across(*browser);
            const float left = min.x;
            const float width = max.x - min.x;
            float y = min.y;

            // The toolbar: search, the states filter when there is one, sort and view.
            {
                const float h = S(ToolbarHeight);
                const float gap = S(8);
                const std::string query = browser->Query();
                const auto bar = BarOf(*browser);
                const float gaps = gap * static_cast<float>(bar.size() - 1);
                const auto needs = [&](const std::string& text) {
                    return std::ceil(Measure(FontOf(Weight::Medium), S(HelpSize), text).x) + S(52);
                };
                const auto widest = [&](const xt::Choice* choice) {
                    float most = 0;
                    for (const std::string& option : choice->Options())
                        most = std::max(most, needs(option));
                    return most;
                };
                // Four cells leave the view only its glyph, which already says grid or list.
                const bool four = browser->show != nullptr;
                const std::string search = !query.empty()    ? query
                                           : entries.empty() ? std::string("Search")
                                                             : std::format("Search {}", entries.size());
                const float viewW = four ? h : widest(browser->view);
                const float showW = four ? widest(browser->show) : 0.0f;
                // Sort is as wide as its text, or as the name alone where that doesn't fit, since the arrow has the rest.
                // Search takes what's left but always shows its own.
                const float fixed = gaps + viewW + showW;
                const float sortRoom = width - fixed - std::min(needs(search), S(150));
                const std::string& sorted =
                    !entries.empty() && needs(browser->sort->Selected()) <= sortRoom ? browser->sort->Selected() : browser->SortName();
                const float sortW = std::min(needs(sorted), sortRoom);
                float x = left;
                for (size_t i = 0; i < bar.size(); ++i)
                {
                    const xt::Feature* cell = bar[i];
                    const bool isSearch = cell == browser->search, isView = cell == browser->view, isShow = cell == browser->show;
                    const float w = isSearch ? width - fixed - sortW : isView ? viewW : isShow ? showW : sortW;
                    const ImVec2 a(x, y), b(x + w, y + h);
                    const float cy = (a.y + b.y) * 0.5f;
                    dl->AddRectFilled(a, b, Col::White(0.05f), S(12));
                    dl->AddRect(a, b, t.color.strokeSoft, S(12), 0, 1.0f);
                    const bool focused = top.bar == static_cast<int>(i);
                    if (focused)
                        Plate(dl, a, b, S(12));
                    const Icon glyph = isSearch ? Icon::Search
                                     : isShow   ? Icon::Filter
                                     : isView   ? (browser->Grid() ? Icon::Grid : Icon::List)
                                     : browser->Grouped()    ? Icon::Sort
                                     : browser->Descending() ? Icon::ArrowDown
                                                             : Icon::ArrowUp;
                    // A picked state lights its glyph, so a filtered list is plain from the toolbar.
                    const bool lit = isShow && browser->State() >= 0;
                    const bool bare = isView && four;
                    DrawIconCentred(dl, glyph, ImVec2(bare ? (a.x + b.x) * 0.5f : a.x + S(20), cy), S(18),
                        lit ? Lit() : focused ? Col::White() : bare ? t.color.ink : t.color.inkMute, 1.2f);
                    if (!bare)
                        Text(dl, isSearch ? search : isShow ? browser->show->Selected() : isView ? browser->view->Selected() : sorted,
                            a.x + S(36), cy, S(HelpSize),
                            focused ? Col::White() : isSearch && query.empty() ? t.color.inkFaint : t.color.ink, Weight::Medium,
                            Face::Body, w - S(44));
                    x += w + gap;
                }
                y += h + S(ToolbarGap);
            }

            // The categories under the toolbar between LB and RB, each with how many it holds. The picked one sits in the
            // middle while there's more to either side of it.
            if (Categorised(browser))
            {
                struct Pill
                {
                    std::string name;
                    std::string count;
                    float x = 0;
                    float nameW = 0;
                    float w = 0;
                    bool on = false;
                };
                const float h = S(CategoryHeight);
                const float inset = S(12);
                const float capW = prompts::HintWidth(prompts::Device(), Hint::NextTab, S(PromptHeight));
                const float x0 = left + capW + S(8), x1 = max.x - capW - S(8);
                ImFont* font = FontOf(Weight::Medium);
                std::vector<Pill> pills;
                float total = 0;
                float middle = 0;
                for (const int which : CategoriesOf(*browser))
                {
                    Pill pill;
                    pill.name = which < 0 ? std::string("All") : browser->categories[static_cast<size_t>(which)].name;
                    pill.count = std::to_string(browser->CountIn(which));
                    pill.nameW = Measure(font, S(CaptionSize), pill.name).x;
                    pill.w = inset * 2 + pill.nameW + S(6) + Measure(font, S(CaptionSize), pill.count).x;
                    pill.x = total;
                    pill.on = which == browser->Category();
                    if (pill.on)
                        middle = pill.x + pill.w * 0.5f;
                    total += pill.w + S(4);
                    pills.push_back(std::move(pill));
                }
                total -= S(4);
                const float slide = SlideTo(LevelId(top, 4), middle, total, x1 - x0);
                const float cy = y + h * 0.5f;
                const int first = dl->VtxBuffer.Size;
                dl->PushClipRect(ImVec2(x0, y), ImVec2(x1, y + h), true);
                for (const Pill& pill : pills)
                {
                    const float x = std::round(x0 + pill.x - slide);
                    if (pill.on)
                        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + pill.w, y + h), Wash(), h * 0.5f);
                    Text(dl, pill.name, x + inset, cy, S(CaptionSize), pill.on ? t.color.ink : t.color.inkMute, Weight::Medium);
                    Text(dl, pill.count, x + inset + pill.nameW + S(6), cy, S(CaptionSize),
                        pill.on ? Lit() : t.color.inkFaint, Weight::Medium);
                }
                dl->PopClipRect();
                FadeEnds(dl, first, x0, x1, S(32), slide, total);
                // They come in as LB and RB get to them.
                Dim(dl, first, bumpersDown);
                y += h + S(10);
            }

            // The selected entry, at the bottom. Its height goes by the browser and not the entry, so the list above stays
            // put while the focus moves. An empty list has none, and says why in the middle.
            const bool stats = browser->columns.size() > 1;
            const bool noted = std::ranges::any_of(entries, [&](const auto& e) { return !browser->NoteOf(e).empty(); });
            const bool third = browser->lock || noted;
            float headerH = S(third ? 136.0f : 112.0f);
            // The choices for the whole list sit under the entry, each under its name, where the eye is before the
            // action runs. More changes them.
            const auto picks = PicksOf(*browser);
            float picksH = picks.empty() ? 0.0f : S(60);
            float statsH = stats ? S(60) : 0.0f;
            const float rowH = S(across > 1 ? (noted ? 171.0f : 151.0f) : RowHeight + 8.0f);
            const auto rowsOfAll = static_cast<float>((entries.size() + static_cast<size_t>(across) - 1) / static_cast<size_t>(across));
            // Where that leaves the list under three rows, like on a handheld, it all goes on one line, with the choices
            // on a second. The row in focus says most of it too.
            const float settledBottom = max.y + growth;
            const bool low =
                settledBottom - y - S(8) - headerH - statsH - picksH < std::min(rowsOfAll, across > 1 ? 1.2f : 3.0f) * rowH;
            if (low)
            {
                headerH = S(72);
                statsH = 0;
                picksH = picks.empty() ? 0.0f : S(40);
            }
            // What the entry is about, as many lines as the longest in the list takes. A list too short to fill the sheet
            // leaves it the rest. A longer one gives it two while it keeps four rows for itself, or two rows of pictures.
            const float storyW = width - S(32);
            const float storyPad = S(stats ? 24.0f : 8.0f);
            size_t storyLines = 0;
            if (const auto longest = std::ranges::max_element(entries, {}, [](const auto& e) { return e.about.size(); });
                longest != entries.end() && !longest->about.empty())
            {
                const float room = settledBottom - y - S(8) - headerH - statsH - picksH - storyPad;
                const float past = browser->Grouped() ? 0.0f : room - rowsOfAll * rowH;
                const float least = std::min(room - rowH * (across > 1 ? 2.0f : 4.0f), StoryHeight(2));
                storyLines = std::min(StoryOf(longest->about, storyW).lines.size(),
                    static_cast<size_t>(std::max({past, least, 0.0f}) / S(StoryPitch)));
            }
            const float storyH = storyLines ? storyPad + StoryHeight(storyLines) : 0.0f;
            const float stripH = headerH + statsH + storyH + picksH;
            // A sheet still too short for it shows it from the top down, clear of the toolbar.
            const float sheetBottom = max.y;
            max.y = std::max(max.y, y + S(8) + stripH);
            const bool cut = max.y > sheetBottom;
            if (cut)
                dl->PushClipRect(ImVec2(min.x - S(8), min.y), ImVec2(max.x + S(8), sheetBottom), true);
            const float listBottom = entries.empty() ? max.y : max.y - stripH - S(8);
            if (!entries.empty())
            {
                const ImVec2 a(left, max.y - stripH), b(max.x, max.y - picksH);
                GlassRect(dl, a, ImVec2(max.x, max.y), S(16));
                if (!picks.empty())
                {
                    const float ruleY = b.y - S(4);
                    dl->AddLine(ImVec2(a.x + S(16), ruleY), ImVec2(b.x - S(16), ruleY), t.color.strokeSoft, S(1));
                    const float cell = (b.x - a.x - S(32)) / static_cast<float>(picks.size());
                    const float mid = (ruleY + max.y) * 0.5f;
                    for (size_t i = 0; i < picks.size(); ++i)
                    {
                        const float at = a.x + S(16) + cell * static_cast<float>(i);
                        // On one line a long name leaves the choice itself some room.
                        const float used = Text(dl, picks[i]->Label(), at, low ? mid : mid - S(11), S(14), t.color.inkFaint,
                            Weight::Medium, Face::Body, (cell - S(10)) * (low ? 0.6f : 1.0f));
                        const float after = low ? used + S(10) : 0.0f;
                        Text(dl, SelectedOf(picks[i]), at + after, low ? mid : mid + S(10), S(ValueSize),
                            picks[i]->Blocked().empty() ? t.color.ink : t.color.inkFaint, Weight::SemiBold, Face::Body,
                            cell - S(10) - after);
                    }
                }
                if (const browse::Entry* entry = browser->SelectedEntry())
                {
                    const float art = S(low ? 48.0f : 80.0f);
                    const float cy = a.y + headerH * 0.5f;
                    const float artX = a.x + S(low ? 12.0f : 16.0f);
                    EntryArt(dl, *browser, *entry, ImVec2(artX, cy - art * 0.5f), ImVec2(artX + art, cy + art * 0.5f));
                    const float x = artX + art + S(low ? 12.0f : 16.0f);
                    float right = b.x - S(16);
                    // The mod's lock on the whole browser, or the entry's own.
                    // While selecting the button's reason is about the marks.
                    const std::string locked = !browser->Selecting()        ? browser->run->Blocked()
                                               : browser->Blocked().empty() ? browser->Locked()
                                                                            : browser->Blocked();
                    // In the low strip the numbers go across from the name, as many as leave it room. Not beside a lock,
                    // which has to be read whole.
                    if (low && stats && locked.empty())
                    {
                        const auto wideOf = [&](size_t i) {
                            return std::max(Measure(FontOf(Weight::Medium), S(14), browser->columns[i].name).x,
                                       Measure(FontOf(Weight::Medium, Face::Display), S(ValueSize),
                                           browser->Format(static_cast<int>(i), entry->values[i]), Face::Display).x) +
                                   S(20);
                        };
                        const float room = right - x - S(150);
                        float needs = 0;
                        for (size_t i = 0; i < browser->columns.size(); ++i)
                            needs += wideOf(i);
                        // The one the row in focus shows is the first to go.
                        const auto shows = static_cast<size_t>(RowColumn(*browser));
                        for (size_t i = browser->columns.size(); i-- > 0;)
                        {
                            const float wide = wideOf(i);
                            if ((needs > room && i == shows) || right - wide - x < S(150))
                                continue;
                            const float at = right - wide + S(20);
                            Text(dl, browser->columns[i].name, at, cy - S(11), S(14), t.color.inkFaint, Weight::Medium);
                            Text(dl, browser->Format(static_cast<int>(i), entry->values[i]), at, cy + S(10), S(ValueSize), t.color.ink,
                                Weight::Medium, Face::Display);
                            right -= wide;
                        }
                    }
                    const catalog::Section look = Categorised(browser) ? LookOf(*browser, entry->category) : catalog::Section{};
                    const int doing = browser->Count();
                    const std::string times = browser->Selecting()  ? std::format("{} selected", browser->MarkCount())
                                              : doing == browse::Max ? "Max" : doing > 1 ? std::format("x{}", doing) : std::string();
                    // The action's job spins at the end of the name's line until it reports back.
                    const float busy = Busy(browser->run) ? S(28) : 0.0f;
                    const float timesW = busy + (times.empty() ? 0.0f
                                                               : S(16) + Measure(FontOf(Weight::SemiBold, Face::Display),
                                                                             S(LabelSize), times, Face::Display).x);

                    // Room for three lines over the chip: the name, why it's locked, then the detail in what's left. A long
                    // reason takes the chip's place, since it has to be read whole.
                    const auto& name =
                        Wrap(Weight::SemiBold, S(LabelSize), entry->name, right - x - timesW, low ? 1 : 2, Face::Display);
                    int spare = (low ? 2 : third ? 3 : 2) - static_cast<int>(name.size());
                    std::vector<std::string> why;
                    if (!locked.empty())
                        why = Wrap(Weight::Medium, S(HelpSize), locked, right - x - S(22), 2);
                    spare -= static_cast<int>(why.size());
                    // The low strip has one line under the name, for the lock, then the chip, then the detail.
                    const bool foot =
                        (low ? spare > 0 : spare >= 0) && (!look.heading.empty() || browser->columns.size() == 1);
                    // The detail only when the chip doesn't already say it.
                    const std::string note = browser->NoteOf(*entry);
                    const bool detail = spare > 0 && !(low && foot) && !note.empty() && look.heading.rfind(note, 0) != 0;
                    const float nameLine = S(25), line = S(21), chipH = S(26), chipGap = S(low ? 4.0f : 8.0f);
                    const float block = nameLine * static_cast<float>(name.size()) +
                                        line * static_cast<float>(why.size() + (detail ? 1 : 0)) + (foot ? chipGap + chipH : 0.0f);
                    float lineY = cy - block * 0.5f;
                    if (busy > 0)
                        DrawSpinner(dl, ImVec2(right - S(10), lineY + nameLine * 0.5f), S(9));
                    if (!times.empty())
                        TextRight(dl, times, right - busy, lineY + nameLine * 0.5f, S(LabelSize), Lit(), Weight::SemiBold,
                            Face::Display);
                    for (const std::string& part : name)
                    {
                        Text(dl, part, x, lineY + nameLine * 0.5f, S(LabelSize), t.color.ink, Weight::SemiBold, Face::Display);
                        lineY += nameLine;
                    }
                    if (detail)
                    {
                        Text(dl, note, x, lineY + line * 0.5f, S(HelpSize), t.color.inkMute, Weight::Regular, Face::Body,
                            right - x);
                        lineY += line;
                    }
                    if (!why.empty())
                        DrawIconCentred(dl, Icon::Lock, ImVec2(x + S(8), lineY + line * 0.5f), S(16), t.color.warn);
                    for (const std::string& part : why)
                    {
                        Text(dl, part, x + S(22), lineY + line * 0.5f, S(HelpSize), t.color.warn, Weight::Medium);
                        lineY += line;
                    }

                    // The category in its hue, with a lone number and its name across from it.
                    const float footY = lineY + chipGap + chipH * 0.5f;
                    float valueLeft = right;
                    if (foot && browser->columns.size() == 1)
                    {
                        const std::string& what = browser->columns[0].name;
                        const std::string value = browser->Format(0, entry->values[0]);
                        const float whatW = Measure(FontOf(Weight::Regular), S(HelpSize), what).x + S(8);
                        if (look.heading.empty())
                        {
                            Text(dl, what, x, footY, S(HelpSize), t.color.inkFaint);
                            Text(dl, value, x + whatW, footY, S(LabelSize - 2), t.color.ink, Weight::SemiBold, Face::Body,
                                right - x - whatW);
                        }
                        else
                        {
                            valueLeft -= TextRight(dl, value, right, footY, S(LabelSize - 2), t.color.ink, Weight::SemiBold,
                                Face::Body, (right - x) * 0.6f);
                            // The category's own name comes first when there isn't room for both.
                            const float chipW = Measure(FontOf(Weight::SemiBold), S(CaptionSize - 1), look.heading).x + S(42);
                            if (x + chipW + S(16) + whatW <= valueLeft)
                                valueLeft -= TextRight(dl, what, valueLeft - S(8), footY, S(HelpSize), t.color.inkFaint) + S(8);
                        }
                    }
                    if (foot && !look.heading.empty())
                    {
                        const ThemeTile& tone = Tone(look::ToneOf(look));
                        const float textX = x + S(30);
                        const float textW = std::min(Measure(FontOf(Weight::SemiBold), S(CaptionSize - 1), look.heading).x + S(1),
                            valueLeft - S(28) - textX);
                        dl->AddRectFilled(ImVec2(x, footY - chipH * 0.5f), ImVec2(textX + textW + S(11), footY + chipH * 0.5f),
                            tone.soft, S(8));
                        DrawIconCentred(dl, look::IconOf(look).fallback, ImVec2(x + S(17), footY), S(16), tone.text, 1.3f);
                        Text(dl, look.heading, textX, footY, S(CaptionSize - 1), tone.text, Weight::SemiBold, Face::Body, textW);
                    }

                    // Several numbers get a row of their own, each under its name.
                    if (stats && !low)
                    {
                        const float ruleY = a.y + headerH - S(4);
                        dl->AddLine(ImVec2(a.x + S(16), ruleY), ImVec2(right, ruleY), t.color.strokeSoft, S(1));
                        const size_t cells = std::min(browser->columns.size(), entry->values.size());
                        const float cell = (right - a.x - S(16)) / static_cast<float>(cells);
                        const float mid = (ruleY + a.y + headerH + statsH) * 0.5f;
                        for (size_t i = 0; i < cells; ++i)
                        {
                            const float at = a.x + S(16) + cell * static_cast<float>(i);
                            Text(dl, browser->columns[i].name, at, mid - S(11), S(14), t.color.inkFaint, Weight::Medium, Face::Body,
                                cell - S(10));
                            Text(dl, browser->Format(static_cast<int>(i), entry->values[i]), at, mid + S(10), S(ValueSize), t.color.ink,
                                Weight::Medium, Face::Display, cell - S(10));
                        }
                    }
                    if (storyLines && !entry->about.empty())
                    {
                        const float storyY = a.y + headerH + statsH;
                        if (stats)
                            dl->AddLine(ImVec2(a.x + S(16), storyY - S(4)), ImVec2(right, storyY - S(4)), t.color.strokeSoft, S(1));
                        DrawStory(dl, StoryOf(entry->about, storyW), ImVec2(a.x + S(16), storyY + S(stats ? 8.0f : -8.0f)), storyW,
                            storyLines);
                    }
                }
                else
                {
                    // With no entry to show, the strip says what the list is for. When a search left nothing, it's what
                    // brings everything back, with the button as the pad in hand shows it.
                    const bool clears = count == 0 && Filtered(*browser);
                    const std::string why = clears                    ? std::string()
                                            : browser->Help().empty() ? std::string("Move onto an entry.")
                                                                      : browser->Help();
                    const std::string then = "Show Everything";
                    ImFont* font = FontOf(Weight::Medium);
                    const float hint = S(24);
                    const float whyW = Measure(font, S(HelpSize), why).x;
                    const float tail = clears ? prompts::HintWidth(prompts::Device(), Hint::Reset, hint) + S(8) +
                                                    Measure(font, S(HelpSize), then).x
                                              : 0.0f;
                    const float cy = (a.y + b.y) * 0.5f;
                    float x = (a.x + b.x) * 0.5f - (whyW + tail) * 0.5f;
                    if (!clears)
                        Text(dl, why, std::max(x, a.x + S(16)), cy, S(HelpSize), t.color.inkMute, Weight::Medium, Face::Body,
                            b.x - a.x - S(32));
                    else
                    {
                        x += prompts::DrawHint(dl, prompts::Device(), Hint::Reset, ImVec2(x, cy), hint) + S(8);
                        Text(dl, then, x, cy, S(HelpSize), t.color.inkMute, Weight::Medium);
                    }
                }
            }

            // The entries, scrolled so the focus stays a row from either edge.
            const float gap = S(8);
            const float cellW = across > 1 ? std::floor((width - gap * static_cast<float>(across - 1)) / static_cast<float>(across)) : width;
            const float art = S(across > 1 ? 88.0f : 44.0f);
            const float nameSize = S(across > 1 ? 15.0f : LabelSize - 2);
            const float namePitch = S(across > 1 ? 19.0f : 22.0f);
            const float detailH = S(20);
            // The number takes the same room in every list row, so the names all wrap at the same place.
            const int column = RowColumn(*browser);
            const float valueW = across > 1 ? 0.0f : ValueWidth(*browser, width * 0.5f);
            const float nameX = across > 1 ? S(9) : S(12) + art + S(12);
            const float nameW = cellW - nameX - (across > 1 ? S(9) : S(32) + valueW + (browser->lock ? S(24) : 0.0f));
            const auto nameOf = [&](int index) -> const std::vector<std::string>& {
                const std::string& name = entries[static_cast<size_t>(shown[static_cast<size_t>(index)])].name;
                return Wrap(Weight::Medium, nameSize, name, nameW, across > 1 ? 4 : 2);
            };
            const float headH = S(SectionHead);
            const BrowseRows rows = RowsOf(*browser);
            std::vector<float> rowTops(static_cast<size_t>(rows.Count()));
            // A row is as tall as its longest name needs.
            std::vector<float> rowHeights(rowTops.size());
            float cursor = 0;
            for (int row = 0; row < rows.Count(); ++row)
            {
                if (rows.headed[static_cast<size_t>(row)])
                    cursor += headH;
                size_t lines = 1;
                bool detail = false;
                for (int i = rows.first[static_cast<size_t>(row)]; i < rows.first[static_cast<size_t>(row) + 1]; ++i)
                {
                    lines = std::max(lines, nameOf(i).size());
                    detail = detail || !browser->NoteOf(entries[static_cast<size_t>(shown[static_cast<size_t>(i)])]).empty();
                }
                const float names = namePitch * static_cast<float>(lines);
                const float cellH = across > 1 ? S(14) + art + S(10) + names + (detail ? detailH : 0.0f) + S(12)
                                               : std::max(S(RowHeight), S(10) + names + (detail ? detailH : 0.0f) + S(10));
                rowTops[static_cast<size_t>(row)] = cursor;
                rowHeights[static_cast<size_t>(row)] = cellH;
                cursor += cellH + gap;
            }
            const float viewTop = y;
            const float viewHeight = settledBottom - (max.y - listBottom) - viewTop;
            float& wanted = top.scroll;
            if (count > 0)
            {
                const int row = rows.RowOf(top.focus);
                const float rowTop = rowTops[static_cast<size_t>(row)];
                const float cellH = rowHeights[static_cast<size_t>(row)];
                const float margin = std::min(std::max((cellH + gap) * 0.5f, S(FadeHeight)), std::max(0.0f, viewHeight - cellH) * 0.5f);
                // A group's first row brings its heading into view too, as far as the room allows.
                const float above =
                    rows.headed[static_cast<size_t>(row)] ? std::clamp(viewHeight - cellH - margin * 2, 0.0f, headH) : 0.0f;
                wanted = std::clamp(wanted, rowTop + cellH + margin - viewHeight, rowTop - above - margin);
            }
            // The gap under the last row leaves room for its focus ring.
            const float contentHeight = cursor;
            wanted = std::clamp(wanted, 0.0f, std::max(0.0f, contentHeight - viewHeight));
            const float scroll = Anim::To(LevelId(top, 3) + static_cast<ImGuiID>(across), wanted, Motion(t.motion.base));
            const int firstVertex = dl->VtxBuffer.Size, firstIndex = dl->IdxBuffer.Size;
            dl->PushClipRect(ImVec2(min.x - S(8), viewTop), ImVec2(max.x + S(8), listBottom), true);
            // One row before the first that starts in view, since it can reach into it.
            const auto firstRow =
                std::max<ptrdiff_t>(std::lower_bound(rowTops.begin(), rowTops.end(), scroll) - rowTops.begin() - 1, 0);
            for (auto row = static_cast<size_t>(firstRow); row < rowTops.size(); ++row)
            {
                const float rowY = viewTop + rowTops[row] - scroll;
                if (rows.headed[row])
                {
                    // The group's name, then a hairline out to the edge.
                    if (rowY - headH > listBottom)
                        break;
                    const float cy = rowY - headH * 0.5f;
                    const float used = Text(dl, browser->GroupOf(shown[static_cast<size_t>(rows.first[row])]), left + S(4), cy,
                        S(CardTitleSize), t.color.ink, Weight::Medium, Face::Display, width - S(8));
                    if (left + S(4) + used + S(16) < max.x)
                        dl->AddLine(ImVec2(left + S(4) + used + S(12), cy), ImVec2(max.x, cy), t.color.strokeSoft, S(1));
                }
                if (rowY > listBottom)
                    break;
                for (int index = rows.first[row]; index < rows.first[row + 1]; ++index)
                {
                    const browse::Entry& entry = entries[static_cast<size_t>(shown[static_cast<size_t>(index)])];
                    const ImVec2 a(left + static_cast<float>(index - rows.first[row]) * (cellW + gap), rowY);
                    const ImVec2 b(a.x + cellW, a.y + rowHeights[row]);
                    const bool focused = top.bar < 0 && index == top.focus;
                    const bool marked = browser->Marked(shown[static_cast<size_t>(index)]);
                    dl->AddRectFilled(a, b, marked ? t.color.accentWash : Col::White(0.04f), S(12));
                    dl->AddRect(a, b, marked ? t.color.accent : t.color.strokeSoft, S(12), 0, 1.0f);
                    if (focused)
                    {
                        Plate(dl, a, b, S(12), !browser->Selecting() && !browser->run->Blocked().empty());
                        PressPulse(dl, browser->run, a, b);
                    }
                    const bool locked = browser->lock && !browser->lock(entry).empty();
                    const std::vector<std::string>& name = nameOf(index);
                    if (across > 1)
                    {
                        const float artX = std::round((a.x + b.x - art) * 0.5f);
                        EntryArt(dl, *browser, entry, ImVec2(artX, a.y + S(14)), ImVec2(artX + art, a.y + S(14) + art));
                        if (browser->Selecting())
                            DrawMark(dl, ImVec2(a.x + S(22), a.y + S(22)), S(26), marked);
                        if (locked)
                        {
                            // A badge on the cell's corner, the same as the other layout's.
                            const ImVec2 at(b.x - S(22), a.y + S(22));
                            dl->AddCircleFilled(at, S(13), Col::Alpha(t.color.surface, 0.9f));
                            DrawIconCentred(dl, Icon::Lock, at, S(17), t.color.warn, 1.2f);
                        }
                        float nameY = a.y + S(14) + art + S(10) + namePitch * 0.5f;
                        for (const std::string& part : name)
                        {
                            const ImVec2 extent = Measure(FontOf(Weight::Medium), nameSize, part);
                            Text(dl, part, (a.x + b.x - extent.x) * 0.5f, nameY, nameSize, focused ? Col::White() : t.color.inkMute,
                                Weight::Medium);
                            nameY += namePitch;
                        }
                        // Two entries can share a name, and this tells them apart.
                        if (const std::string note = browser->NoteOf(entry); !note.empty())
                        {
                            const float noteW = std::min(Measure(FontOf(Weight::Regular), S(HelpSize - 2), note).x, nameW);
                            Text(dl, note, (a.x + b.x - noteW) * 0.5f, nameY, S(HelpSize - 2),
                                focused ? PlateMute() : t.color.inkFaint, Weight::Regular, Face::Body, nameW);
                        }
                    }
                    else
                    {
                        const float cy = (a.y + b.y) * 0.5f;
                        const float x = a.x + nameX;
                        const std::string note = browser->NoteOf(entry);
                        const float under = note.empty() ? 0.0f : detailH;
                        EntryArt(dl, *browser, entry, ImVec2(a.x + S(12), cy - art * 0.5f), ImVec2(a.x + S(12) + art, cy + art * 0.5f));
                        if (browser->Selecting())
                            DrawMark(dl, ImVec2(a.x + S(12) + art - S(5), cy + art * 0.5f - S(5)), S(22), marked);
                        if (column >= 0)
                            TextRight(dl, browser->Format(column, entry.values[static_cast<size_t>(column)]), b.x - S(16), cy,
                                S(HelpSize), focused ? Col::White() : t.color.inkMute, Weight::Medium, Face::Body, valueW);
                        TextLines(dl, name, x, cy - under * 0.5f, nameSize, namePitch, focused ? Col::White() : t.color.ink);
                        if (under > 0)
                            Text(dl, note, x, cy + namePitch * 0.5f * static_cast<float>(name.size()), S(HelpSize - 2),
                                focused ? PlateMute() : t.color.inkFaint, Weight::Regular, Face::Body, nameW);
                        if (locked)
                            DrawIconCentred(dl, Icon::Lock, ImVec2(b.x - S(16) - valueW - S(16), cy), S(16), t.color.warn);
                    }
                }
            }
            dl->PopClipRect();
            FadeBottom(dl, firstVertex, firstIndex, listBottom, contentHeight - viewHeight - scroll);
            if (count == 0)
            {
                // A browser the mod locked says why, since that's why it's empty. The same words as in the other layout.
                const std::string blocked = entries.empty() ? browser->Blocked() : std::string();
                const bool none = entries.empty();
                const Icon icon = !blocked.empty() ? Icon::Lock : none ? Icon::Info : Icon::Search;
                const std::string title = !blocked.empty() ? "Locked" : none ? "Nothing here yet" : "Nothing matches";
                const std::string why = !blocked.empty() ? blocked
                                        : none           ? std::string("The list hasn't come in from the game yet.")
                                                         : std::string("Try a shorter word, or pick All.");
                const auto& lines = Wrap(Weight::Regular, S(HelpSize), why, width - S(32), 2);
                const float glyph = S(52), titleH = S(34), lineH = S(22);
                const float mid = (min.x + max.x) * 0.5f;
                float at = (viewTop + listBottom - glyph - S(16) - titleH - lineH * static_cast<float>(lines.size())) * 0.5f;
                DrawIconCentred(dl, icon, ImVec2(mid, at + glyph * 0.5f), glyph, Col::White(0.10f));
                at += glyph + S(16);
                const float titleW = Measure(FontOf(Weight::SemiBold), S(LabelSize), title).x;
                Text(dl, title, mid - titleW * 0.5f, at + titleH * 0.5f, S(LabelSize), t.color.ink, Weight::SemiBold);
                at += titleH;
                for (const std::string& line : lines)
                {
                    const float lineW = Measure(FontOf(Weight::Regular), S(HelpSize), line).x;
                    Text(dl, line, mid - lineW * 0.5f, at + lineH * 0.5f, S(HelpSize), t.color.inkFaint);
                    at += lineH;
                }
            }
            if (cut)
                dl->PopClipRect();
            else
                ScrollMark(dl, max.x + S(Gutter) * 0.5f, viewTop, listBottom, scroll, contentHeight);
        }

        // The welcome's opening card: the mark and title the same as the other layout's welcome, and how to get back to
        // the menu. Draws only when asked, so it can be measured first. Returns its height.
        float WelcomeCard(ImDrawList* dl, ImVec2 min, float width, bool draw)
        {
            const Theme& t = T();
            const float pad = S(20);
            const char* note = "Pick up the mouse and the menu turns into a window. The triggers and the right stick stay "
                               "with the game.";
            ImFont* body = FontOf(Weight::Regular);
            const float noteHeight = body->CalcTextSizeA(Em(S(HelpSize)), FLT_MAX, width - pad * 2, note).y;
            const float chip = S(44);
            const float height = pad * 2 + chip + S(16) + S(28) + S(12) + noteHeight;
            if (!draw)
                return height;
            const ImVec2 max(min.x + width, min.y + height);
            GlassRect(dl, min, max, S(16));
            const float headY = min.y + pad + chip * 0.5f;
            DrawBrandChip(dl, ImVec2(min.x + pad + chip * 0.5f, headY), chip);
            const float x0 = min.x + pad + chip + S(14);
            Text(dl, "Welcome to", x0, headY - S(11), S(CaptionSize), t.color.inkMute, Weight::Medium);
            brand::DrawTitle(dl, ImVec2(x0, headY + S(10)), S(CardTitleSize + 2), max.x - pad - x0);
            float y = min.y + pad + chip + S(16) + S(14);
            // Both ways in, whatever is in the player's hands right now.
            float x = min.x + pad;
            const input::Device pad_ = prompts::Device() == input::Device::PlayStation ? input::Device::PlayStation
                                                                                      : input::Device::Xbox;
            if (input::pad::OpensMenu())
            {
                x += prompts::DrawHint(dl, pad_, Hint::Open, ImVec2(x, y), S(28)) + S(10);
                x += Text(dl, "pressed in, or", x, y, S(HelpSize), t.color.inkMute, Weight::Medium) + S(10);
            }
            x += prompts::DrawHint(dl, input::Device::Keyboard, Hint::Open, ImVec2(x, y), S(28)) + S(10);
            Text(dl, "opens and closes the menu.", x, y, S(HelpSize), t.color.inkMute, Weight::Medium, Face::Body, max.x - pad - x);
            y += S(14) + S(12);
            dl->AddText(body, Em(S(HelpSize)), ImVec2(min.x + pad, y), t.color.inkFaint, note, nullptr, width - pad * 2);
            return height;
        }

        // The picked entry's longer text, over its actions. The other layout has it in its detail pane. Draws only when
        // asked, so it can be measured first. Returns its height.
        float AboutCard(ImDrawList* dl, const std::string& text, ImVec2 min, float width, bool draw)
        {
            const float pad = S(14);
            const Story story = StoryOf(text, width - pad * 2);
            const float height = pad * 2 + StoryHeight(story.lines.size());
            if (draw)
            {
                GlassRect(dl, min, ImVec2(min.x + width, min.y + height), S(16));
                DrawStory(dl, story, ImVec2(min.x + pad, min.y + pad), width - pad * 2, story.lines.size());
            }
            return height;
        }

        void Draw(ImDrawList* dl, ImVec2 screen, float shown)
        {
            const Theme& t = T();
            Sheet sheet = Place(screen, shown);
            // Only as tall as the content, up to the whole height, so a short list leaves no empty sheet under it.
            const float full = sheet.max.y - sheet.min.y;
            const float fitted = neededHeight > 0 ? std::min(neededHeight, full) : full;
            sheet.max.y = sheet.min.y + std::round(Anim::ToSnapFirst(ImGui::GetID("##padheight"), fitted, Motion(t.motion.fast)));
            const float radius = S(12);
            // Only while it's coming in or there, not as it fades away.
            if (shown > 0.5f)
                Notify::Anchor(sheet.min, sheet.max);
            const int firstVertex = dl->VtxBuffer.Size;

            // The body: lit at the top and falling to the veil, like the keyboard and mouse window.
            DropShadow(dl, sheet.min, sheet.max, radius, t.elev.panel);
            {
                const int first = dl->VtxBuffer.Size;
                dl->AddRectFilled(sheet.min, sheet.max, t.color.surfaceAlt, radius);
                GradientPaint(dl, first, sheet.min, ImVec2(sheet.min.x, sheet.max.y), t.color.surface, t.color.veil);
            }
            dl->AddRect(sheet.min, sheet.max, t.color.strokeSoft, radius, 0, S(1));

            // The title bar, the same as the other layout's.
            const float gutter = S(Gutter);
            float y = sheet.min.y;
            {
                const float cy = y + S(HeaderHeight) * 0.5f;
                const float chip = S(40);
                DrawBrandChip(dl, ImVec2(sheet.min.x + gutter + chip * 0.5f, cy), chip);
                const float x = sheet.min.x + gutter + chip + S(14);
                brand::DrawTitle(dl, ImVec2(x, cy), S(TitleSize), sheet.max.x - gutter - x - S(60));
                TextRight(dl, "v" + mod::Version(), sheet.max.x - gutter, cy, S(CaptionSize), t.color.inkFaint, Weight::Medium);
                y += S(HeaderHeight);
                dl->AddLine(ImVec2(sheet.min.x, y), ImVec2(sheet.max.x, y), t.color.strokeSoft, S(1));
            }

            // Where the player is. The page list has the search in its place, drawn with the list so the plate glides under both.
            float findTop = 0;
            const float bumpersDown = BumpersDown();
            static Leaving next;
            const float leaves = LeavingShown(next);
            std::optional<float> bumperX;
            const float whereY = y + S(CrumbHeight) * 0.5f;
            if (stack.back().kind == Kind::Home)
            {
                findTop = y + S(12);
                y = findTop + S(SearchHeight);
            }
            else
            {
                bumperX = DrawWhere(dl, sheet.min.x + gutter, sheet.max.x - gutter, whereY, bumpersDown, next, leaves);
                y += S(CrumbHeight);
            }

            // The prompts at the bottom, laid out first so the list knows its room.
            Level& top = stack.back();
            const auto entries = EntriesOf(top);
            const int at = top.bar >= 0 ? -1 : EntryOfFocus(entries, top.focus);
            xt::Feature* focused = at >= 0 ? entries[static_cast<size_t>(at)].row : nullptr;
            if (xt::Feature* about = top.kind == Kind::Sub || top.kind == Kind::Pick ? top.of : focused;
                about && about->onFocus)
                about->onFocus();
            const auto& promptList = saidPrompts = PromptsFor(focused);
            const float promptWidth = sheet.max.x - sheet.min.x - gutter * 2;
            float footer = DrawPrompts(dl, promptList, ImVec2(0, 0), promptWidth, false) + S(28);
            // The focused row's whole help, or why it's locked, wrapped between the list and the prompts.
            // Last frame's, since the rows draw after the strip is laid out.
            const xt::Feature* cut = cutFocus;
            cutFocus = nullptr;
            std::string about;
            if (const xt::Browser* browser = top.kind == Kind::Browse ? BrowserOf(top.page, top.tab) : nullptr)
            {
                // A browser has no rows to put help under, so the strip has the toolbar cell's or the action's. Why an
                // entry is locked is on the entry already.
                const auto bar = BarOf(*browser);
                if (top.bar >= 0)
                    about = bar[static_cast<size_t>(std::min(top.bar, static_cast<int>(bar.size()) - 1))]->Help();
                else if (browser->SelectedEntry() && !browser->Selecting())
                    about = browser->run->Help();
            }
            else if (const xt::Feature* row = top.kind == Kind::Pick ? top.of : focused && focused == cut ? focused : nullptr)
            {
                const std::string blocked = row->Blocked();
                about = blocked.empty() ? row->Help() : blocked;
            }
            ImFont* aboutFont = FontOf(Weight::Regular);
            const float aboutSize = Em(S(HelpSize), Face::Body);
            const float aboutHeight =
                about.empty() ? 0.0f : aboutFont->CalcTextSizeA(aboutSize, FLT_MAX, promptWidth, about.c_str()).y + S(20);
            footer += aboutHeight;
            const float listTop = y;
            const float listBottom = sheet.max.y - footer;
            dl->AddLine(ImVec2(sheet.min.x, listBottom), ImVec2(sheet.max.x, listBottom), t.color.strokeSoft, S(1));
            DrawPrompts(dl, promptList, ImVec2(sheet.min.x + gutter, sheet.max.y - S(14)), promptWidth, true);
            if (!about.empty())
            {
                dl->AddText(aboutFont, aboutSize, ImVec2(std::round(sheet.min.x + gutter), std::round(listBottom + S(10))),
                    t.color.inkMute, about.c_str(), nullptr, promptWidth);
                dl->AddLine(ImVec2(sheet.min.x, listBottom + aboutHeight), ImVec2(sheet.max.x, listBottom + aboutHeight),
                    t.color.strokeSoft, S(1));
            }

            if (top.kind == Kind::Browse)
            {
                neededHeight = 0;
                DrawBrowse(dl, top, ImVec2(sheet.min.x + gutter, listTop + S(12)), ImVec2(sheet.max.x - gutter, listBottom - S(12)),
                    full - (sheet.max.y - sheet.min.y), bumpersDown);
            }
            else
            {
                // Lay the list out in cards, then scroll it so the focus stays a row away from either edge.
                struct Placed
                {
                    float top = 0;
                    float height = 0;
                };
                std::vector<Placed> placed(entries.size());
                std::vector<std::pair<float, float>> cards;
                const bool lists = top.kind == Kind::Home;
                const bool picking = top.kind == Kind::Pick;
                const float itemHeight = S(RowHeight);
                // The welcome's card sits at the top of the list and scrolls with it, so the choices under it always fit.
                const bool welcome = top.kind == Kind::Sub && top.of == WelcomeRow();
                const float cardWidth = sheet.max.x - sheet.min.x - gutter * 2;
                // A browser entry's actions get what the entry is about over them, the same way.
                const auto browsed = top.kind == Kind::Sub ? dynamic_cast<const xt::Browser*>(top.of) : nullptr;
                const std::string story = browsed && browsed->SelectedEntry() && !browsed->Selecting() ? browsed->SelectedEntry()->about : std::string();
                const float leadHeight = welcome          ? WelcomeCard(dl, {}, cardWidth, false) + S(CardGap)
                                         : !story.empty() ? AboutCard(dl, story, {}, cardWidth, false) + S(CardGap)
                                                          : 0.0f;
                // Whether each entry's card has a row with a picture.
                std::vector<char> pictured(entries.size(), 0);
                for (size_t i = 0, card = 0; i <= entries.size(); ++i)
                    if (i == entries.size() || entries[i].cardStart)
                    {
                        const bool art = std::any_of(entries.begin() + static_cast<ptrdiff_t>(card),
                            entries.begin() + static_cast<ptrdiff_t>(i), [](const Entry& entry) { return HasArt(entry.row); });
                        std::fill(pictured.begin() + static_cast<ptrdiff_t>(card), pictured.begin() + static_cast<ptrdiff_t>(i),
                            static_cast<char>(art));
                        card = i;
                    }
                float cursor = leadHeight;
                for (size_t i = 0; i < entries.size(); ++i)
                {
                    const Entry& entry = entries[i];
                    if (entry.cardStart)
                    {
                        if (!cards.empty())
                        {
                            cards.back().second = cursor + S(CardPad);
                            cursor += S(CardPad) + S(CardGap);
                        }
                        cards.push_back({cursor, 0.0f});
                        cursor += S(CardPad);
                    }
                    const float h = entry.row            ? FitRow(entry.row, cardWidth - S(CardPad) * 2, pictured[i] != 0).height
                                    : entry.heading      ? S(36)
                                    : lists || picking   ? itemHeight
                                                         : S(SectionHead);
                    placed[i] = {cursor, h};
                    cursor += h;
                }
                if (!cards.empty())
                {
                    cards.back().second = cursor + S(CardPad);
                    cursor += S(CardPad);
                }
                // An empty list still shows why, an icon and a line under it, so it needs their room.
                const float contentHeight = entries.empty() ? S(120) : cursor;
                const float viewTop = listTop + S(12);
                const float viewHeight = listBottom - viewTop - S(12);
                // The scroll goes by the height the sheet is heading for, not the height it has mid-resize, so a list
                // that will fit doesn't scroll up while the sheet grows to it.
                const float settledView = viewHeight + (full - (sheet.max.y - sheet.min.y));
                // A question or the keyboard draws over the list, so the sheet grows only as far as its box needs.
                neededHeight = (listTop - sheet.min.y) + S(24) + contentHeight + footer;
                if (typing.row)
                    neededHeight = std::max(neededHeight, (listTop - sheet.min.y) + S(8) + KeyboardHeight() + S(16) + footer);
                if (confirm.row)
                    neededHeight = std::max(neededHeight, ConfirmHeight(sheet.max.x - sheet.min.x) + S(48) + footer);

                float& wanted = top.scroll;
                const ImGuiID scrollId = LevelId(top, 1);
                if (at >= 0)
                {
                    const Placed& p = placed[static_cast<size_t>(at)];
                    const float margin = std::min(itemHeight, settledView * 0.25f);
                    const float least = p.top + p.height + margin - settledView;
                    const float most = p.top - margin;
                    wanted = std::clamp(wanted, least, most);
                    // The first and last row bring what's past them into view, like a heading or a card of readouts
                    // that the focus can't reach.
                    if (top.focus == 0)
                        wanted = least;
                    else if (top.focus == FocusCount(entries) - 1)
                        wanted = most;
                }
                // Up from the first row shows the welcome's card again, and the search the first page.
                if (top.bar >= 0)
                    wanted = 0;
                if (welcome && at == EntryOfFocus(entries, 0))
                    wanted = 0;
                wanted = std::clamp(wanted, 0.0f, std::max(0.0f, contentHeight - settledView));
                const float scroll = Anim::To(scrollId, wanted, Motion(t.motion.base));

                if (scroll > 1)
                    dl->AddLine(ImVec2(sheet.min.x, listTop), ImVec2(sheet.max.x, listTop), t.color.strokeSoft, S(1));
                const int listVertex = dl->VtxBuffer.Size, firstIndex = dl->IdxBuffer.Size;
                dl->PushClipRect(ImVec2(sheet.min.x, listTop + S(1)), ImVec2(sheet.max.x, listBottom - S(1)), true);
                // Stepping in slides the list from the right and stepping out from the left, so the move has a direction.
                static size_t lastDepth = 0;
                static float slide = 0;
                if (stack.size() != lastDepth)
                {
                    slide = (stack.size() > lastDepth ? 1.0f : -1.0f) * S(32);
                    lastDepth = stack.size();
                }
                const float settle = Motion(t.motion.base);
                slide = settle > 0 ? slide * std::exp(-ImGui::GetIO().DeltaTime / settle) : 0.0f;
                const float left = sheet.min.x + gutter + slide;
                const float rightEdge = sheet.max.x - gutter + slide;
                if (welcome)
                    WelcomeCard(dl, ImVec2(left, viewTop - scroll), cardWidth, true);
                else if (!story.empty())
                    AboutCard(dl, story, ImVec2(left, viewTop - scroll), cardWidth, true);
                for (const auto& [cardTop, cardBottom] : cards)
                {
                    const ImVec2 a(left, viewTop + cardTop - scroll);
                    const ImVec2 b(rightEdge, viewTop + cardBottom - scroll);
                    if (b.y < viewTop - S(20) || a.y > listBottom)
                        continue;
                    GlassRect(dl, a, b, S(16));
                }

                // The focus glides between rows, and to and from the search. A filled button has a ring of its own.
                const auto main = dynamic_cast<const xt::Button*>(focused);
                const bool finding = lists && top.bar >= 0;
                if (at >= 0 || finding)
                {
                    const auto glide = [&](int salt, float to) { return Anim::ToSnapFirst(LevelId(top, salt), to, Motion(t.motion.fast)); };
                    const Placed p = finding ? Placed{findTop - viewTop + scroll, S(SearchHeight)}
                                             : Placed{placed[static_cast<size_t>(at)].top + S(3), placed[static_cast<size_t>(at)].height - S(6)};
                    const float plateTop = viewTop + glide(2, p.top) - scroll;
                    const float height = glide(5, p.height);
                    // 1 on the search, which is as wide as the cards and doesn't slide with them.
                    const float onFind = glide(6, finding ? 1.0f : 0.0f);
                    const float inset = S(CardPad) * (1.0f - onFind), still = slide * onFind;
                    const ImVec2 a(left - still + inset, plateTop), b(rightEdge - still - inset, plateTop + height);
                    // Between the two it's over the list's top edge.
                    const bool crossing = onFind > 0.01f;
                    if (crossing)
                        dl->PushClipRect(sheet.min, sheet.max);
                    if (!main || !main->primary)
                        Plate(dl, a, b, S(12), focused && !focused->Blocked().empty());
                    if (crossing)
                        dl->PopClipRect();
                }
                if (lists)
                {
                    dl->PushClipRect(sheet.min, sheet.max);
                    DrawFind(dl, ImVec2(sheet.min.x + gutter, findTop), ImVec2(sheet.max.x - gutter, findTop + S(SearchHeight)), finding);
                    dl->PopClipRect();
                }

                for (size_t i = 0; i < entries.size(); ++i)
                {
                    const Entry& entry = entries[i];
                    const float rowTop = viewTop + placed[i].top - scroll;
                    if (rowTop + placed[i].height < viewTop - S(20) || rowTop > listBottom)
                        continue;
                    const ImVec2 a(left + S(CardPad), rowTop);
                    const ImVec2 b(rightEdge - S(CardPad), rowTop + placed[i].height);
                    const bool onIt = static_cast<int>(i) == at;
                    // A hairline between rows in the same card, and under a card's heading. None along the plate's edges,
                    // and none between pages.
                    if (!lists && i > 0 && !entry.cardStart && !onIt && (at < 0 || static_cast<int>(i) != at + 1))
                        dl->AddLine(ImVec2(a.x + S(12), a.y), ImVec2(b.x - S(12), a.y), t.color.strokeSoft, S(1));
                    if (lists)
                        DrawPageItem(dl, catalog::Pages()[entry.page], a, b, onIt);
                    else if (picking)
                    {
                        const auto choice = dynamic_cast<const xt::Choice*>(top.of);
                        const float cy = (a.y + b.y) * 0.5f;
                        const bool current = choice && choice->Index() == entry.option;
                        if (current)
                            DrawIconCentred(dl, Icon::Check, ImVec2(b.x - S(16) - S(9), cy), S(18), onIt ? Col::White() : Lit(), 1.4f);
                        if (choice)
                            TextLines(dl, Wrap(Weight::Medium, S(LabelSize), choice->Options()[static_cast<size_t>(entry.option)],
                                              b.x - a.x - S(64), 2),
                                a.x + S(16), cy, S(LabelSize), S(24),
                                onIt ? Col::White() : current ? Lit() : t.color.inkMute);
                    }
                    else if (entry.row)
                        DrawFeature(dl, entry.row, a, b, onIt, 1.0f, pictured[i] != 0);
                    else if (entry.heading)
                        Text(dl, entry.heading, a.x + S(16), (a.y + b.y) * 0.5f, S(CaptionSize), t.color.inkMute, Weight::SemiBold);
                    else
                    {
                        const float cy = (a.y + b.y) * 0.5f;
                        const float tile = S(34);
                        DrawIconTile(dl, ImVec2(a.x + S(12), cy - tile * 0.5f), ImVec2(a.x + S(12) + tile, cy + tile * 0.5f),
                            look::ToneOf(*entry.section), look::IconOf(*entry.section), S(10));
                        float headingRight = b.x - S(14);
                        for (auto stat = entry.section->stats.rbegin(); stat != entry.section->stats.rend(); ++stat)
                        {
                            const std::string value = stat->value ? stat->value->ValueText() : std::string();
                            if (value.empty())
                                continue;
                            headingRight -= TextRight(dl, value, headingRight, cy, S(CaptionSize), t.color.ink, Weight::Medium) +
                                            S(6);
                            DrawIconCentred(dl, look::Glyph(stat->symbol), ImVec2(headingRight - S(8), cy), S(16),
                                t.color.inkMute, 1.3f);
                            headingRight -= S(16) + S(14);
                        }
                        if (entry.section->status)
                            headingRight -= TextRight(dl, entry.section->status->ValueText(), headingRight, cy, S(CaptionSize),
                                                t.color.inkMute, Weight::Medium) +
                                            S(12);
                        const float x = a.x + S(12) + tile + S(12);
                        const float used = Text(dl, entry.section->heading, x, cy, S(CardTitleSize), t.color.ink, Weight::Medium,
                            Face::Display, headingRight - x - S(64));
                        const auto on = static_cast<int>(std::ranges::count_if(entry.section->rows, look::IsOn));
                        if (on > 0)
                            OnPill(dl, on, x + used + S(10), cy, S(22), false, true);
                    }
                }
                if (entries.empty())
                {
                    const auto& tabs = catalog::Pages()[top.page].tabs;
                    const std::string why = top.kind == Kind::Find                         ? std::string("Nothing matches.")
                                            : top.kind == Kind::Tab && tabs[top.tab].empty ? tabs[top.tab].empty()
                                                                                           : std::string("Nothing here yet.");
                    const float cy = viewTop + S(60);
                    DrawIconCentred(dl, Icon::Info, ImVec2((left + rightEdge) * 0.5f, cy), S(32), t.color.inkFaint);
                    const ImVec2 extent = Measure(FontOf(Weight::Medium), S(LabelSize - 2), why);
                    Text(dl, why, (left + rightEdge) * 0.5f - extent.x * 0.5f, cy + S(36), S(LabelSize - 2), t.color.inkMute,
                        Weight::Medium);
                }
                dl->PopClipRect();
                FadeBottom(dl, listVertex, firstIndex, listBottom, contentHeight - settledView - scroll);

                if (!confirm.row && !typing.row)
                    ScrollMark(dl, sheet.max.x - gutter * 0.5f, viewTop, viewTop + viewHeight, scroll, contentHeight);
            }

            // Over the rest, since they cross it on their way.
            const bool categorised = top.kind == Kind::Browse && Categorised(BrowserOf(top.page, top.tab));
            if (bumperX || categorised)
            {
                const float x0 = sheet.min.x + gutter, x1 = sheet.max.x - gutter;
                const float below = listTop + S(12) + S(ToolbarHeight) + S(ToolbarGap) + S(CategoryHeight) * 0.5f;
                // Faint halfway, where they cross what's between the two rows. With no tabs to come from they fade in where
                // they belong.
                const float down = bumperX ? bumpersDown : 1.0f;
                // Up there they give way to the next page's name with the tabs.
                const float room = std::lerp(std::clamp(1.0f - leaves * 2.0f, 0.0f, 1.0f), 1.0f, down);
                const float alpha = (bumperX ? 1.0f - 3.0f * down * (1.0f - down) : bumpersDown) * room;
                const float cy = std::lerp(whereY, below, down);
                DrawBumper(dl, Hint::PrevTab, std::lerp(bumperX.value_or(x0), x0, down), cy, alpha);
                DrawBumper(dl, Hint::NextTab, x1 - prompts::HintWidth(prompts::Device(), Hint::NextTab, S(PromptHeight)), cy, alpha);
            }

            if (confirm.row)
                DrawConfirm(dl, sheet, listBottom);
            if (typing.row)
                DrawKeyboard(dl, sheet, listBottom);

            // Fade the whole sheet in and out with the open state.
            Dim(dl, firstVertex, shown);
        }
    }

    bool Where(int& page, int& tab)
    {
        for (auto level = stack.rbegin(); level != stack.rend(); ++level)
            if (level->kind == Kind::Tab || level->kind == Kind::Browse)
            {
                page = level->page;
                tab = level->tab;
                return true;
            }
        return false;
    }

    void Show(int page, int tab)
    {
        const auto& pages = catalog::Pages();
        if (page < 0 || page >= static_cast<int>(pages.size()) || tab < 0 ||
            tab >= static_cast<int>(pages[page].tabs.size()))
            return;
        confirm = {};
        if (typing.row)
            StopTyping(false);
        RebuildTo(page, tab);
    }

    const std::vector<Prompt>& Prompts()
    {
        return saidPrompts;
    }

    float Scale()
    {
        return padScale;
    }

    bool OnRight()
    {
        static const auto side = dynamic_cast<const xt::Choice*>(catalog::Find("settings.menu.side"));
        return side && side->Index() == 1;
    }

    bool Frame(bool open)
    {
        auto& io = ImGui::GetIO();
        clock += io.DeltaTime;
        if (wrapped.size() > 20000)
            wrapped.clear();
        static const auto scale = dynamic_cast<const xt::Slider*>(catalog::Find("settings.menu.scale"));
        // A small window on a desk follows the desktop's DPI, up to what a 720p screen would give.
        padScale = std::max(io.DisplaySize.y / 1080.0f, std::min({ThemeStore::AutoScale(), io.DisplaySize.y / 720.0f, 1.0f})) *
                   (scale ? scale->Value() / 100.0f : 1.0f);
        // Never taller than the screen holds, and never so small the smallest text drops under 12 pixels.
        padScale = std::clamp(padScale, 0.86f, std::max(0.86f, io.DisplaySize.y / 600.0f));
        const auto actions = input::TakeActions();
        const auto typed = input::TakeText();

        const float shown =
            Ease::OutCubic(Anim::To(ImGui::GetID("##padopen"), open ? 1.0f : 0.0f, Motion(T().motion.base)));
        if (catalog::Pages().empty() || io.DisplaySize.x < 1 || io.DisplaySize.y < 1)
            return false;

        if (open && !wasOpen && stack.empty())
            Root();
        // Until Done is pressed, the menu opens on the welcome, a list of the choices worth making up front. Closing the
        // menu or switching layouts doesn't count as seen, so it comes back.
        static const auto welcomed = dynamic_cast<xt::Toggle*>(catalog::Find("settings.menu.welcomed"));
        // It stays in the stack while the menu fades out, so the fade shows the welcome and not the page list.
        if (welcoming && ((!open && shown < 0.01f) ||
                             std::none_of(stack.begin(), stack.end(), [](const Level& level) { return level.of == WelcomeRow(); })))
        {
            welcoming = false;
            std::erase_if(stack, [](const Level& level) { return level.of == WelcomeRow(); });
        }
        if (open && !welcoming && welcomed && !welcomed->On() && WelcomeRow())
        {
            Root();
            stack.push_back({Kind::Sub, 0, 0, WelcomeRow(), 0});
            welcoming = true;
        }
        wasOpen = open;
        if (!open)
        {
            confirm = {};
            if (typing.row)
                StopTyping(false);
        }
        if (open)
        {
            FollowSelection();
            FollowRow();
        }
        Settle();
        if (open)
            SelectFocused();
        if (confirm.row && !confirm.row->Blocked().empty())
            confirm = {};

        if (open)
        {
            if (typing.row)
                TakeTyped(typed);
            for (const auto& press : actions)
            {
                Apply(press);
                Settle();
                SelectFocused();
            }
            HoldRow();
            for (const Level& level : stack)
                if (level.kind == Kind::Tab)
                    tabFocus[TabKey(level.page, level.tab)] = level.focus;
        }

        if (shown <= 0.001f)
            return false;
        Draw(ImGui::GetForegroundDrawList(), io.DisplaySize, shown);
        return true;
    }
}
