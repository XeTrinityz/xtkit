#include "xt/dev/remote.h"

#include <windows.h>

#include <sddl.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "xt/core/guard.h"
#include "xt/core/log.h"
#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/input/actions.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/novus/menu.h"
#include "xt/novus/pad.h"
#include "xt/novus/shell.h"

namespace xt::remote
{
    namespace
    {
        using nlohmann::json;
        using Clock = std::chrono::steady_clock;
        using std::chrono::milliseconds;

        // dev/pack.py looks for this in the file it's about to ship and refuses it.
        constexpr const char* Marker = "XTKIT_DEV_BUILD";

        constexpr size_t LongestLine = 1 << 20;
        constexpr DWORD BufferSize = 64 * 1024;
        // A game that's loading can go a while without a frame.
        constexpr milliseconds FrameWait{10000};
        // How long a command waits to see what it caused. A value only needs a tick or two of the ticker.
        constexpr int SetWaitMs = 250;
        constexpr int PressWaitMs = 1500;
        constexpr int LongestWaitMs = 60000;
        // Two flips of the menu closer than the window procedure's own gap count as one.
        constexpr milliseconds ToggleGap{200};

        // A command that can't be done, with why. The text goes back to the client.
        struct Refused
        {
            std::string why;
            json more = json::object();
        };

        // ------------------------------------------------------------------ work for the render thread

        struct Job
        {
            std::function<json()> work;
            json result;
            bool taken = false;
            bool done = false;
        };

        std::mutex jobLock;
        std::condition_variable jobDone;
        std::deque<std::shared_ptr<Job>> jobs;
        bool stopping = false;

        json Failure(const Refused& refused)
        {
            json reply = refused.more;
            reply["ok"] = false;
            reply["error"] = refused.why;
            return reply;
        }

        // From the pipe's thread. Waits for the next frame to do the work. Throws Refused when it was refused there.
        json OnMenu(std::function<json()> work)
        {
            const auto job = std::make_shared<Job>();
            job->work = std::move(work);
            std::unique_lock guard(jobLock);
            if (stopping)
                throw Refused{"the mod is unloading"};
            jobs.push_back(job);
            jobDone.wait_for(guard, FrameWait, [&] { return job->done || (stopping && !job->taken); });
            if (!job->done && !job->taken)
            {
                std::erase(jobs, job);
                throw Refused{stopping ? "the mod is unloading" : "the game isn't drawing any frames"};
            }
            jobDone.wait(guard, [&] { return job->done; });
            if (job->result.contains("error"))
            {
                Refused refused{job->result["error"].get<std::string>(), job->result};
                throw refused;
            }
            return std::move(job->result);
        }

        // ------------------------------------------------------------------ toasts

        struct Toast
        {
            uint64_t number = 0;
            std::string kind;
            std::string title;
            std::string text;
        };

        std::mutex toastLock;
        std::deque<Toast> toasts;
        uint64_t toastCount = 0;
        constexpr size_t KeptToasts = 200;

        uint64_t LastToast()
        {
            std::scoped_lock guard(toastLock);
            return toastCount;
        }

        json ToastsAfter(uint64_t number)
        {
            std::scoped_lock guard(toastLock);
            json list = json::array();
            for (const Toast& toast : toasts)
                if (toast.number > number)
                    list.push_back({{"kind", toast.kind}, {"title", toast.title}, {"text", toast.text}});
            return list;
        }

        bool ToastedAbout(const std::string& title, uint64_t after)
        {
            std::scoped_lock guard(toastLock);
            return std::ranges::any_of(toasts, [&](const Toast& toast) { return toast.number > after && toast.title == title; });
        }

        // ------------------------------------------------------------------ rows as JSON

        std::string Lower(std::string_view text)
        {
            std::string lower(text);
            for (char& c : lower)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return lower;
        }

        const char* KindOf(const Feature* row)
        {
            if (dynamic_cast<const Toggle*>(row))
                return "toggle";
            if (dynamic_cast<const Slider*>(row))
                return "slider";
            if (dynamic_cast<const Choice*>(row))
                return "choice";
            if (dynamic_cast<const Button*>(row))
                return "button";
            if (dynamic_cast<const Group*>(row))
                return "group";
            if (dynamic_cast<const Readout*>(row))
                return "readout";
            if (dynamic_cast<const TextField*>(row))
                return "text";
            if (dynamic_cast<const Browser*>(row))
                return "browser";
            return "row";
        }

