#include "xt/novus/pad.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <ranges>
#include <string>
#include <unordered_map>
#include <vector>

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>

#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/input/actions.h"
#include "xt/input/pad.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/novus/anim.h"
#include "xt/novus/brand.h"
#include "xt/novus/chrome.h"
#include "xt/novus/color.h"
#include "xt/novus/icons.h"
#include "xt/novus/look.h"
#include "xt/novus/notify.h"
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
        constexpr float Margin = 32;
        constexpr float Gutter = 24;
        constexpr float HeaderHeight = 72;
        constexpr float CrumbHeight = 44;
        constexpr float CardPad = 12;
        constexpr float CardGap = 16;
        constexpr float SectionHead = 56;
        constexpr float RowHeight = 64;
        constexpr float ListRowHeight = 72;
        constexpr float PromptHeight = 28;
        constexpr float LabelSize = 20;
        constexpr float HelpSize = 16;
        constexpr float ValueSize = 17;
        constexpr float TitleSize = 24;
        constexpr float CardTitleSize = 20;
        constexpr float CaptionSize = 15;
        constexpr float PromptLabelSize = 16;
        constexpr float ArtSize = 30;
        // As wide as a card heading's tile, which a row's picture sits under.
        constexpr float ArtColumn = 34;

        enum class Kind
        {
            Home,
            Page,
            Tab,
            Sub,
            // A choice's options, to pick one outright.
            Pick,
            // A tab that's one big browser.
            Browse,
        };

        struct Level
        {
            Kind kind = Kind::Home;
            int page = 0;
            int tab = 0;
            // The row whose own options this level lists.
            xt::Feature* of = nullptr;
            int focus = 0;
            // In a browser, which toolbar button has the focus, or -1 when it's on the entries.
            int bar = -1;
        };

        std::vector<Level> stack;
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
            return browser && std::ranges::find(browser->extras, row) != browser->extras.end();
        }

        // Whether a browser's More has anything to list. The entry's own actions need an entry, the rest don't.
        bool HasMore(const xt::Browser* browser)
        {
            return browser->SelectedEntry() ||
                   std::ranges::any_of(browser->extras, [](xt::Button* extra) { return !Hidden(extra); });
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

        std::vector<Entry> EntriesOf(const Level& level)
        {
            const auto& pages = catalog::Pages();
            std::vector<Entry> entries;
            switch (level.kind)
            {
            case Kind::Home:
                for (int i = 0; i < static_cast<int>(pages.size()); ++i)
                    entries.push_back({nullptr, i, -1, nullptr, true, i == 0});
                break;
            case Kind::Page:
                for (int i = 0; i < static_cast<int>(pages[level.page].tabs.size()); ++i)
                    entries.push_back({nullptr, level.page, i, nullptr, true, i == 0});
                break;
            case Kind::Tab:
            {
                if (pages[level.page].tabs.empty())
                    break;
                const auto& tab = pages[level.page].tabs[level.tab];
                const auto add = [&](const catalog::Section& section) {
                    bool headed = false;
                    // A pad can't reach the header, so a card's mode is its first row.
                    std::vector<xt::Feature*> rows;
                    if (section.mode)
                        rows.push_back(section.mode);
                    rows.insert(rows.end(), section.rows.begin(), section.rows.end());
                    for (xt::Feature* row : rows)
                    {
                        if (Hidden(row))
                            continue;
                        if (!headed)
                            entries.push_back({&section, level.page, level.tab, nullptr, false, true});
                        headed = true;
                        entries.push_back({&section, level.page, level.tab, row, Focusable(row), false});
                    }
                };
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
                bool whole = false;
                for (xt::Feature* option : level.of->options)
                {
                    if (Hidden(option))
                        continue;
                    const bool extra = Extra(browser, option);
                    // With nothing picked the entry's own actions have nothing to act on.
                    if (browser && !extra && !browser->SelectedEntry())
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

        // The level a tab opens as.
        Level TabLevel(int page, int tab)
        {
            return {BrowserOf(page, tab) ? Kind::Browse : Kind::Tab, page, tab, nullptr, 0};
        }

        void PushPage(int page)
        {
            const auto& pages = catalog::Pages();
            if (pages[page].tabs.size() > 1)
                stack.push_back({Kind::Page, page, 0, nullptr, 0});
            else if (!pages[page].tabs.empty())
                stack.push_back(TabLevel(page, 0));
        }

        // The chain of levels down to a page's tab, as if the player had stepped in from the top.
        void RebuildTo(int page, int tab, bool intoTab)
        {
            const auto& pages = catalog::Pages();
            stack.clear();
            if (pages.size() > 1)
                stack.push_back({Kind::Home, 0, 0, nullptr, page});
            if (pages[page].tabs.size() > 1)
                stack.push_back({Kind::Page, page, 0, nullptr, tab});
            if (intoTab || pages[page].tabs.size() <= 1)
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

        // LB and RB walk every tab in menu order, and past a page's last tab go on to the next page.
        void StepRing(int direction)
        {
            const auto& pages = catalog::Pages();
            Level& top = stack.back();
            const int pageCount = static_cast<int>(pages.size());
            if (top.kind == Kind::Page)
            {
                // Only to another page with tabs to list, so a bumper never drops the player into rows.
                for (int step = 1; step < pageCount; ++step)
                {
                    const int page = ((top.page + direction * step) % pageCount + pageCount) % pageCount;
                    if (pages[page].tabs.size() > 1)
                    {
                        RebuildTo(page, 0, false);
                        return;
                    }
                }
                return;
            }
            if (top.kind == Kind::Browse)
            {
                // LB and RB step the browser's categories first, and past either end go on to the next tab.
                if (xt::Browser* browser = BrowserOf(top.page, top.tab); browser && browser->StepCategory(direction))
                {
                    top.focus = 0;
                    return;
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
                page = (page + direction + pageCount) % pageCount;
                tab = direction > 0 ? 0 : std::max(static_cast<int>(pages[page].tabs.size()) - 1, 0);
                if (pageCount < 2)
                    tab = (top.tab + direction + static_cast<int>(pages[page].tabs.size())) %
                          static_cast<int>(pages[page].tabs.size());
            }
            RebuildTo(page, tab, true);
        }

        bool CanRing()
        {
            const auto& pages = catalog::Pages();
            const Level& top = stack.back();
            if (top.kind == Kind::Page)
                return std::count_if(pages.begin(), pages.end(), [](const auto& page) { return page.tabs.size() > 1; }) > 1;
            if (top.kind == Kind::Browse)
                return true;
            if (top.kind != Kind::Tab)
                return false;
            return pages.size() > 1 || pages[top.page].tabs.size() > 1;
        }

        // ---------------------------------------------------------------- acting on rows

        void StepValue(xt::Feature* row, int direction, bool held)
        {
            if (const auto choice = dynamic_cast<xt::Choice*>(row))
            {
                const int next = choice->Index() + direction;
                if (held && (next < 0 || next >= choice->Count()))
                    return;
            }
            row->Step(direction);
        }

        void StartTyping(xt::TextField* row, bool closeSub)
        {
            typing = Typing{row, row->ValueText(), 1, 0, false, closeSub};
            input::SetTyping(true);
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

        void PressKey()
        {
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
            switch (press.action)
            {
            case Action::Up:
            case Action::Down:
            {
                const int column = ColumnOfKey(rows[static_cast<size_t>(typing.keyRow)], typing.keyColumn);
                const int next = typing.keyRow + (press.action == Action::Up ? -1 : 1);
                if (next < 0 || next >= rowCount)
                    break;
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
            case Action::NextTab:
                if (!press.repeat)
                    typing.shift = !typing.shift;
                break;
            }
        }

        void TakeTyped(const std::wstring& typed)
        {
            for (const wchar_t c : typed)
            {
                if (c == L'\b')
                    Backspace();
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

        void ApplyBrowse(Level& top, input::Press press)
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
                if (top.bar >= 0)
                    break;
                if (row > 0)
                    top.focus = columnIn(row - 1);
                else if (!press.repeat)
                    top.bar = std::min(column, buttons - 1);
                break;
            case Action::Down:
                if (top.bar >= 0)
                    top.bar = -1;
                else if (row + 1 < rows.Count())
                    top.focus = columnIn(row + 1);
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
                else if (top.bar < 0 && count > 0 && browser->run->Blocked().empty())
                    Activate(browser->run, false);
                break;
            case Action::Options:
                if (!press.repeat && HasMore(browser))
                    stack.push_back({Kind::Sub, top.page, top.tab, browser, 0});
                break;
            case Action::Reset:
                if (Filtered(*browser))
                {
                    browser->ClearFilters();
                    top.focus = 0;
                }
                break;
            case Action::Back:
                if (press.repeat)
                    break;
                if (top.bar >= 0)
                    top.bar = -1;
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
                ApplyBrowse(top, press);
                return;
            }
            const auto entries = EntriesOf(top);
            const int count = FocusCount(entries);
            const int at = EntryOfFocus(entries, top.focus);
            xt::Feature* focused = at >= 0 ? entries[static_cast<size_t>(at)].row : nullptr;
            const bool usable = focused && focused->Blocked().empty();
            // A row's options close once one runs, like a menu item. A browser entry's stay open, to spawn again. A
            // button for the whole list closes them, so the list it changed is back in view.
            const auto ofBrowser = dynamic_cast<const xt::Browser*>(top.of);
            const bool inSub = top.kind == Kind::Sub && (!ofBrowser || Extra(ofBrowser, focused));
            if (top.kind == Kind::Pick)
            {
                if (press.action == Action::Up || press.action == Action::Down)
                {
                    const int next = top.focus + (press.action == Action::Up ? -1 : 1);
                    if (next >= 0 && next < count)
                        top.focus = next;
                    else if (!press.repeat && count > 1)
                        top.focus = (next + count) % count;
                }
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
                const int next = top.focus + (press.action == Action::Up ? -1 : 1);
                if (next >= 0 && next < count)
                    top.focus = next;
                else if (!press.repeat && count > 1)
                    top.focus = (next + count) % count;
                break;
            }
            case Action::Left:
            case Action::Right:
                if (usable)
                    StepValue(focused, press.action == Action::Left ? -1 : 1, press.repeat);
                break;
            case Action::Select:
                if (press.repeat || at < 0)
                    break;
                if (top.kind == Kind::Home)
                    PushPage(entries[static_cast<size_t>(at)].page);
                else if (top.kind == Kind::Page)
                    stack.push_back(TabLevel(top.page, entries[static_cast<size_t>(at)].tab));
                else if (usable && !dynamic_cast<xt::Slider*>(focused))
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

        // Cut to fit the width with an ellipsis.
        std::string Fit(ImFont* font, float size, const std::string& text, float width, Face face)
        {
            if (width <= 0 || Measure(font, size, text, face).x <= width)
                return text;
            std::string cut = text;
            while (!cut.empty() && Measure(font, size, cut + "...", face).x > width)
                cut.pop_back();
            while (!cut.empty() && cut.back() == ' ')
                cut.pop_back();
            return cut + "...";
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
            const std::string shown = Fit(font, size, text, width, face);
            const ImVec2 extent = Measure(font, size, shown, face);
            dl->AddText(font, Em(size, face), ImVec2(std::round(x), std::round(y - extent.y * 0.5f)), colour, shown.c_str());
            return extent.x;
        }

        float TextRight(ImDrawList* dl, const std::string& text, float right, float y, float size, ImU32 colour,
            Weight weight = Weight::Regular, Face face = Face::Body, float width = 0)
        {
            ImFont* font = FontOf(weight, face);
            const std::string shown = Fit(font, size, text, width, face);
            const ImVec2 extent = Measure(font, size, shown, face);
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

        void SliderBar(ImDrawList* dl, const xt::Slider* slider, ImVec2 right, float alpha)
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
                dl->AddLine(ImVec2(tick, right.y - S(8)), ImVec2(tick, right.y + S(8)), Col::White(0.35f * alpha), S(2));
            }
            dl->AddCircleFilled(ImVec2(fillX, right.y), S(9), Col::Alpha(Col::White(), alpha), 0);
            // A slider's own wording can be empty for the values it doesn't name, and those show the number.
            std::string value = slider->ValueText();
            if (value.empty())
                value = std::format("{:g}{}", slider->Value(), slider->Unit());
            TextRight(dl, value, right.x, right.y, S(ValueSize), Col::Alpha(t.color.ink, alpha), Weight::Medium,
                Face::Display);
        }

        // The value at the right of a row, between the chevrons for left and right. A long one takes two lines. Returns the
        // width used.
        float Value(ImDrawList* dl, const std::string& text, ImVec2 right, float alpha, float width)
        {
            const Theme& t = T();
            const float chevron = S(18);
            const ImU32 mark = Col::Alpha(t.color.inkFaint, alpha);
            const auto& lines = Wrap(Weight::Medium, S(ValueSize), text, width - (chevron + S(4)) * 2, 2);
            const float used = Widest(Weight::Medium, S(ValueSize), lines);
            const float edge = right.x - chevron - S(4);
            DrawIconCentred(dl, Icon::ChevronRight, ImVec2(right.x - chevron * 0.5f, right.y), chevron, mark, 1.3f);
            float y = right.y - S(10) * static_cast<float>(lines.size() - 1);
            for (const std::string& line : lines)
            {
                TextRight(dl, line, edge, y, S(ValueSize), Col::Alpha(t.color.ink, alpha), Weight::Medium);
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
            const Theme& t = T();
            const float end = S(14);
            const float track = bottom - top - end * 2;
            const float pill = std::min(std::max(track * (bottom - top) / content, S(28)), track);
            const float at = top + end + (track - pill) * std::clamp(scroll / most, 0.0f, 1.0f);
            const float half = S(2);
            dl->AddRectFilled(ImVec2(x - half, at), ImVec2(x + half, at + pill), Col::Alpha(t.color.accent, 0.55f), half);
            DrawIconCentred(dl, Icon::ChevronUp, ImVec2(x, top + end * 0.5f), S(14),
                Col::Alpha(t.color.accent, scroll > 1 ? 0.6f : 0.25f), 1.2f);
            DrawIconCentred(dl, Icon::ChevronDown, ImVec2(x, bottom - end * 0.5f), S(14),
                Col::Alpha(t.color.accent, scroll < most - 1 ? 0.6f : 0.25f), 1.2f);
        }

        // ---------------------------------------------------------------- rows

        // The focused row, when its help or lock reason didn't fit under its label this frame. The strip over the
        // prompts shows it whole then, and only then, so it never repeats what the row already says.
        const xt::Feature* cutFocus = nullptr;

        bool HasArt(const xt::Feature* row)
        {
            return row && !look::IconOf(*row).Empty();
        }

        // `art` is set when a row of the card has a picture. Every row of that card then keeps the picture's column, so
        // the labels line up with each other and with the card's title.
        void DrawFeature(ImDrawList* dl, xt::Feature* row, ImVec2 min, ImVec2 max, bool focused, float alpha, bool art)
        {
            const Theme& t = T();
            const std::string blocked = row->Blocked();
            const bool locked = !blocked.empty();
            const float pad = S(16);
            const float left = art ? min.x + S(12) + S(ArtColumn) + S(12) : min.x + pad;
            const float inset = left - (min.x + pad);
            const float cy = (min.y + max.y) * 0.5f;
            const ImVec2 right(max.x - pad, cy);
            const float controlAlpha = alpha * (locked ? 0.45f : 1.0f);

            // The main action of a list is a filled accent button, so it can't be mistaken for a row to step into.
            if (const auto button = dynamic_cast<xt::Button*>(row); button && button->primary)
            {
                const ImVec2 a(min.x + S(4), min.y + S(8)), b(max.x - S(4), max.y - S(8));
                const int first = dl->VtxBuffer.Size;
                dl->AddRectFilled(a, b, Col::Alpha(t.color.accent, controlAlpha), S(12));
                GradientPaint(dl, first, a, ImVec2(b.x, a.y), Col::Alpha(t.color.accent, controlAlpha),
                    Col::Alpha(t.color.accentDeep, controlAlpha));
                // A result shows as a toast, so the button keeps its name.
                const std::string& label = row->Label();
                const ImVec2 extent = Measure(FontOf(Weight::SemiBold), S(LabelSize), label);
                Text(dl, label, (a.x + b.x) * 0.5f - extent.x * 0.5f, cy, S(LabelSize), Col::Alpha(t.color.onAccent, alpha),
                    Weight::SemiBold);
                return;
            }

            // What's on gets a small accent mark in the card's margin, so a list shows at a glance what's changed.
            const bool on = look::IsOn(row);
            if (on)
                dl->AddRectFilled(ImVec2(min.x - S(8), cy - S(8)), ImVec2(min.x - S(5), cy + S(8)),
                    Col::Alpha(t.color.accent, alpha), S(2));

            // The value side first, so the label knows how much room is left.
            float controlWidth = S(120);
            if (const auto toggle = dynamic_cast<xt::Toggle*>(row))
            {
                Switch(dl, row, toggle->On(), right, controlAlpha);
                controlWidth = S(52);
            }
            else if (const auto slider = dynamic_cast<xt::Slider*>(row))
            {
                SliderBar(dl, slider, right, controlAlpha);
                controlWidth = S(236);
            }
            else if (const auto choice = dynamic_cast<xt::Choice*>(row))
            {
                // The value gets what the label leaves. A label that leaves too little goes on two lines first.
                const float room = right.x - left - S(16);
                const float needs = Measure(FontOf(Weight::Medium), S(ValueSize), choice->Selected()).x + S(46);
                float label = Measure(FontOf(Weight::Medium), S(LabelSize), row->Label()).x + S(2);
                if (label + needs > room)
                    label = S(2) + Widest(Weight::Medium, S(LabelSize),
                                       Wrap(Weight::Medium, S(LabelSize), row->Label(), room * 0.5f, 2));
                controlWidth = Value(dl, choice->Selected(), right, controlAlpha, room - label);
            }
            else
            {
                // A result shows as a toast, never here, since most don't fit a row.
                const std::string text = row->ValueText();
                const ImU32 colour = Col::Alpha(t.color.inkMute, controlAlpha);
                float edge = right.x;
                // A chevron only where A goes deeper. A button runs, so it gets a play mark.
                const Icon glyph = Opens(row)                          ? Icon::ChevronRight
                                   : dynamic_cast<xt::TextField*>(row) ? Icon::Pencil
                                   : dynamic_cast<xt::Button*>(row)    ? Icon::Play
                                                                       : Icon::None;
                if (glyph != Icon::None)
                {
                    const float size = glyph == Icon::Play ? S(14) : S(18);
                    DrawIconCentred(dl, glyph, ImVec2(edge - S(9), cy), size, Col::Alpha(t.color.inkFaint, controlAlpha),
                        1.3f);
                    edge -= S(24);
                }
                // A value gets whatever the label leaves, so a long readout isn't cut while the row has room.
                const float labelNeeds = Measure(FontOf(Weight::Medium), S(LabelSize), row->Label()).x + S(24);
                const float valueRoom = std::max(S(170), edge - left - labelNeeds);
                const float used = text.empty() ? 0 : TextRight(dl, text, edge, cy, S(ValueSize), colour, Weight::Medium,
                                                                Face::Body, valueRoom);
                controlWidth = right.x - edge + used;
            }

            // The label, with the help or the reason it's locked under it.
            const float labelWidth = max.x - min.x - pad * 2 - inset - controlWidth - S(16);
            const ImU32 labelColour = Col::Alpha(locked ? t.color.inkFaint : t.color.ink, alpha);
            // A picture in its own colours only takes the alpha, so a locked one dims by that and not by the faint ink.
            if (const IconRef icon = look::IconOf(*row); !icon.Empty())
                ui::icons::Draw(icon.game, ImVec2(min.x + S(12) + S(ArtColumn) * 0.5f, cy), S(ArtSize),
                    Col::Alpha(t.color.ink, controlAlpha), S(ArtColumn), dl);
            // Help shows under the label only when it fits whole. A lock reason that doesn't fit is cut short instead.
            // Either way the strip over the prompts has the focused row's in full.
            std::string under = locked ? blocked : row->Help();
            const float underRoom = locked ? max.x - min.x - pad * 2 - inset - S(20) : labelWidth;
            // A label on two lines takes the help's place.
            const bool longLabel = !locked && Measure(FontOf(Weight::Medium), S(LabelSize), row->Label()).x > labelWidth;
            if (!under.empty() && (longLabel || Measure(FontOf(Weight::Regular), S(HelpSize), under).x > underRoom))
            {
                if (focused)
                    cutFocus = row;
                if (!locked)
                    under.clear();
            }
            if (under.empty())
                TextLines(dl, Wrap(Weight::Medium, S(LabelSize), row->Label(), labelWidth, 2), left, cy, S(LabelSize), S(24),
                    labelColour);
            else
            {
                Text(dl, row->Label(), left, cy - S(11), S(LabelSize), labelColour, Weight::Medium, Face::Body, labelWidth);
                float x = left;
                if (locked)
                {
                    DrawIconCentred(dl, Icon::Lock, ImVec2(x + S(8), cy + S(12)), S(16), Col::Alpha(t.color.inkMute, alpha));
                    x += S(20);
                }
                Text(dl, under, x, cy + S(12), S(HelpSize), Col::Alpha(t.color.inkMute, alpha), Weight::Regular, Face::Body,
                    max.x - pad - x - (locked ? 0 : controlWidth + S(16)));
            }
        }

        // A page or a tab in a list: a tile for pages, the name, how much is on, and a chevron.
        void DrawListItem(ImDrawList* dl, const Entry& entry, ImVec2 min, ImVec2 max, float alpha)
        {
            const Theme& t = T();
            const auto& page = catalog::Pages()[entry.page];
            const float cy = (min.y + max.y) * 0.5f;
            float x = min.x + S(14);
            std::string name;
            std::string detail;
            int on = 0;
            if (entry.tab < 0)
            {
                const float tile = S(44);
                const catalog::Section* first = nullptr;
                for (const auto& tab : page.tabs)
                    if (!tab.sections.empty())
                    {
                        first = &tab.sections.front();
                        break;
                    }
                DrawIconTile(dl, ImVec2(x, cy - tile * 0.5f), ImVec2(x + tile, cy + tile * 0.5f),
                    first ? look::ToneOf(*first) : Tile::Blue, look::IconOf(page), S(12));
                x += tile + S(14);
                name = page.name;
                on = OnIn(page);
                const size_t tabs = page.tabs.size();
                detail = tabs > 1 ? std::format("{} tabs", tabs) : std::string();
            }
            else
            {
                const auto& tab = page.tabs[entry.tab];
                const float tile = S(36);
                if (!tab.sections.empty())
                {
                    DrawIconTile(dl, ImVec2(x, cy - tile * 0.5f), ImVec2(x + tile, cy + tile * 0.5f),
                        look::ToneOf(tab.sections.front()), look::IconOf(tab.sections.front()), S(10));
                    x += tile + S(14);
                }
                // A browser tab has no cards, so it takes its first category's look.
                else if (tab.browser && !tab.browser->categories.empty())
                {
                    const auto& category = tab.browser->categories.front();
                    DrawIconTile(dl, ImVec2(x, cy - tile * 0.5f), ImVec2(x + tile, cy + tile * 0.5f),
                        look::ToneNamed(category.tone, category.name), IconRef(look::Glyph(category.symbol)), S(10));
                    x += tile + S(14);
                }
                // Cards made while the menu is open, or a browser without categories.
                else
                {
                    DrawIconTile(dl, ImVec2(x, cy - tile * 0.5f), ImVec2(x + tile, cy + tile * 0.5f),
                        look::ToneNamed({}, tab.name), look::IconOf(page), S(10));
                    x += tile + S(14);
                }
                name = tab.name;
                on = OnIn(tab);
            }
            if (on > 0)
                detail += (detail.empty() ? "" : "  \xC2\xB7  ") + std::format("{} on", on);
            const float right = max.x - S(16);
            DrawIconCentred(dl, Icon::ChevronRight, ImVec2(right - S(9), cy), S(18), Col::Alpha(t.color.inkFaint, alpha), 1.3f);
            const float width = right - S(32) - x;
            if (detail.empty())
                Text(dl, name, x, cy, S(CardTitleSize), Col::Alpha(t.color.ink, alpha), Weight::Medium, Face::Display, width);
            else
            {
                Text(dl, name, x, cy - S(10), S(CardTitleSize), Col::Alpha(t.color.ink, alpha), Weight::Medium, Face::Display,
                    width);
                Text(dl, detail, x, cy + S(13), S(HelpSize), Col::Alpha(on > 0 ? t.color.accent : t.color.inkFaint, alpha),
                    Weight::Medium, Face::Body, width);
            }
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
            static const auto side = dynamic_cast<const xt::Choice*>(catalog::Find("settings.menu.side"));
            const bool rightSide = side && side->Index() == 1;
            const float margin = S(Margin);
            const float width = std::min(S(SheetWidth), screen.x - margin * 2);
            const float slide = (1.0f - shown) * S(24) * (rightSide ? 1.0f : -1.0f);
            const float x = (rightSide ? screen.x - margin - width : margin) + slide;
            return {ImVec2(std::round(x), margin), ImVec2(std::round(x + width), screen.y - margin)};
        }

        // Where the player is, like "Player › Basics". When it's too long the first parts go, so the level the
        // player is on always shows.
        std::string Crumb(ImFont* font, float size, float width)
        {
            const auto& pages = catalog::Pages();
            std::vector<std::string> parts;
            bool pageShown = false;
            for (const Level& level : stack)
            {
                std::string part;
                if (level.kind == Kind::Page)
                {
                    part = pages[level.page].name;
                    pageShown = true;
                }
                else if (level.kind == Kind::Tab || level.kind == Kind::Browse)
                {
                    part = pageShown ? pages[level.page].tabs[level.tab].name : pages[level.page].name;
                    if (const xt::Browser* browser = BrowserOf(level.page, level.tab); browser && browser->Category() >= 0)
                        part += "  \xE2\x80\xBA  " + browser->categories[static_cast<size_t>(browser->Category())].name;
                }
                else if (const auto browser = dynamic_cast<const xt::Browser*>(level.of))
                    part = browser->SelectedEntry() ? browser->SelectedEntry()->name : "More";
                else if (level.kind == Kind::Sub || level.kind == Kind::Pick)
                    part = level.of->Label();
                if (!part.empty())
                    parts.push_back(part);
            }
            if (parts.empty())
                return "Menu";
            const auto join = [&](size_t from) {
                std::string text = from > 0 ? "\xE2\x80\xA6" : "";
                for (size_t i = from; i < parts.size(); ++i)
                    text += (text.empty() ? "" : "  \xE2\x80\xBA  ") + parts[i];
                return text;
            };
            for (size_t from = 0; from + 1 < parts.size(); ++from)
                if (Measure(font, size, join(from)).x <= width)
                    return join(from);
            return join(parts.size() - 1);
        }

        std::vector<Prompt> PromptsFor(xt::Feature* focused)
        {
            const Level& top = stack.back();
            std::vector<Prompt> list;
            const bool keyboard = prompts::Device() == input::Device::Keyboard;
            if (typing.row)
            {
                if (keyboard)
                    return {{Hint::Enter, "Keep"}, {Hint::Escape, "Cancel"}};
                return {{Hint::Move, "Move"}, {Hint::Select, "Type"}, {Hint::Options, "Delete"}, {Hint::Reset, "Space"},
                    {Hint::Tabs, "Shift"}, {Hint::Back, "Cancel"}};
            }
            if (confirm.row)
                return {{Hint::Change, "Choose"}, {Hint::Select, "Select"}, {Hint::Back, "Cancel"}};
            if (top.kind == Kind::Pick)
                return {{Hint::Move, "Move"}, {Hint::Select, "Pick"}, {Hint::Back, "Back"}};
            if (top.kind == Kind::Browse)
            {
                const xt::Browser* browser = BrowserOf(top.page, top.tab);
                if (!browser)
                    return {{Hint::Back, "Back"}};
                if (top.bar >= 0)
                {
                    const auto bar = BarOf(*browser);
                    const xt::Feature* cell = bar[static_cast<size_t>(std::min(top.bar, static_cast<int>(bar.size()) - 1))];
                    list = {{Hint::Change, "Move"},
                        {Hint::Select, cell == browser->search ? "Search" : cell == browser->view ? "Switch" : cell->Label()}};
                }
                else
                    list.push_back({Hint::Move, "Move"});
                if (browser->SelectedEntry() && browser->run->Blocked().empty())
                    list.push_back({Hint::Select, browser->run->Label()});
                if (HasMore(browser))
                    list.push_back({Hint::Options, "More"});
                if (Filtered(*browser))
                    list.push_back({Hint::Reset, "Clear"});
                list.push_back({Hint::Back, stack.size() > 1 ? "Back" : "Close"});
                return list;
            }

            list.push_back({Hint::Move, "Move"});
            if (top.kind == Kind::Home || top.kind == Kind::Page)
                list.push_back({Hint::Select, "Open"});
            else if (focused)
            {
                const bool usable = focused->Blocked().empty();
                const bool button = dynamic_cast<xt::Button*>(focused);
                const auto choice = dynamic_cast<xt::Choice*>(focused);
                if (usable && (dynamic_cast<xt::Toggle*>(focused) || dynamic_cast<xt::Slider*>(focused) || choice))
                    list.push_back({Hint::Change, "Change"});
                if (usable && !dynamic_cast<xt::Slider*>(focused))
                {
                    const char* select = button || (choice && choice->run) ? "Run"
                                       : Opens(focused)                    ? "Open"
                                       : dynamic_cast<xt::TextField*>(focused) ? "Edit"
                                       : dynamic_cast<xt::Toggle*>(focused)    ? "Toggle"
                                                                           : "Select";
                    list.push_back({Hint::Select, select});
                }
                if (const char* word = ResetWord(focused))
                    list.push_back({Hint::Reset, word});
                if (look::HasOptions(focused) && !Opens(focused))
                    list.push_back({Hint::Options, "Options"});
            }
            // The welcome stays until Done, so there's no going back from it.
            if (top.of != WelcomeRow())
                list.push_back({Hint::Back, stack.size() > 1 ? "Back" : "Close"});
            // LB and RB show on the line under the title, beside the tab they change.
            return list;
        }

        // Lays the prompts out on one line at the bottom, never two, so the list keeps its height. A line that doesn't fit
        // closes its gaps, then shrinks a little, then leaves out Move, since the D-pad is plain, then drops prompts from
        // the middle. Back always stays. Returns the height used.
        float DrawPrompts(ImDrawList* dl, const std::vector<Prompt>& list, ImVec2 bottomLeft, float width, bool draw)
        {
            std::vector<Prompt> line;
            for (const Prompt& prompt : list)
                if (prompts::RowWidth({prompt}, S(PromptHeight), S(PromptLabelSize)) > 0)
                    line.push_back(prompt);

            float scale = 1.0f;
            const auto fits = [&](float gapShare) {
                const float h = S(PromptHeight) * scale;
                float used = 0;
                for (const Prompt& prompt : line)
                    used += (used > 0 ? h * gapShare : 0) + prompts::RowWidth({prompt}, h, S(PromptLabelSize) * scale);
                return used <= width;
            };
            float gapShare = 0.9f;
            const auto settle = [&] {
                for (scale = 1.0f; scale >= 0.85f; scale -= 0.05f)
                    for (gapShare = 0.9f; gapShare >= 0.5f; gapShare -= 0.2f)
                        if (fits(gapShare))
                            return true;
                scale = 0.85f;
                gapShare = 0.5f;
                return false;
            };
            if (!settle())
            {
                std::erase_if(line, [](const Prompt& prompt) { return prompt.label == "Move"; });
                while (!settle() && line.size() > 1)
                    line.erase(line.end() - 2);
            }

            const float h = S(PromptHeight) * scale;
            const float height = h + S(10);
            if (draw)
            {
                float x = bottomLeft.x;
                for (const Prompt& prompt : line)
                    x += prompts::DrawRow(dl, {prompt}, ImVec2(x, bottomLeft.y - height * 0.5f), h,
                             S(PromptLabelSize) * scale) +
                         h * gapShare;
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
                if (focusedButton)
                    FocusRing(dl, a, b, S(12), S(2));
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
                    sure ? Col::White() : t.color.ink, Weight::SemiBold, Face::Body, inside);
            }
        }

        // How tall the on-screen keyboard's box is.
        float KeyboardHeight()
        {
            const auto& rows = Keys();
            const float gridH = S(48) * static_cast<float>(rows.size()) + S(8) * static_cast<float>(rows.size() - 1);
            return S(20) * 2 + S(30) + S(10) + S(56) + S(16) + gridH;
        }

        void DrawKeyboard(ImDrawList* dl, const Sheet& sheet, float listBottom)
        {
            const Theme& t = T();
            const float pad = S(20);
            const float width = sheet.max.x - sheet.min.x - S(Gutter) * 2;
            const auto& rows = Keys();
            const float keyGap = S(8);
            const float key = std::floor((width - pad * 2 - keyGap * 9) / 10);
            const float keyH = S(48);
            const float fieldH = S(56);
            const float height = KeyboardHeight();
            const ImVec2 min(sheet.min.x + S(Gutter), std::max(sheet.min.y + S(HeaderHeight), listBottom - S(16) - height));
            const ImVec2 max(min.x + width, min.y + height);
            Veil(dl, sheet, listBottom);
            DropShadow(dl, min, max, S(16), t.elev.modal);
            dl->AddRectFilled(min, max, t.color.surface, S(16));
            dl->AddRect(min, max, t.color.stroke, S(16), 0, S(1));

            float y = min.y + pad + S(15);
            Text(dl, typing.row->Label(), min.x + pad, y, S(CardTitleSize), t.color.ink, Weight::Medium, Face::Display,
                width * 0.6f);
            TextRight(dl, std::format("{} / {}", typing.text.size(), xt::TextField::Limit), max.x - pad, y, S(CaptionSize),
                t.color.inkFaint);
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
            y = fieldMax.y + S(16);

            for (size_t r = 0; r < rows.size(); ++r)
            {
                float x = min.x + pad;
                for (size_t c = 0; c < rows[r].size(); ++c)
                {
                    const Key& each = rows[r][c];
                    const float w = key * static_cast<float>(each.span) + keyGap * static_cast<float>(each.span - 1);
                    const ImVec2 a(x, y), b(x + w, y + keyH);
                    const bool focused = static_cast<int>(r) == typing.keyRow && static_cast<int>(c) == typing.keyColumn;
                    const bool special = r + 1 == rows.size();
                    const bool done = special && c + 1 == rows[r].size();
                    const bool shiftOn = special && c == 0 && typing.shift;
                    if (done)
                    {
                        const int first = dl->VtxBuffer.Size;
                        dl->AddRectFilled(a, b, t.color.accent, S(8));
                        GradientPaint(dl, first, a, ImVec2(b.x, a.y), t.color.accent, t.color.accentDeep);
                    }
                    else
                        dl->AddRectFilled(a, b, shiftOn ? t.color.accentWash : Col::White(special ? 0.05f : 0.07f),
                            S(8));
                    if (focused)
                        FocusRing(dl, a, b, S(8), S(2), done ? Col::White() : 0);
                    const std::string label = typing.shift ? each.upper : each.lower;
                    const float size = special ? S(CaptionSize) : S(LabelSize);
                    const ImVec2 extent = Measure(FontOf(Weight::Medium), size, label);
                    Text(dl, label, (a.x + b.x) * 0.5f - extent.x * 0.5f, (a.y + b.y) * 0.5f, size,
                        done ? Col::White() : t.color.ink, Weight::Medium);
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

        // The room that number needs, from the column's lowest and highest.
        float ValueWidth(const xt::Browser& browser, float most)
        {
            const auto& entries = browser.Entries();
            const int column = RowColumn(browser);
            if (column < 0 || entries.empty())
                return 0;
            const auto valueOf = [column](const browse::Entry& entry) { return entry.values[static_cast<size_t>(column)]; };
            const auto [low, high] = std::ranges::minmax(entries | std::views::transform(valueOf));
            float width = 0;
            for (const float value : {low, high})
                width = std::max(width, Measure(FontOf(Weight::Medium), S(HelpSize), browser.Format(column, value)).x);
            // In steps with some slack, so a distance ticking over doesn't move the names.
            return std::min(std::ceil((width + S(8)) / S(16)) * S(16), most);
        }

        void DrawBrowse(ImDrawList* dl, Level& top, ImVec2 min, ImVec2 max)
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
                const float h = S(44);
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
                const std::string search = query.empty() ? std::format("Search {}", browser->CountIn(-1)) : query;
                const float viewW = four ? h : widest(browser->view);
                const float showW = four ? widest(browser->show) : 0.0f;
                // Sort is as wide as its text, and search takes the rest but always shows its own.
                const float fixed = gaps + viewW + showW;
                const float sortW = std::min(needs(browser->sort->Selected()), width - fixed - std::min(needs(search), S(150)));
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
                    if (top.bar == static_cast<int>(i))
                        FocusRing(dl, a, b, S(12), S(2));
                    const Icon glyph = isSearch ? Icon::Search
                                     : isShow   ? Icon::Filter
                                     : isView   ? (browser->Grid() ? Icon::Grid : Icon::List)
                                                : Icon::Sort;
                    // A picked state lights its glyph, so a filtered list is plain from the toolbar.
                    const bool lit = isShow && browser->State() >= 0;
                    const bool bare = isView && four;
                    DrawIconCentred(dl, glyph, ImVec2(bare ? (a.x + b.x) * 0.5f : a.x + S(20), cy), S(18),
                        lit ? t.color.accent : bare ? t.color.ink : t.color.inkMute, 1.2f);
                    if (!bare)
                        Text(dl, isSearch ? search : static_cast<const xt::Choice*>(cell)->Selected(), a.x + S(36), cy, S(HelpSize),
                            isSearch && query.empty() ? t.color.inkFaint : t.color.ink, Weight::Medium, Face::Body, w - S(44));
                    x += w + gap;
                }
                y += h + S(12);
            }

            // The selected entry, at the bottom. Its height goes by the browser and not the entry, so the list above stays
            // put while the focus moves.
            const bool stats = browser->columns.size() > 1;
            const bool third = browser->lock || std::ranges::any_of(entries, [](const auto& e) { return !e.detail.empty(); });
            const float headerH = S(third ? 136.0f : 112.0f);
            const float stripH = headerH + (stats ? S(60) : 0.0f);
            const float listBottom = max.y - stripH - S(8);
            {
                const ImVec2 a(left, max.y - stripH), b(max.x, max.y);
                GlassRect(dl, a, b, S(16));
                if (const browse::Entry* entry = browser->SelectedEntry())
                {
                    const float art = S(80);
                    const float cy = a.y + headerH * 0.5f;
                    EntryArt(dl, *browser, *entry, ImVec2(a.x + S(16), cy - art * 0.5f), ImVec2(a.x + S(16) + art, cy + art * 0.5f));
                    const float x = a.x + S(16) + art + S(16);
                    const float right = b.x - S(16);
                    const catalog::Section look = LookOf(*browser, entry->category);
                    const int doing = browser->Count();
                    const std::string times = doing == browse::Max ? "Max" : doing > 1 ? std::format("x{}", doing) : std::string();
                    const float timesW = times.empty() ? 0.0f
                                                       : S(16) + Measure(FontOf(Weight::SemiBold, Face::Display), S(LabelSize), times,
                                                                     Face::Display).x;

                    // Room for three lines over the chip: the name, why it's locked, then the detail in what's left. A long
                    // reason takes the chip's place, since it has to be read whole.
                    const auto& name = Wrap(Weight::SemiBold, S(LabelSize), entry->name, right - x - timesW, 2, Face::Display);
                    int spare = (third ? 3 : 2) - static_cast<int>(name.size());
                    const std::string locked = browser->Locked();
                    std::vector<std::string> why;
                    if (!locked.empty())
                        why = Wrap(Weight::Medium, S(HelpSize), locked, right - x - S(22), 2);
                    spare -= static_cast<int>(why.size());
                    // The detail only when the chip doesn't already say it.
                    const bool detail = spare > 0 && !entry->detail.empty() && look.heading.rfind(entry->detail, 0) != 0;
                    const bool foot = spare >= 0 && (!look.heading.empty() || browser->columns.size() == 1);
                    const float nameLine = S(25), line = S(21), chipH = S(26);
                    const float block = nameLine * static_cast<float>(name.size()) +
                                        line * static_cast<float>(why.size() + (detail ? 1 : 0)) + (foot ? S(8) + chipH : 0.0f);
                    float lineY = cy - block * 0.5f;
                    if (!times.empty())
                        TextRight(dl, times, right, lineY + nameLine * 0.5f, S(LabelSize), t.color.accent, Weight::SemiBold,
                            Face::Display);
                    for (const std::string& part : name)
                    {
                        Text(dl, part, x, lineY + nameLine * 0.5f, S(LabelSize), t.color.ink, Weight::SemiBold, Face::Display);
                        lineY += nameLine;
                    }
                    if (detail)
                    {
                        Text(dl, entry->detail, x, lineY + line * 0.5f, S(HelpSize), t.color.inkMute, Weight::Regular, Face::Body,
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

                    // The category in its hue, with a lone number across from it.
                    const float footY = lineY + S(8) + chipH * 0.5f;
                    float valueLeft = right;
                    if (foot && browser->columns.size() == 1)
                    {
                        const std::string value = browser->Format(0, entry->values[0]);
                        if (look.heading.empty())
                            Text(dl, value, x, footY, S(LabelSize - 2), t.color.ink, Weight::SemiBold, Face::Body, right - x);
                        else
                            valueLeft -= TextRight(dl, value, right, footY, S(LabelSize - 2), t.color.ink, Weight::SemiBold,
                                Face::Body, (right - x) * 0.6f);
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
                    if (stats)
                    {
                        const float ruleY = a.y + headerH - S(4);
                        dl->AddLine(ImVec2(a.x + S(16), ruleY), ImVec2(right, ruleY), t.color.strokeSoft, S(1));
                        const size_t cells = std::min(browser->columns.size(), entry->values.size());
                        const float cell = (right - a.x - S(16)) / static_cast<float>(cells);
                        const float mid = (ruleY + b.y) * 0.5f;
                        for (size_t i = 0; i < cells; ++i)
                        {
                            const float at = a.x + S(16) + cell * static_cast<float>(i);
                            Text(dl, browser->columns[i].name, at, mid - S(11), S(14), t.color.inkFaint, Weight::Medium, Face::Body,
                                cell - S(10));
                            Text(dl, browser->Format(static_cast<int>(i), entry->values[i]), at, mid + S(10), S(ValueSize), t.color.ink,
                                Weight::SemiBold, Face::Body, cell - S(10));
                        }
                    }
                }
                else
                {
                    const std::string why = count == 0 ? "Nothing matches. Y clears the search." : "Move onto an entry.";
                    const ImVec2 extent = Measure(FontOf(Weight::Medium), S(HelpSize), why);
                    Text(dl, why, (a.x + b.x) * 0.5f - extent.x * 0.5f, (a.y + b.y) * 0.5f, S(HelpSize), t.color.inkMute,
                        Weight::Medium);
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
                    detail = detail || !entries[static_cast<size_t>(shown[static_cast<size_t>(i)])].detail.empty();
                }
                const float names = namePitch * static_cast<float>(lines);
                const float cellH = across > 1 ? S(14) + art + S(10) + names + S(12)
                                               : std::max(S(RowHeight), S(10) + names + (detail ? detailH : 0.0f) + S(10));
                rowTops[static_cast<size_t>(row)] = cursor;
                rowHeights[static_cast<size_t>(row)] = cellH;
                cursor += cellH + gap;
            }
            const float viewTop = y;
            const float viewHeight = listBottom - viewTop;
            static float wanted = 0;
            if (count > 0)
            {
                const int row = rows.RowOf(top.focus);
                const float rowTop = rowTops[static_cast<size_t>(row)];
                const float cellH = rowHeights[static_cast<size_t>(row)];
                const float margin = std::min((cellH + gap) * 0.5f, std::max(0.0f, viewHeight - cellH) * 0.5f);
                // A group's first row brings its heading into view too, as far as the room allows.
                const float above =
                    rows.headed[static_cast<size_t>(row)] ? std::clamp(viewHeight - cellH - margin * 2, 0.0f, headH) : 0.0f;
                wanted = std::clamp(wanted, rowTop + cellH + margin - viewHeight, rowTop - above - margin);
            }
            // The gap under the last row leaves room for its focus ring.
            const float contentHeight = cursor;
            wanted = std::clamp(wanted, 0.0f, std::max(0.0f, contentHeight - viewHeight));
            const float scroll = Anim::To(LevelId(top, 3) + static_cast<ImGuiID>(across), wanted, Motion(t.motion.base));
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
                    dl->AddRectFilled(a, b, Col::White(0.04f), S(12));
                    dl->AddRect(a, b, t.color.strokeSoft, S(12), 0, 1.0f);
                    if (focused)
                        FocusRing(dl, a, b, S(12), S(2));
                    const bool locked = browser->lock && !browser->lock(entry).empty();
                    const std::vector<std::string>& name = nameOf(index);
                    if (across > 1)
                    {
                        const float artX = std::round((a.x + b.x - art) * 0.5f);
                        EntryArt(dl, *browser, entry, ImVec2(artX, a.y + S(14)), ImVec2(artX + art, a.y + S(14) + art));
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
                            Text(dl, part, (a.x + b.x - extent.x) * 0.5f, nameY, nameSize, focused ? t.color.ink : t.color.inkMute,
                                Weight::Medium);
                            nameY += namePitch;
                        }
                    }
                    else
                    {
                        const float cy = (a.y + b.y) * 0.5f;
                        const float x = a.x + nameX;
                        const float under = entry.detail.empty() ? 0.0f : detailH;
                        EntryArt(dl, *browser, entry, ImVec2(a.x + S(12), cy - art * 0.5f), ImVec2(a.x + S(12) + art, cy + art * 0.5f));
                        if (column >= 0)
                            TextRight(dl, browser->Format(column, entry.values[static_cast<size_t>(column)]), b.x - S(16), cy,
                                S(HelpSize), focused ? t.color.ink : t.color.inkMute, Weight::Medium, Face::Body, valueW);
                        TextLines(dl, name, x, cy - under * 0.5f, nameSize, namePitch, t.color.ink);
                        if (under > 0)
                            Text(dl, entry.detail, x, cy + namePitch * 0.5f * static_cast<float>(name.size()), S(HelpSize - 2),
                                t.color.inkFaint, Weight::Regular, Face::Body, nameW);
                        if (locked)
                            DrawIconCentred(dl, Icon::Lock, ImVec2(b.x - S(16) - valueW - S(16), cy), S(16), t.color.warn);
                    }
                }
            }
            dl->PopClipRect();
            if (count == 0)
            {
                const std::string why = browser->CountIn(-1) == 0 ? "Nothing here yet." : "Nothing matches.";
                const ImVec2 extent = Measure(FontOf(Weight::Medium), S(LabelSize - 2), why);
                DrawIconCentred(dl, Icon::Search, ImVec2((min.x + max.x) * 0.5f, viewTop + S(60)), S(32), t.color.inkFaint);
                Text(dl, why, (min.x + max.x) * 0.5f - extent.x * 0.5f, viewTop + S(96), S(LabelSize - 2), t.color.inkMute,
                    Weight::Medium);
            }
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

            // Where the player is, and LB and RB when they step through tabs.
            {
                const float cy = y + S(CrumbHeight) * 0.5f;
                float right = sheet.max.x - gutter;
                const Kind kind = stack.back().kind;
                if (CanRing() && !typing.row && !confirm.row)
                    right -= prompts::DrawRow(dl, {{Hint::Tabs, kind == Kind::Page ? "Page" : kind == Kind::Browse ? "Category" : "Tab"}},
                                 ImVec2(right, cy), S(28), S(CaptionSize), true) +
                             S(12);
                if (stack.size() > 1)
                    DrawIconCentred(dl, Icon::ChevronLeft, ImVec2(sheet.min.x + gutter + S(8), cy), S(18), t.color.inkMute, 1.3f);
                const float x = sheet.min.x + gutter + (stack.size() > 1 ? S(24) : 0);
                Text(dl, Crumb(FontOf(Weight::SemiBold), S(CaptionSize + 1), right - x), x, cy, S(CaptionSize + 1), t.color.inkMute,
                    Weight::SemiBold, Face::Body, right - x);
                y += S(CrumbHeight);
            }

            // The prompts at the bottom, laid out first so the list knows its room.
            Level& top = stack.back();
            const auto entries = EntriesOf(top);
            const int at = EntryOfFocus(entries, top.focus);
            xt::Feature* focused = at >= 0 ? entries[static_cast<size_t>(at)].row : nullptr;
            if (xt::Feature* about = top.kind == Kind::Sub || top.kind == Kind::Pick ? top.of : focused;
                about && about->onFocus)
                about->onFocus();
            const auto promptList = PromptsFor(focused);
            const float promptWidth = sheet.max.x - sheet.min.x - gutter * 2;
            float footer = DrawPrompts(dl, promptList, ImVec2(0, 0), promptWidth, false) + S(28);
            // The focused row's whole help, or why it's locked, wrapped between the list and the prompts.
            // Last frame's, since the rows draw after the strip is laid out.
            const xt::Feature* cut = cutFocus;
            cutFocus = nullptr;
            std::string about;
            if (const xt::Feature* row = top.kind == Kind::Pick ? top.of : focused && focused == cut ? focused : nullptr)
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
                neededHeight = 0;
            if (top.kind == Kind::Browse)
                DrawBrowse(dl, top, ImVec2(sheet.min.x + gutter, listTop + S(12)), ImVec2(sheet.max.x - gutter, listBottom - S(12)));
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
                const bool lists = top.kind == Kind::Home || top.kind == Kind::Page;
                const bool picking = top.kind == Kind::Pick;
                const float itemHeight = S(lists ? ListRowHeight : RowHeight);
                // The welcome's card sits at the top of the list and scrolls with it, so the choices under it always fit.
                const bool welcome = top.kind == Kind::Sub && top.of == WelcomeRow();
                const float cardWidth = sheet.max.x - sheet.min.x - gutter * 2;
                const float welcomeHeight = welcome ? WelcomeCard(dl, {}, cardWidth, false) + S(CardGap) : 0.0f;
                float cursor = welcomeHeight;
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
                    const float h = entry.heading ? S(36) : entry.row || lists || picking ? itemHeight : S(SectionHead);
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
                    neededHeight = std::max(neededHeight, S(HeaderHeight) + KeyboardHeight() + S(16) + footer);
                if (confirm.row)
                    neededHeight = std::max(neededHeight, ConfirmHeight(sheet.max.x - sheet.min.x) + S(48) + footer);

                static float wanted = 0;
                const ImGuiID scrollId = LevelId(top, 1);
                if (at >= 0)
                {
                    const Placed& p = placed[static_cast<size_t>(at)];
                    const float margin = std::min(itemHeight, settledView * 0.25f);
                    wanted = std::clamp(wanted, p.top + p.height + margin - settledView, p.top - margin);
                }
                // Up from the first row shows the welcome's card again.
                if (welcome && at == EntryOfFocus(entries, 0))
                    wanted = 0;
                wanted = std::clamp(wanted, 0.0f, std::max(0.0f, contentHeight - settledView));
                const float scroll = Anim::To(scrollId, wanted, Motion(t.motion.base));

                if (scroll > 1)
                    dl->AddLine(ImVec2(sheet.min.x, listTop), ImVec2(sheet.max.x, listTop), t.color.strokeSoft, S(1));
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
                for (const auto& [cardTop, cardBottom] : cards)
                {
                    const ImVec2 a(left, viewTop + cardTop - scroll);
                    const ImVec2 b(rightEdge, viewTop + cardBottom - scroll);
                    if (b.y < viewTop - S(20) || a.y > listBottom)
                        continue;
                    GlassRect(dl, a, b, S(16));
                }

                // The focus ring glides between rows.
                if (at >= 0)
                {
                    const Placed& p = placed[static_cast<size_t>(at)];
                    const float ringTop = Anim::To(LevelId(top, 2), p.top, Motion(t.motion.fast));
                    const ImVec2 a(left + S(CardPad), viewTop + ringTop - scroll + S(3));
                    const ImVec2 b(rightEdge - S(CardPad), viewTop + ringTop - scroll + p.height - S(3));
                    FocusRing(dl, a, b, S(12), S(2));
                }

                bool art = false;
                for (size_t i = 0; i < entries.size(); ++i)
                {
                    const Entry& entry = entries[i];
                    if (entry.cardStart)
                    {
                        art = HasArt(entry.row);
                        for (size_t j = i + 1; j < entries.size() && !entries[j].cardStart; ++j)
                            art = art || HasArt(entries[j].row);
                    }
                    const float rowTop = viewTop + placed[i].top - scroll;
                    if (rowTop + placed[i].height < viewTop - S(20) || rowTop > listBottom)
                        continue;
                    const ImVec2 a(left + S(CardPad), rowTop);
                    const ImVec2 b(rightEdge - S(CardPad), rowTop + placed[i].height);
                    // A hairline between rows in the same card, and under a card's heading.
                    if (i > 0 && !entry.cardStart)
                        dl->AddLine(ImVec2(a.x + S(12), a.y), ImVec2(b.x - S(12), a.y), t.color.strokeSoft, S(1));
                    if (lists)
                        DrawListItem(dl, entry, a, b, 1.0f);
                    else if (picking)
                    {
                        const auto choice = dynamic_cast<const xt::Choice*>(top.of);
                        const float cy = (a.y + b.y) * 0.5f;
                        const bool current = choice && choice->Index() == entry.option;
                        if (current)
                            DrawIconCentred(dl, Icon::Check, ImVec2(b.x - S(16) - S(9), cy), S(18), t.color.accent, 1.4f);
                        if (choice)
                            TextLines(dl, Wrap(Weight::Medium, S(LabelSize), choice->Options()[static_cast<size_t>(entry.option)],
                                              b.x - a.x - S(64), 2),
                                a.x + S(16), cy, S(LabelSize), S(24), current ? t.color.ink : t.color.inkMute);
                    }
                    else if (entry.row)
                        DrawFeature(dl, entry.row, a, b, static_cast<int>(i) == at, 1.0f, art);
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
                            Face::Display, headingRight - x - S(40));
                        // How many rows the card holds, in its own hue, like the other layout's chip.
                        int rows = 0;
                        for (size_t j = i + 1; j < entries.size() && !entries[j].cardStart; ++j)
                            rows += entries[j].row != nullptr;
                        const ThemeTile& tone = Tone(look::ToneOf(*entry.section));
                        const std::string count = std::to_string(rows);
                        const ImVec2 extent = Measure(FontOf(Weight::SemiBold), S(14), count);
                        const ImVec2 chipMin(x + used + S(8), cy - S(11));
                        const ImVec2 chipMax(chipMin.x + std::max(S(22), extent.x + S(12)), cy + S(11));
                        dl->AddRectFilled(chipMin, chipMax, tone.soft, S(8));
                        Text(dl, count, (chipMin.x + chipMax.x) * 0.5f - extent.x * 0.5f, cy, S(14), tone.text, Weight::SemiBold);
                    }
                }
                if (entries.empty())
                {
                    const auto& tabs = catalog::Pages()[top.page].tabs;
                    const std::string why = top.kind == Kind::Tab && tabs[top.tab].empty ? tabs[top.tab].empty()
                                                                                         : std::string("Nothing here yet.");
                    const float cy = viewTop + S(60);
                    DrawIconCentred(dl, Icon::Info, ImVec2((left + rightEdge) * 0.5f, cy), S(32), t.color.inkFaint);
                    const ImVec2 extent = Measure(FontOf(Weight::Medium), S(LabelSize - 2), why);
                    Text(dl, why, (left + rightEdge) * 0.5f - extent.x * 0.5f, cy + S(36), S(LabelSize - 2), t.color.inkMute,
                        Weight::Medium);
                }
                dl->PopClipRect();

                if (!confirm.row && !typing.row)
                    ScrollMark(dl, sheet.max.x - gutter * 0.5f, viewTop, viewTop + viewHeight, scroll, contentHeight);
            }

            if (confirm.row)
                DrawConfirm(dl, sheet, listBottom);
            if (typing.row)
                DrawKeyboard(dl, sheet, listBottom);

            // Fade the whole sheet in and out with the open state.
            if (shown < 0.999f)
                for (int i = firstVertex; i < dl->VtxBuffer.Size; ++i)
                {
                    ImU32& colour = dl->VtxBuffer[i].col;
                    const ImU32 alpha = (colour >> IM_COL32_A_SHIFT) & 0xFF;
                    colour = (colour & ~IM_COL32_A_MASK) |
                             (static_cast<ImU32>(static_cast<float>(alpha) * shown) << IM_COL32_A_SHIFT);
                }
        }
    }

    bool Where(int& page, int& tab)
    {
        for (auto level = stack.rbegin(); level != stack.rend(); ++level)
            if (level->kind == Kind::Tab || level->kind == Kind::Browse || level->kind == Kind::Page)
            {
                page = level->page;
                tab = level->kind == Kind::Page ? -1 : level->tab;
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
        RebuildTo(page, tab, true);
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
            FollowSelection();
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
        }

        if (shown <= 0.001f)
            return false;
        Draw(ImGui::GetForegroundDrawList(), io.DisplaySize, shown);
        return true;
    }
}