        // 0.1 and not 0.10000000149, which is what a float is as a double.
        double Tidy(float value)
        {
            return std::strtod(std::format("{}", value).c_str(), nullptr);
        }

        bool Hidden(const Feature* row)
        {
            return row->hidden && row->hidden();
        }

        json Describe(Feature* row)
        {
            row->Sync();
            json out = {{"id", row->Id()}, {"label", row->Label()}, {"help", row->Help()}, {"kind", KindOf(row)},
                {"shows", row->ValueText()}, {"default", row->IsDefault()}, {"hidden", Hidden(row)}};
            const std::string lock = row->Blocked();
            out["locked"] = !lock.empty();
            if (!lock.empty())
                out["lock"] = lock;
            if (row->Working())
                out["working"] = true;
            if (const auto toggle = dynamic_cast<Toggle*>(row))
                out["value"] = toggle->On();
            else if (const auto slider = dynamic_cast<Slider*>(row))
            {
                const bool known = !slider->Live() || slider->Known();
                out["value"] = known ? json(Tidy(slider->Value())) : json();
                out["min"] = Tidy(slider->Min());
                out["max"] = Tidy(slider->Max());
                out["step"] = Tidy(slider->StepSize());
                out["unit"] = slider->Unit();
                out["live"] = slider->Live();
            }
            else if (const auto choice = dynamic_cast<Choice*>(row))
            {
                out["value"] = choice->Selected();
                out["choices"] = choice->Options();
                out["runs"] = static_cast<bool>(choice->run);
            }
            else if (const auto button = dynamic_cast<Button*>(row))
            {
                out["asks"] = button->ask || !button->confirm.empty();
                out["danger"] = button->danger;
                // Whether what it shows was read from the game, and not only made up for the row.
                out["live"] = static_cast<bool>(button->read);
            }
            else if (const auto field = dynamic_cast<TextField*>(row))
            {
                out["value"] = field->ValueText();
                out["limit"] = TextField::Limit;
                out["blank"] = field->blank;
            }
            // A browser's options are its own buttons and choices, which `browse` lists.
            if (!row->options.empty())
            {
                json options = json::array();
                for (Feature* option : row->options)
                    options.push_back(Describe(option));
                out["options"] = std::move(options);
            }
            return out;
        }

        json DescribeSection(const catalog::Section& section)
        {
            json rows = json::array();
            if (section.mode)
                rows.push_back(Describe(section.mode));
            for (Feature* row : section.rows)
                rows.push_back(Describe(row));
            json out = {{"heading", section.heading}, {"rows", std::move(rows)}};
            json shows = json::array();
            if (section.status)
                shows.push_back(Describe(section.status));
            for (const auto& stat : section.stats)
                if (stat.value)
                    shows.push_back(Describe(stat.value));
            if (!shows.empty())
                out["header"] = std::move(shows);
            return out;
        }

        json DescribeBrowser(Browser& browser)
        {
            json out = Describe(&browser);
            json controls = json::array();
            const auto add = [&](Feature* row) {
                if (row && std::ranges::find(browser.options, row) == browser.options.end())
                    controls.push_back(Describe(row));
            };
            add(browser.search);
            add(browser.sort);
            add(browser.view);
            add(browser.show);
            out["controls"] = std::move(controls);
            out["entries"] = browser.Entries().size();
            return out;
        }

        json List()
        {
            json pages = json::array();
            for (const auto& page : catalog::Pages())
            {
                json tabs = json::array();
                for (const auto& tab : page.tabs)
                {
                    json sections = json::array();
                    for (const auto& section : tab.sections)
                        sections.push_back(DescribeSection(section));
                    if (tab.more)
                        for (const auto& section : tab.more())
                            sections.push_back(DescribeSection(section));
                    json out = {{"name", tab.name}, {"sections", std::move(sections)}};
                    if (tab.browser)
                        out["browser"] = DescribeBrowser(*tab.browser);
                    tabs.push_back(std::move(out));
                }
                pages.push_back({{"name", page.name}, {"tabs", std::move(tabs)}});
            }
            return {{"ok", true}, {"pages", std::move(pages)}};
        }

        json Status()
        {
            // A closed menu only picks its layout when it opens.
            const bool open = input::MenuOpen();
            const int pick = dynamic_cast<const Choice&>(*catalog::Find("settings.menu.layout")).Index();
            const bool next = pick == 1 || (pick == 0 && input::LastDevice() == input::Device::Keyboard);
            const bool desk = open ? input::KeyboardLayout() : next;
            json out = {{"ok", true}, {"mod", mod::Name()}, {"version", mod::Version()}, {"open", open},
                {"layout", desk ? "keyboard" : "controller"}, {"process", GetCurrentProcessId()}};
            int page = 0;
            int tab = 0;
            const auto& pages = catalog::Pages();
            if ((desk ? novus::Where(page, tab) : novus::pad::Where(page, tab)) && page >= 0 &&
                page < static_cast<int>(pages.size()))
            {
                const auto& tabs = pages[static_cast<size_t>(page)].tabs;
                out["page"] = pages[static_cast<size_t>(page)].name;
                if (tab >= 0 && tab < static_cast<int>(tabs.size()))
                    out["tab"] = tabs[static_cast<size_t>(tab)].name;
            }
            return out;
        }

        // ------------------------------------------------------------------ what a command asks for

        const json& Need(const json& command, const char* name)
        {
            const auto at = command.find(name);
            if (at == command.end() || at->is_null())
                throw Refused{std::format("'{}' is missing", name)};
            return *at;
        }

        std::string Text(const json& command, const char* name)
        {
            const json& value = Need(command, name);
            if (!value.is_string())
                throw Refused{std::format("'{}' must be text", name)};
            return value.get<std::string>();
        }

        std::string TextOr(const json& command, const char* name)
        {
            return command.contains(name) && !command[name].is_null() ? Text(command, name) : std::string();
        }

        bool Flag(const json& command, const char* name)
        {
            const auto at = command.find(name);
            return at != command.end() && at->is_boolean() && at->get<bool>();
        }

        Feature* RowNamed(const std::string& id)
        {
            Feature* row = catalog::Find(id);
            if (!row)
                throw Refused{std::format("there's no row called {}", id)};
            row->Sync();
            return row;
        }

        // What the menu itself wouldn't let a player do.
        void NeedUsable(const Feature* row)
        {
            if (Hidden(row))
                throw Refused{std::format("{} isn't shown right now", row->Id()), {{"hidden", true}}};
            if (std::string lock = row->Blocked(); !lock.empty())
                throw Refused{std::format("{} is locked: {}", row->Id(), lock), {{"locked", true}, {"lock", lock}}};
        }

        // As the menu does before it runs a button that asks first.
        void NeedConfirmed(Button* button, bool confirmed)
        {
            if (button->ask)
                button->confirm = button->ask();
            if (!button->confirm.empty() && !confirmed)
                throw Refused{std::format("{} asks first. Send it again as confirmed", button->Id()),
                    {{"asks", true}, {"question", button->confirm}}};
        }

        void PressButton(Button* button, bool confirmed)
        {
            NeedUsable(button);
            if (button->Working())
                throw Refused{std::format("{} is still busy with its last press", button->Id())};
            NeedConfirmed(button, confirmed);
            button->Press();
        }

        void Press(Feature* row, bool confirmed)
        {
            if (const auto button = dynamic_cast<Button*>(row))
            {
                PressButton(button, confirmed);
                return;
            }
            const auto choice = dynamic_cast<Choice*>(row);
            if (!dynamic_cast<Toggle*>(row) && !(choice && choice->run))
                throw Refused{std::format("{} is a {}, so there's nothing to press", row->Id(), KindOf(row))};
            NeedUsable(row);
            if (row->Working())
                throw Refused{std::format("{} is still busy with its last press", row->Id())};
            row->Press();
        }

        void SetToggle(Toggle* toggle, const json& value)
        {
            bool on = false;
            if (value.is_boolean())
                on = value.get<bool>();
            else if (const std::string text = value.is_string() ? Lower(value.get<std::string>()) : std::string();
                     text == "on" || text == "true" || text == "off" || text == "false")
                on = text == "on" || text == "true";
            else
                throw Refused{std::format("{} takes on or off", toggle->Id())};
            toggle->Step(on ? 1 : -1);
        }

        void SetSlider(Slider* slider, const json& value)
        {
            float number = 0;
            if (value.is_number())
                number = value.get<float>();
            else
            {
                // The way it's typed in the menu, like 14:30 on a clock.
                const std::string text = value.is_string() ? value.get<std::string>() : std::string();
                std::optional<float> read = slider->parse ? slider->parse(text) : std::nullopt;
                if (!read)
                {
                    char* end = nullptr;
                    number = std::strtof(text.c_str(), &end);
                    if (text.empty() || end == text.c_str())
                        throw Refused{std::format("{} takes a number", slider->Id())};
                }
                else
                    number = *read;
            }
            if (!std::isfinite(number) || number < slider->Min() || number > slider->Max())
                throw Refused{std::format("{} goes from {:g} to {:g}", slider->Id(), slider->Min(), slider->Max())};
            slider->SetValue(number);
        }

        void SetChoice(Choice* choice, const json& value)
        {
            const auto& names = choice->Options();
            int index = -1;
            if (value.is_number_integer())
                index = value.get<int>();
            else if (value.is_string())
            {
                const std::string wanted = Lower(value.get<std::string>());
                const auto at = std::ranges::find_if(names, [&](const std::string& name) { return Lower(name) == wanted; });
                index = at == names.end() ? -1 : static_cast<int>(at - names.begin());
            }
            if (index < 0 || index >= choice->Count())
                throw Refused{std::format("{} has no such option", choice->Id()), {{"choices", names}}};
            choice->Pick(index);
        }

        void SetText(TextField* field, const json& value)
        {
            if (!value.is_string())
                throw Refused{std::format("{} takes text", field->Id())};
            std::string text = value.get<std::string>();
            const auto first = text.find_first_not_of(' ');
            text = first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(' ') - first + 1);
            if (text.empty() && !field->blank)
                throw Refused{std::format("{} can't be empty", field->Id())};
            const auto letters = std::ranges::count_if(text, [](char c) { return (c & 0xC0) != 0x80; });
            if (letters > static_cast<std::ptrdiff_t>(TextField::Limit))
                throw Refused{std::format("{} takes up to {} characters", field->Id(), TextField::Limit)};
            field->Set(std::move(text));
        }

        void SetRow(Feature* row, const json& value)
        {
            NeedUsable(row);
            if (const auto toggle = dynamic_cast<Toggle*>(row))
                SetToggle(toggle, value);
            else if (const auto slider = dynamic_cast<Slider*>(row))
                SetSlider(slider, value);
            else if (const auto choice = dynamic_cast<Choice*>(row))
                SetChoice(choice, value);
            else if (const auto field = dynamic_cast<TextField*>(row))
                SetText(field, value);
            else
                throw Refused{std::format("{} is a {} and holds no value to set", row->Id(), KindOf(row))};
        }

        // By the menu's own rule: a search empties, and anything else goes back to its default.
        void ResetRow(Feature* row)
        {
            NeedUsable(row);
            if (const auto slider = dynamic_cast<Slider*>(row); slider && slider->Live())
                throw Refused{std::format("{} is the game's own value and has no default", row->Id())};
            if (const auto field = dynamic_cast<TextField*>(row))
            {
                if (!field->blank)
                    throw Refused{std::format("{} has no default", row->Id())};
                field->Set({});
            }
            else if (dynamic_cast<Button*>(row) || dynamic_cast<Readout*>(row) || dynamic_cast<Group*>(row))
                throw Refused{std::format("{} is a {} and has no default", row->Id(), KindOf(row))};
            else if (!row->IsDefault())
                row->Reset();
        }

        // ------------------------------------------------------------------ browsers

        Browser* BrowserNamed(const std::string& id)
        {
            const auto browser = dynamic_cast<Browser*>(RowNamed(id));
            if (!browser)
                throw Refused{std::format("{} isn't a browser", id)};
            return browser;
        }

        template <class List>
        json NameAt(const List& list, int index)
        {
            if (index < 0 || index >= static_cast<int>(list.size()))
                return nullptr;
            if constexpr (std::is_same_v<typename List::value_type, std::string>)
                return list[static_cast<size_t>(index)];
            else
                return list[static_cast<size_t>(index)].name;
        }

        json DescribeEntry(const Browser& browser, const browse::Entry& entry)
        {
            json columns = json::object();
            for (size_t i = 0; i < browser.columns.size() && i < entry.values.size(); ++i)
                columns[browser.columns[i].name] = Tidy(entry.values[i]);
            return {{"key", entry.key}, {"name", entry.name}, {"detail", entry.detail}, {"group", entry.group},
                {"category", NameAt(browser.categories, entry.category)}, {"state", NameAt(browser.states, entry.state)},
                {"columns", std::move(columns)}};
        }

        // Every field, so the shot program can put the same list back.
        json Raw(const browse::Entry& entry)
        {
            return {{"key", entry.key}, {"name", entry.name}, {"detail", entry.detail}, {"about", entry.about},
                {"tags", entry.tags}, {"category", entry.category}, {"values", entry.values}, {"symbol", entry.symbol},
                {"group", entry.group}, {"state", entry.state}, {"tone", entry.tone}};
        }

        int EntryNamed(const Browser& browser, const json& wanted)
        {
            const auto& entries = browser.Entries();
            std::vector<int> found;
            if (wanted.is_number_unsigned())
            {
                const auto key = wanted.get<uint64_t>();
                for (size_t i = 0; i < entries.size(); ++i)
                    if (entries[i].key == key)
                        found.push_back(static_cast<int>(i));
            }
            else if (wanted.is_string())
            {
                const std::string name = Lower(wanted.get<std::string>());
                for (size_t i = 0; i < entries.size(); ++i)
                    if (Lower(entries[i].name) == name)
                        found.push_back(static_cast<int>(i));
            }
            else
                throw Refused{"an entry is a key or a name"};
            if (found.empty())
                throw Refused{std::format("{} has no entry {}", browser.Id(), wanted.dump())};
            if (found.size() > 1)
            {
                json same = json::array();
                for (const int index : found)
                    same.push_back(DescribeEntry(browser, entries[static_cast<size_t>(index)]));
                throw Refused{std::format("{} has {} entries called {}. Use a key", browser.Id(), found.size(), wanted.dump()),
                    {{"entries", std::move(same)}}};
            }
            return found.front();
        }

        // Selects the entry the way a click does. The filters are cleared when they hide it, since the menu couldn't have
        // picked it otherwise.
        void Pick(Browser& browser, const json& wanted)
        {
            const int index = EntryNamed(browser, wanted);
            const auto listed = [&] {
                const auto& shown = browser.Shown();
                return std::ranges::find(shown, index) != shown.end();
            };
            if (!listed())
                browser.ClearFilters();
            if (!listed())
                throw Refused{std::format("{} doesn't show that entry", browser.Id())};
            browser.Select(index);
        }

        json Picked(const Browser& browser)
        {
            const auto* entry = browser.SelectedEntry();
            if (!entry)
                return nullptr;
            json out = DescribeEntry(browser, *entry);
            out["about"] = entry->about;
            const std::string lock = browser.Locked();
            out["locked"] = !lock.empty();
            if (!lock.empty())
                out["lock"] = lock;
            json rows = json::array();
            for (Feature* row : browser.More())
                rows.push_back(Describe(row));
            out["rows"] = std::move(rows);
            return out;
        }

        json Browse(const json& command)
        {
            Browser* browser = BrowserNamed(Text(command, "id"));
            const std::string wanted = Lower(TextOr(command, "find"));
            const size_t most = command.value("most", size_t{0});
            json entries = json::array();
            size_t matches = 0;
            for (const auto& entry : browser->Entries())
            {
                if (!wanted.empty() && Lower(entry.name + "\n" + entry.detail + "\n" + entry.tags + "\n" + entry.group).find(wanted) ==
                                           std::string::npos)
                    continue;
                ++matches;
                if (!most || entries.size() < most)
                    entries.push_back(DescribeEntry(*browser, entry));
            }
            json out = DescribeBrowser(*browser);
            out["ok"] = true;
            out["matches"] = matches;
            out["entries"] = std::move(entries);
            out["picked"] = Picked(*browser);
            return out;
        }

        void SetCount(Browser& browser, const json& count)
        {
            if (!browser.amount)
                throw Refused{std::format("{} takes no count", browser.Id())};
            // Max is one step past the highest count.
            if (count.is_string() && Lower(count.get<std::string>()) == "max" && browser.primary.max)
                browser.amount->SetValue(browser.amount->Max());
            else if (count.is_number_integer() && count.get<int>() >= 1 && count.get<int>() <= std::max(browser.primary.most, 1))
                browser.amount->SetValue(count.get<float>());
            else
                throw Refused{std::format("{} takes a count from 1 to {}{}", browser.Id(), std::max(browser.primary.most, 1),
                    browser.primary.max ? ", or max" : "")};
        }

        // ------------------------------------------------------------------ on the pipe's thread

        std::stop_token stop;
        Clock::time_point flippedAt;

        void Rest(milliseconds time)
        {
            std::unique_lock guard(jobLock);
            jobDone.wait_for(guard, time, [] { return stopping; });
        }

        int WaitFor(const json& command, int usual)
        {
            const auto at = command.find("wait");
            return at != command.end() && at->is_number() ? std::clamp(at->get<int>(), 0, LongestWaitMs) : usual;
        }

        // Runs `act` on the menu's thread, then stays until the row's own result is in or the wait is over. A job that
        // marked its row busy is waited for past that.
        json Do(const json& command, int waitMs, std::function<Feature*()> act)
        {
            const uint64_t before = LastToast();
            Feature* row = nullptr;
            OnMenu([&] {
                row = act();
                return json::object();
            });
            const std::string label = row->LabelCopy();
            const auto began = Clock::now();
            const auto until = began + milliseconds(WaitFor(command, waitMs));
            const auto longest = began + milliseconds(LongestWaitMs);
            while (!stop.stop_requested() && Clock::now() < longest &&
                   (row->Working() || (Clock::now() < until && !ToastedAbout(label, before))))
                Rest(milliseconds(20));
            json out = OnMenu([row] { return json{{"ok", true}, {"row", Describe(row)}}; });
            out["toasts"] = ToastsAfter(before);
            return out;
        }

        json SetOpen(bool wanted)
        {
            if (input::MenuOpen() != wanted)
            {
                if (const auto since = Clock::now() - flippedAt; since < ToggleGap)
                    Rest(std::chrono::duration_cast<milliseconds>(ToggleGap - since));
                if (wanted)
                    input::RequestToggle();
                else
                    input::Close();
                for (int i = 0; i < 100 && input::MenuOpen() != wanted && !stop.stop_requested(); ++i)
                    Rest(milliseconds(20));
                flippedAt = Clock::now();
                if (input::MenuOpen() != wanted)
                    throw Refused{wanted ? "the menu didn't open" : "the menu didn't close"};
            }
            // A frame in its new state, so what's asked next sees it.
            OnMenu([] { return json::object(); });
            return OnMenu(&Status);
        }

        json SetLayout(const std::string& name)
        {
            const std::string wanted = Lower(name);
            const int index = wanted == "auto" ? 0 : wanted == "keyboard" ? 1 : wanted == "controller" ? 2 : -1;
            if (index < 0)
                throw Refused{"a layout is auto, keyboard or controller"};
            OnMenu([index] {
                dynamic_cast<Choice&>(*RowNamed("settings.menu.layout")).Pick(index);
                return json::object();
            });
            // The open menu follows from the window's thread, and the page follows a frame later.
            Rest(milliseconds(100));
            return OnMenu(&Status);
        }

        json Handle(const json& command)
        {
            const std::string what = Text(command, "do");
            if (what == "status")
                return OnMenu(&Status);
            if (what == "list")
                return OnMenu(&List);
            if (what == "get")
                return OnMenu([&] { return json{{"ok", true}, {"row", Describe(RowNamed(Text(command, "id")))}}; });
            if (what == "set")
                return Do(command, SetWaitMs, [&] {
                    Feature* row = RowNamed(Text(command, "id"));
                    SetRow(row, Need(command, "value"));
                    return row;
                });
            if (what == "reset")
                return Do(command, SetWaitMs, [&] {
                    Feature* row = RowNamed(Text(command, "id"));
                    ResetRow(row);
                    return row;
                });
            if (what == "press")
                return Do(command, PressWaitMs, [&] {
                    Feature* row = RowNamed(Text(command, "id"));
                    Press(row, Flag(command, "confirmed"));
                    return row;
                });
            if (what == "browse")
                return OnMenu([&] { return Browse(command); });
            if (what == "pick")
                return OnMenu([&] {
                    Browser* browser = BrowserNamed(Text(command, "id"));
                    NeedUsable(browser);
                    Pick(*browser, Need(command, "entry"));
                    return json{{"ok", true}, {"picked", Picked(*browser)}};
                });
            if (what == "run")
                return Do(command, PressWaitMs, [&]() -> Feature* {
                    Browser* browser = BrowserNamed(Text(command, "id"));
                    const bool second = Flag(command, "second");
                    Button* button = second ? browser->runSecond : browser->run;
                    if (!button || !(second ? browser->secondary : browser->primary).run)
                        throw Refused{std::format("{} has no {} action", browser->Id(), second ? "second" : "first")};
                    // In the same frame as the press, since the controller layout picks again every frame.
                    if (command.contains("entry"))
                        Pick(*browser, command["entry"]);
                    if (command.contains("count"))
                        SetCount(*browser, command["count"]);
                    PressButton(button, Flag(command, "confirmed"));
                    return button;
                });
            if (what == "entries")
                return OnMenu([] {
                    json lists = json::object();
                    for (const auto& row : catalog::All())
                        if (const auto browser = dynamic_cast<Browser*>(row.get()))
                        {
                            json entries = json::array();
                            for (const auto& entry : browser->Entries())
                                entries.push_back(Raw(entry));
                            lists[browser->Id()] = std::move(entries);
                        }
                    return json{{"ok", true}, {"lists", std::move(lists)}};
                });
            if (what == "open")
                return SetOpen(true);
            if (what == "close")
                return SetOpen(false);
            if (what == "show")
            {
                const std::string page = Text(command, "page");
                const std::string tab = TextOr(command, "tab");
                if (!novus::menu::Show(page, tab))
                    throw Refused{std::format("there's no page '{}' with a tab '{}'", page, tab)};
                OnMenu([] { return json::object(); });
                json now = OnMenu(&Status);
                const auto welcomed = dynamic_cast<const Toggle*>(catalog::Find("settings.menu.welcomed"));
                if (now["open"].get<bool>() && !now.contains("page") && welcomed && !welcomed->On())
                    throw Refused{"the welcome is up. Set settings.menu.welcomed on first"};
                return now;
            }
            if (what == "layout")
                return SetLayout(Text(command, "layout"));
            throw Refused{std::format("there's no command '{}'", what)};
        }

        std::string Answer(const std::string& line)
        {
            json reply;
            try
            {
                const json command = json::parse(line);
                if (!command.is_object())
                    throw Refused{"a command is a JSON object"};
                reply = Handle(command);
            }
            catch (const Refused& refused)
            {
                reply = Failure(refused);
            }
            catch (const std::exception& error)
            {
                reply = Failure({error.what()});
            }
            return reply.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
        }

        // ------------------------------------------------------------------ the pipe

        struct Handles
        {
            HANDLE pipe = INVALID_HANDLE_VALUE;
            HANDLE done = nullptr;
            ~Handles()
            {
                if (pipe != INVALID_HANDLE_VALUE)
                    CloseHandle(pipe);
                if (done)
                    CloseHandle(done);
            }
        };

        HANDLE stopEvent = nullptr;
        std::jthread server;

        // The user the game runs as and nobody else.
        PSECURITY_DESCRIPTOR OnlyThisUser()
        {
            HANDLE token = nullptr;
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
                return nullptr;
            alignas(TOKEN_USER) BYTE buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
            DWORD size = sizeof(buffer);
            const BOOL read = GetTokenInformation(token, TokenUser, buffer, size, &size);
            CloseHandle(token);
            LPWSTR sid = nullptr;
            if (!read || !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid, &sid))
                return nullptr;
            const std::wstring rule = std::wstring(L"D:P(A;;GA;;;") + sid + L")";
            LocalFree(sid);
            PSECURITY_DESCRIPTOR made = nullptr;
            ConvertStringSecurityDescriptorToSecurityDescriptorW(rule.c_str(), SDDL_REVISION_1, &made, nullptr);
            return made;
        }

        // Finishes an overlapped call. False when it failed or the mod is unloading.
        bool Finish(const Handles& handles, OVERLAPPED& call, BOOL started, DWORD& moved)
        {
            const DWORD error = started ? ERROR_SUCCESS : GetLastError();
            if (!started && error != ERROR_IO_PENDING)
                return error == ERROR_PIPE_CONNECTED;
            const HANDLE waits[] = {handles.done, stopEvent};
            if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0)
            {
                CancelIoEx(handles.pipe, &call);
                GetOverlappedResult(handles.pipe, &call, &moved, TRUE);
                return false;
            }
            return GetOverlappedResult(handles.pipe, &call, &moved, FALSE) != FALSE;
        }

        bool WriteAll(const Handles& handles, const std::string& text)
        {
            for (size_t sent = 0; sent < text.size();)
            {
                OVERLAPPED call{};
                call.hEvent = handles.done;
                DWORD moved = 0;
                const auto part = static_cast<DWORD>(std::min<size_t>(text.size() - sent, BufferSize));
                if (!Finish(handles, call, WriteFile(handles.pipe, text.data() + sent, part, nullptr, &call), moved) || !moved)
                    return false;
                sent += moved;
            }
            return true;
        }

        void Talk(const Handles& handles)
        {
            std::string pending;
            std::vector<char> buffer(BufferSize);
            for (;;)
            {
                OVERLAPPED call{};
                call.hEvent = handles.done;
                DWORD moved = 0;
                if (!Finish(handles, call, ReadFile(handles.pipe, buffer.data(), BufferSize, nullptr, &call), moved) || !moved)
                    return;
                pending.append(buffer.data(), moved);
                for (size_t end = pending.find('\n'); end != std::string::npos; end = pending.find('\n'))
                {
                    const std::string line = pending.substr(0, end);
                    pending.erase(0, end + 1);
                    if (!WriteAll(handles, Answer(line)))
                        return;
                }
                if (pending.size() > LongestLine)
                    return;
            }
        }

        void Serve(std::stop_token token)
        {
            stop = token;
            const std::wstring name = L"\\\\.\\pipe\\xtkit." + mod::WideId();
            const PSECURITY_DESCRIPTOR user = OnlyThisUser();
            if (!user)
            {
                log::Error("remote: the pipe's access rule couldn't be made, so there's no pipe");
                return;
            }
            SECURITY_ATTRIBUTES access{sizeof(access), user, FALSE};
            Handles handles;
            handles.done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            handles.pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, BufferSize, BufferSize, 0, &access);
            const DWORD error = GetLastError();
            LocalFree(user);
            if (handles.pipe == INVALID_HANDLE_VALUE || !handles.done)
            {
                log::Error("remote: the pipe didn't open, error {}", error);
                return;
            }
            log::Info("remote: listening on xtkit.{} ({})", mod::Id(), Marker);
            while (!token.stop_requested())
            {
                OVERLAPPED call{};
                call.hEvent = handles.done;
                DWORD moved = 0;
                if (Finish(handles, call, ConnectNamedPipe(handles.pipe, &call), moved))
                    Talk(handles);
                else if (!token.stop_requested())
                    Rest(milliseconds(100));
                DisconnectNamedPipe(handles.pipe);
            }
        }
    }

    void Start()
    {
        if (server.joinable())
            return;
        {
            std::scoped_lock guard(jobLock);
            stopping = false;
        }
        stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (stopEvent)
            server = std::jthread(&Serve);
    }

    void Stop()
    {
        if (!server.joinable())
            return;
        server.request_stop();
        {
            std::scoped_lock guard(jobLock);
            stopping = true;
        }
        jobDone.notify_all();
        SetEvent(stopEvent);
        server.join();
        CloseHandle(stopEvent);
        stopEvent = nullptr;
    }

    void Frame()
    {
        std::deque<std::shared_ptr<Job>> taken;
        {
            std::scoped_lock guard(jobLock);
            if (stopping)
                return;
            taken.swap(jobs);
            for (const auto& job : taken)
                job->taken = true;
        }
        for (const auto& job : taken)
        {
            json result;
            // A row's own code can fault on a bad game pointer. The game shouldn't go down for a test.
            const bool ran = guard::Run("remote", [&] {
                try
                {
                    result = job->work();
                }
                catch (const Refused& refused)
                {
                    result = Failure(refused);
                }
                catch (const std::exception& error)
                {
                    result = Failure({error.what()});
                }
            });
            if (!ran)
                result = Failure({"it faulted, see the log"});
            {
                std::scoped_lock guard(jobLock);
                job->result = std::move(result);
                job->done = true;
            }
            jobDone.notify_all();
        }
    }

    void Toasted(std::string_view kind, std::string_view title, std::string_view text)
    {
        std::scoped_lock guard(toastLock);
        toasts.push_back({++toastCount, std::string(kind), std::string(title), std::string(text)});
        if (toasts.size() > KeptToasts)
            toasts.pop_front();
    }
}
