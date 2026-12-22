#include "xt/novus/shell.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <windows.h>

#include <imgui.h>
#include <imgui_internal.h>

#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/input/actions.h"
#include "xt/input/pad.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/novus/anim.h"
#include "xt/novus/browse.h"
#include "xt/novus/chrome.h"
#include "xt/novus/focus.h"
#include "xt/novus/icons.h"
#include "xt/novus/look.h"
#include "xt/novus/notify.h"
#include "xt/novus/panels/common.h"
#include "xt/novus/prompts.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus
{
    namespace
    {
        struct PageState
        {
            int tab = 0;
            std::string search;
        };

        int activePage = 0;
        std::vector<PageState> pageStates;
        // A value being dragged on a slider that waits for release.
        std::unordered_map<const xt::Slider*, float> drafts;
        // What's typed into each text row, kept between frames.
        std::unordered_map<const Feature*, std::string> typed;

        ImGuiStorage& OpenStore()
        {
            static ImGuiStorage store;
            return store;
        }

        bool Opens(const Feature* row)
        {
            return dynamic_cast<const Group*>(row) || (dynamic_cast<const Readout*>(row) && !row->options.empty());
        }

        bool IsOn(const Feature* row)
        {
            return look::IsOn(row);
        }

        // Takes up what another thread handed the row, like a choice's list, as the pad does for every row it lists.
        bool Visible(Feature* row, std::string_view query)
        {
            row->Sync();
            if (row->hidden && row->hidden())
                return false;
            return query.empty() || panels::Matches(row->Label(), query) || panels::Matches(row->Help(), query);
        }

        // A slider's own text as a printf pattern, with any % doubled so it prints as it is.
        std::string Escaped(const std::string& text)
        {
            std::string format;
            for (const char c : text)
            {
                format += c;
                if (c == '%')
                    format += '%';
            }
            return format;
        }

        // Printf for a slider's value: the number, then its unit with any % doubled.
        std::string FormatOf(const xt::Slider* slider)
        {
            std::string format = "%g";
            for (const char c : slider->Unit())
            {
                format += c;
                if (c == '%')
                    format += '%';
            }
            return format;
        }

        void HelpTip(const std::string& text)
        {
            if (!text.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                Tooltip(text.c_str());
        }

        // The pointer is on the last item, a whole row drawn in a group. A plain rect test, since the controls inside
        // the row take the hover from the group. `resting` waits for the pointer to stop, as a tooltip does.
        bool RowHovered(bool resting)
        {
            if (!ImGui::IsWindowHovered() || ImGui::IsAnyItemActive() ||
                !ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()))
                return false;
            return !resting || GImGui->MouseStationaryTimer >= ImGui::GetStyle().HoverStationaryDelay;
        }

        // A locked row keeps its label readable, shows why under it, dims only its control and drops its changes.
        // `draw` says whether the row showed its help itself. The row cuts the reason to one line, and some rows show
        // no help, so resting the pointer anywhere on the row shows it whole.
        template <class Draw>
        void Locked(Feature* row, Draw&& draw)
        {
            const std::string reason = row->Blocked();
            ImGui::BeginGroup();
            bool helpShown = false;
            if (reason.empty())
                helpShown = draw(true);
            else
            {
                RowLockBegin(reason.c_str());
                draw(false);
                RowLockEnd();
            }
            const bool focused = RowFocused();
            ImGui::EndGroup();
            const std::string tip = !reason.empty() ? reason : helpShown ? std::string() : row->Help();
            if (!tip.empty() && RowHovered(true))
                Tooltip(tip.c_str());
            if (row->onFocus && (focused || RowHovered(false)))
                row->onFocus();
        }

        // Left and Right on the focused row step its value.
        void StepFocused(Feature* row, bool live)
        {
            if (!RowFocused() || !live)
                return;
            if (const int step = focus::Step())
                row->Step(step);
        }

        // Whether the row's label sits in the column a list's pictures share. A button holds its picture itself, a text
        // field's label sits over its box and a heading stands apart, so those only make room for their own.
        bool InColumn(const Feature* row)
        {
            return !dynamic_cast<const xt::Button*>(row) && !dynamic_cast<const xt::TextField*>(row) && !Opens(row);
        }

        // Whether any row in the list shows a picture. Then the ones without keep its room, so the labels line up.
        bool Pictured(const std::vector<Feature*>& rows)
        {
            return std::any_of(rows.begin(), rows.end(), [](const Feature* row) {
                return InColumn(row) && !(row->hidden && row->hidden()) && !look::IconOf(*row).Empty();
            });
        }

        // The row's picture leads its label for as long as this lives.
        struct PictureScope
        {
            PictureScope(const Feature* row, bool keepRoom)
            {
                RowIconBegin(look::IconOf(*row), keepRoom && InColumn(row));
            }
            ~PictureScope()
            {
                RowIconEnd();
            }
            PictureScope(const PictureScope&) = delete;
            PictureScope& operator=(const PictureScope&) = delete;
        };

        void DrawRow(Feature* row, std::string_view query, bool pictures = false);
        bool DrawButton(xt::Button* button, float width, bool showValue = true);

        // A row's options under it, for a row with nothing of its own to open them with.
        void DrawInline(Feature* row)
        {
            const bool pictures = Pictured(row->options);
            ImGui::Indent(T().space.md);
            for (Feature* option : row->options)
                DrawRow(option, {}, pictures);
            ImGui::Unindent(T().space.md);
        }

        void DrawOptions(Feature* row, bool open)
        {
            if (!DisclosureBegin("##options", open, StableId(row->Id())))
                return;
            const bool pictures = Pictured(row->options);
            ImGui::Indent(T().space.lg);
            for (Feature* option : row->options)
                DrawRow(option, {}, pictures);
            ImGui::Unindent(T().space.lg);
            DisclosureEnd();
        }

        // `pictures` says a row beside this one has a picture, so this one keeps the room for it.
        void DrawRow(Feature* row, std::string_view query, bool pictures)
        {
            if (!Visible(row, query))
                return;
            const panels::IdScope scope(row->Id());
            const PictureScope picture(row, pictures);
            const std::string& label = row->Label();
            const std::string& help = row->Help();

            if (const auto toggle = dynamic_cast<xt::Toggle*>(row))
            {
                const bool hasOptions = look::HasOptions(row);
                const ImGuiID key = StableId(row->Id());
                bool open = hasOptions && (!query.empty() || OpenStore().GetBool(key, false));
                Locked(row, [&](bool live) {
                    bool on = toggle->On();
                    if (Toggle(label.c_str(), &on, help.empty() ? nullptr : help.c_str(), hasOptions ? &open : nullptr) &&
                        live)
                        toggle->Step(on ? 1 : -1);
                    StepFocused(row, live);
                    return true;
                });
                if (hasOptions)
                {
                    if (query.empty())
                        OpenStore().SetBool(key, open);
                    DrawOptions(row, open);
                }
                return;
            }

            if (const auto slider = dynamic_cast<xt::Slider*>(row))
            {
                Locked(row, [&](bool live) {
                    // A slider that waits for release shows the dragged value but only hands it on when let go.
                    const auto draft = drafts.find(slider);
                    float value = draft != drafts.end() ? draft->second : slider->Value();
                    const float initial = slider->Default();
                    // The row shows the dragged value, so it asks the text itself. A value with no name shows as the number.
                    const std::string named = slider->text ? slider->text(value) : std::string();
                    const std::string format = slider->Live() && !slider->Known() ? std::string("--")
                                               : !named.empty()                       ? Escaped(named)
                                                                                      : FormatOf(slider);
                    // A live value has no default to go back to.
                    const bool moved =
                        SliderFloat(label.c_str(), &value, slider->Min(), slider->Max(), format.c_str(), nullptr,
                            slider->Live() ? nullptr : &initial, slider->StepSize()) &&
                        live;
                    if (!slider->onRelease)
                    {
                        if (moved)
                            slider->SetValue(value);
                    }
                    else
                    {
                        if (moved)
                            drafts[slider] = slider->Snapped(value);
                        if (!SliderHeld())
                            if (const auto kept = drafts.find(slider); kept != drafts.end())
                            {
                                slider->SetValue(kept->second);
                                drafts.erase(kept);
                            }
                    }
                    StepFocused(row, live);
                    return false;
                });
                if (look::HasOptions(row))
                    DrawInline(row);
                return;
            }

            if (const auto choice = dynamic_cast<xt::Choice*>(row))
            {
                Locked(row, [&](bool live) {
                    int index = choice->Index();
                    const auto& options = choice->Options();
                    // Two to four short options are a segmented control. Anything else is a dropdown.
                    bool segmented = options.size() >= 2 && options.size() <= 4;
                    for (const auto& option : options)
                        segmented = segmented && option.size() <= 14;
                    bool changed = false;
                    if (segmented)
                    {
                        std::array<const char*, 4> names{};
                        for (size_t i = 0; i < options.size(); ++i)
                            names[i] = options[i].c_str();
                        changed = Segmented(label.c_str(), &index, names.data(), static_cast<int>(options.size()),
                            help.empty() ? nullptr : help.c_str());
                    }
                    else
                        changed = Dropdown(label.c_str(), &index, options);
                    if (changed && live)
                        choice->Pick(index);
                    StepFocused(row, live);
                    if (choice->run && Button("Run", ButtonStyle::Secondary) && live)
                        choice->Press();
                    return segmented;
                });
                if (look::HasOptions(row))
                    DrawInline(row);
                return;
            }

            if (const auto field = dynamic_cast<xt::TextField*>(row))
            {
                auto& text = typed.try_emplace(row, row->ValueText()).first->second;
                Locked(row, [&](bool live) {
                    if (TextField(label.c_str(), &text, "", false, {}, live) && live)
                        field->Set(text);
                    return false;
                });
                if (look::HasOptions(row))
                    DrawInline(row);
                return;
            }

            // A button among a row's options, like Delete on a saved spot.
            if (const auto button = dynamic_cast<xt::Button*>(row))
            {
                DrawButton(button, ImGui::GetContentRegionAvail().x);
                return;
            }

            if (Opens(row))
            {
                Overline(label.c_str());
                HelpTip(help);
                DrawInline(row);
                return;
            }

            if (dynamic_cast<xt::Readout*>(row))
            {
                const std::string value = row->ValueText();
                KeyValue(label.c_str(), value.c_str());
                HelpTip(help);
            }
        }

        // A button's own options, like Rename and Clear on a saved spot, in a dialog of their own. A button in it runs
        // and closes it, the way the pad's options list does.
        void DrawOptions(xt::Button* button, const char* id)
        {
            if (!ModalBegin(id, button->Label().c_str(), IconRef(Icon::Pencil)))
                return;
            bool ran = false;
            const float full = ImGui::GetContentRegionAvail().x;
            const bool pictures = Pictured(button->options);
            for (Feature* option : button->options)
            {
                if (option->hidden && option->hidden())
                    continue;
                if (const auto action = dynamic_cast<xt::Button*>(option))
                    ran |= DrawButton(action, full);
                else
                    DrawRow(option, {}, pictures);
            }
            // The options apart from the pair that closes the dialog, so Clear isn't read as part of it.
            Spacer(T().space.lg);
            // Done keeps what was typed even without Enter, and Cancel drops it.
            const ModalResult result = ModalFooter("Done");
            for (Feature* option : button->options)
                if (const auto field = dynamic_cast<xt::TextField*>(option); field && result != ModalResult::None)
                {
                    if (const auto text = typed.find(option); text != typed.end())
                    {
                        if (result == ModalResult::Confirm && text->second != field->ValueText())
                            field->Set(text->second);
                        typed.erase(text);
                    }
                }
            if (result != ModalResult::None || ran)
                ImGui::CloseCurrentPopup();
            ModalEnd();
        }

        // True when the button ran.
        bool DrawButton(xt::Button* button, float width, bool showValue)
        {
            const panels::IdScope scope(button->Id());
            const std::string reason = button->Blocked();
            const bool asks = !button->confirm.empty() || button->ask;
            const int first = reason.empty() ? 0 : DimBegin();
            // Its own dialog per button. Two buttons in one grid would otherwise draw into the same one.
            const std::string confirmId = "##confirm" + button->Id();
            const ButtonStyle style = button->danger ? ButtonStyle::Danger : button->primary ? ButtonStyle::Primary : ButtonStyle::Subtle;
            // What it acts on, like your health beside Heal Now, sits on the button's right.
            const std::string value = showValue ? button->ValueText() : std::string();
            // A button with options of its own gets a pencil beside it, and a right click opens them too. They open
            // even while the button is locked, as on a pad.
            const bool hasOptions = look::HasOptions(button);
            const float pencil = hasOptions ? ControlHeight() : 0.0f;
            const float gap = hasOptions ? T().space.xs : 0.0f;
            const bool pressed =
                Button(button->Label().c_str(), style, ImVec2(width - pencil - gap, 0.0f), look::IconOf(*button),
                    value.c_str());
            const bool rightClicked = hasOptions && ImGui::IsItemClicked(ImGuiMouseButton_Right);
            bool about = ImGui::IsItemHovered();
            if (!reason.empty())
                DimEnd(first, 0.45f);
            HelpTip(reason.empty() ? button->Help() : reason);
            if (hasOptions)
            {
                const std::string optionsId = "##options" + button->Id();
                ImGui::SameLine(0.0f, gap);
                if (IconButton("##edit", IconRef(Icon::Pencil), "Edit", pencil) || rightClicked)
                    ModalOpen(optionsId.c_str());
                about = about || ImGui::IsItemHovered() || ModalIsOpen(optionsId.c_str());
                DrawOptions(button, optionsId.c_str());
            }
            if (about && button->onFocus)
                button->onFocus();

            if (pressed && reason.empty())
            {
                if (asks)
                {
                    if (button->ask)
                        button->confirm = button->ask();
                    ModalOpen(confirmId.c_str());
                }
                else
                    button->Press();
            }
            bool ran = pressed && reason.empty() && !asks;
            if (asks && ConfirmModal(confirmId.c_str(), button->Label().c_str(), button->confirm.c_str(),
                            button->Label().c_str(), button->danger) == ModalResult::Confirm)
            {
                button->Press();
                ran = true;
            }
            return ran;
        }

        void DrawCard(const catalog::Section& section, int index, float width, float fixedHeight, std::string_view query)
        {
            std::vector<Feature*> rows;
            std::vector<xt::Button*> buttons;
            for (Feature* row : section.rows)
            {
                if (!Visible(row, query))
                    continue;
                if (const auto button = dynamic_cast<xt::Button*>(row))
                    buttons.push_back(button);
                else
                    rows.push_back(row);
            }

            const panels::IdScope scope(index);
            PushColumnWidth(width);
            // Live values on the right of the header band, each a glyph and its number.
            const auto stats = [&section] {
                const Theme& t = T();
                const float glyph = Px(16.0f);
                std::vector<std::pair<IconRef, std::string>> shown;
                float width = 0;
                for (const auto& stat : section.stats)
                {
                    std::string value = stat.value ? stat.value->ValueText() : std::string();
                    if (value.empty())
                        continue;
                    width += (width > 0 ? t.space.md : 0.0f) + glyph + t.space.xs + MeasureText(t.type.small, value.c_str()).x;
                    shown.emplace_back(IconRef(look::Glyph(stat.symbol)), std::move(value));
                }
                // The mode first, so it takes the right edge and the values sit before it.
                if (const auto mode = section.mode)
                {
                    std::vector<const char*> names;
                    for (const std::string& option : mode->Options())
                        names.push_back(option.c_str());
                    const int count = static_cast<int>(names.size());
                    if (CardHeaderBegin(SegmentedFieldWidth(names.data(), count)))
                    {
                        // Locked, it dims like a locked row's control, and why shows on hover since the header has
                        // no room to say.
                        const std::string reason = mode->Blocked();
                        const panels::IdScope modeScope(mode->Id());
                        int index = mode->Index();
                        const int first = reason.empty() ? 0 : DimBegin();
                        ImGui::BeginGroup();
                        if (SegmentedField("##mode", &index, names.data(), count) && reason.empty())
                            mode->Pick(index);
                        ImGui::EndGroup();
                        if (!reason.empty())
                            DimEnd(first, 0.45f);
                        const std::string tip = reason.empty() ? mode->Help() : reason;
                        if (!tip.empty() && RowHovered(true))
                            Tooltip(tip.c_str());
                        CardHeaderEnd();
                    }
                }
                if (shown.empty() || !CardHeaderBegin(width))
                    return;
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const float cy = at.y + ControlHeight() * 0.5f;
                float x = at.x;
                for (const auto& [icon, value] : shown)
                {
                    DrawIconRef(dl, icon, ImVec2(x + glyph * 0.5f, cy), glyph, t.color.inkMute, 1.1f);
                    x += glyph + t.space.xs;
                    DrawString(dl, t.type.small, ImVec2(x, TextTopForCentre(t.type.small, cy, TextWeight::Semibold)), t.color.ink,
                        value.c_str(), nullptr, TextWeight::Semibold);
                    x += MeasureText(t.type.small, value.c_str()).x + t.space.md;
                }
                CardHeaderEnd();
            };
            CardBegin(section.heading.empty() ? nullptr : section.heading.c_str(), look::IconOf(section),
                look::ToneOf(section), static_cast<int>(rows.size() + buttons.size()), fixedHeight, CardHeader::Leading,
                stats);
            if (section.status)
            {
                const std::string status = section.status->ValueText();
                Faint(status.c_str());
            }
            const bool pictures = Pictured(rows);
            for (Feature* row : rows)
                DrawRow(row, query, pictures);

            if (!rows.empty() && !buttons.empty())
                Divider();
            // Actions go two to a line, and a last odd one takes the whole line.
            const float gap = T().space.sm;
            const float full = ImGui::GetContentRegionAvail().x;
            const float half = std::floor((full - gap) * 0.5f);
            for (size_t i = 0; i < buttons.size(); ++i)
            {
                const bool alone = i + 1 == buttons.size() && i % 2 == 0;
                if (i % 2 == 1)
                    ImGui::SameLine(0.0f, gap);
                // Lines of buttons as far apart as the two in a line.
                else if (i > 0)
                    Spacer(gap - ImGui::GetStyle().ItemSpacing.y);
                DrawButton(buttons[i], alone ? full : half);
            }

            CardEnd();
            PopColumnWidth();
        }

        bool HasRows(const catalog::Section& section, std::string_view query)
        {
            return std::any_of(section.rows.begin(), section.rows.end(),
                [query](Feature* row) { return Visible(row, query); });
        }

        void DrawPage(int pageIndex, const catalog::Page& page)
        {
            const Theme& t = T();
            PageState& state = pageStates[static_cast<size_t>(pageIndex)];
            const int tabCount = static_cast<int>(page.tabs.size());
            state.tab = std::clamp(state.tab, 0, std::max(0, tabCount - 1));

            // The page head: the tab strip, and the search beside it. A page with one tab shows it under the
            // page's own name, so every page reads the same.
            const float pageW = ImGui::GetContentRegionAvail().x;
            const float searchW = std::max(Px(180.0f), pageW * 0.32f);
            float stripW = std::max(Px(160.0f), pageW - searchW - t.space.md);
            std::vector<std::array<char, 64>> labels(std::max<size_t>(page.tabs.size(), 1));
            std::vector<const char*> names;
            for (size_t i = 0; i < page.tabs.size(); ++i)
            {
                int on = 0;
                for (const auto& section : page.tabs[i].sections)
                    on += static_cast<int>(std::count_if(section.rows.begin(), section.rows.end(), IsOn));
                const char* name = tabCount == 1 ? page.name.c_str() : page.tabs[i].name.c_str();
                panels::TabLabel(labels[i].data(), labels[i].size(), name, on);
                names.push_back(labels[i].data());
            }
            const auto browserOf = [&] { return tabCount > 0 ? page.tabs[static_cast<size_t>(state.tab)].browser : nullptr; };
            Browser* browser = browserOf();
            const auto browserButton = [](xt::Button* button, float width) { return DrawButton(button, width, false); };
            // A browser's whole-list buttons sit beside its search, in the room the tabs leave.
            const float extrasRoom = stripW - t.space.md -
                                     (names.empty() ? 0.0f : TabStripWidth(names.data(), static_cast<int>(names.size())));
            const float extrasW = browser ? BrowserExtrasWidth(*browser, extrasRoom) : 0.0f;
            if (extrasW > 0.0f)
                stripW -= extrasW + t.space.md;
            if (!names.empty())
            {
                ImGui::BeginGroup();
                PushColumnWidth(stripW);
                TabStrip("##tabs", &state.tab, names.data(), static_cast<int>(names.size()));
                PopColumnWidth();
                ImGui::EndGroup();
                ImGui::SameLine(0.0f, t.space.md);
            }
            if (extrasW > 0.0f)
            {
                // The strip may have just changed the tab. The room was measured for the old one, so it stays empty
                // for this frame.
                const bool same = browser == browserOf();
                ImGui::BeginGroup();
                if (same)
                    DrawBrowserExtras(*browser, extrasRoom, browserButton);
                else
                    ImGui::Dummy(ImVec2(extrasW, ControlHeight()));
                ImGui::EndGroup();
                ImGui::SameLine(0.0f, t.space.md);
            }
            browser = browserOf();
            // A browser tab's search is the browser's own, so the pad and this field always agree.
            ImGui::BeginGroup();
            PushColumnWidth(searchW);
            if (browser && browser->search)
            {
                std::string& text = typed.try_emplace(browser->search, browser->Query()).first->second;
                const size_t first = text.find_first_not_of(' ');
                const std::string trimmed =
                    first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(' ') - first + 1);
                if (trimmed != browser->Query())
                    text = browser->Query();
                const std::string hint = std::format("Search {} items", browser->CountIn(-1));
                if (SearchField("##browse", &text, hint.c_str()))
                    browser->search->Set(text);
            }
            else
                SearchField("##search", &state.search, "Search everything here");
            PopColumnWidth();
            ImGui::EndGroup();
            Spacer(t.space.sm);

            if (browser)
            {
                const ImVec2 room = ImGui::GetContentRegionAvail();
                // The picked entry's name is right above its buttons, so they don't repeat it.
                DrawBrowser(*browser, ImVec2(room.x, std::max(Px(160.0f), room.y)),
                    [](Feature* row) { DrawRow(row, {}); }, browserButton);
                return;
            }

            const std::string query = state.search;
            const bool searching = !query.empty();
            const float bodyH = std::max(Px(120.0f), ImGui::GetContentRegionAvail().y);
            ImGui::BeginChild("##body", ImVec2(-1.0f, bodyH), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
            {
                const float gap = t.space.lg;
                const float innerW = ImGui::GetContentRegionAvail().x;
                const float columnW = std::max(Px(200.0f), (innerW - gap) * 0.5f);
                // Under this a column is too narrow for a label beside its control, so the cards stack in one.
                const bool single = innerW < Px(820.0f);

                std::vector<const catalog::Section*> sections;
                const int first = searching ? 0 : state.tab;
                const int last = searching ? tabCount - 1 : state.tab;
                for (int i = first; i <= last && i < tabCount; ++i)
                {
                    const auto& tab = page.tabs[static_cast<size_t>(i)];
                    for (const auto& section : tab.sections)
                        if (HasRows(section, query))
                            sections.push_back(&section);
                    if (tab.more)
                        for (const auto& section : tab.more())
                            if (HasRows(section, query))
                                sections.push_back(&section);
                }

                std::vector<panels::CardCell> grid;
                grid.reserve(sections.size());
                for (size_t i = 0; i < sections.size(); ++i)
                {
                    const catalog::Section* section = sections[i];
                    const int index = static_cast<int>(i);
                    grid.emplace_back([section, index, &query](float width, float fixedHeight) {
                        DrawCard(*section, index, width, fixedHeight, query);
                    });
                }
                // Stacked cards run their full height and the page scrolls, so there's one scrollbar and not two.
                panels::CardGrid(grid, columnW, gap, searching ? 9000 + pageIndex : pageIndex * 100 + state.tab,
                    single ? 0.0f : bodyH, 0.5f, single);

                if (sections.empty())
                {
                    if (searching)
                        EmptyState(icons::Search, "Nothing matches", "Try a shorter word, or clear the search.");
                    else if (tabCount > 0 && page.tabs[static_cast<size_t>(state.tab)].empty)
                    {
                        const std::string why = page.tabs[static_cast<size_t>(state.tab)].empty();
                        EmptyState(icons::Info, "Nothing here yet", why.c_str());
                    }
                }
            }
            ImGui::EndChild();
        }


        // A key's name as the welcome shows it.
        std::string Pretty(const std::string& name)
        {
            if (name == "MOUSE3")
                return "Middle Mouse";
            if (name == "MOUSE4")
                return "Mouse 4";
            if (name == "MOUSE5")
                return "Mouse 5";
            return name;
        }

        // The first time the keyboard and mouse menu opens: how to get back to it, the layout, and the key that lets
        // the player look around with the menu still up.
        struct Welcome
        {
            bool shown = false;
            bool capturing = false;
            // The key they tried can't be the cursor key.
            bool refused = false;
        };

        // One line of text with a prompt glyph in front, like the open key.
        void PromptLine(input::Device device, prompts::Hint hint, const char* text)
        {
            const Theme& t = T();
            const float h = Px(24.0f);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float used = prompts::DrawHint(ImGui::GetWindowDrawList(), device, hint, ImVec2(at.x, at.y + h * 0.5f), h);
            DrawString(ImGui::GetWindowDrawList(), t.type.small,
                ImVec2(at.x + used + t.space.sm, TextTopForCentre(t.type.small, at.y + h * 0.5f)), t.color.inkMute, text);
            ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, h));
        }

        void DrawWelcome()
        {
            static Welcome state;
            static const auto welcomed = dynamic_cast<xt::Toggle*>(catalog::Find("settings.menu.welcomed"));
            static const auto layout = dynamic_cast<xt::Choice*>(catalog::Find("settings.menu.layout"));
            if (!welcomed || welcomed->On())
                return;
            constexpr const char* Id = "##welcome";
            if (!state.shown)
            {
                state.shown = true;
                // Middle Mouse is the one to recommend, so it's picked unless they already chose a key of their own.
                if (input::CursorKeyName() == "F2")
                    input::SetCursorKey("MOUSE3");
            }
            // Until Done is pressed. Closing the menu or switching layouts puts it away, and it opens again here.
            if (!ModalIsOpen(Id))
                ModalOpen(Id);

            if (state.capturing)
                if (const std::string name = input::TakeCapturedKey(); !name.empty())
                {
                    state.refused = !input::SetCursorKey(name);
                    state.capturing = false;
                }

            if (!ModalBeginBranded(Id, "Welcome to", Px(520.0f)))
                return;
            const Theme& t = T();
            PromptLine(input::Device::Keyboard, prompts::Hint::Open, "opens and closes the menu.");
            if (input::pad::OpensMenu())
            {
                Spacer(t.space.xs);
                PromptLine(input::Device::Xbox, prompts::Hint::Open, "pressed in together does the same on a controller.");
            }
            Spacer(t.space.md);

            if (layout)
            {
                int index = layout->Index();
                std::vector<const char*> names;
                for (const std::string& option : layout->Options())
                    names.push_back(option.c_str());
                // The heading on its own line, so the three choices get the whole width and the word isn't cut.
                Overline("Layout");
                if (Segmented("##layout", &index, names.data(), static_cast<int>(names.size())))
                    layout->Pick(index);
                Spacer(t.space.xs);
                MutedWrapped("Auto follows what you used last, keyboard and mouse or a controller.");
                Spacer(t.space.md);
            }

            const std::string key = state.capturing ? std::string("Press a key or mouse button") : Pretty(input::CursorKeyName());
            KeyValue("Look-around key", key.c_str());
            Spacer(t.space.xs);
            MutedWrapped(state.refused ? "That one can't be used. The open key and the left and right buttons are taken."
                                       : "With the menu open, press it to look around, and again to use the menu.");
            Spacer(t.space.md);
            // Both buttons on one line, so the dialog still fits a small window.
            const float row = ImGui::GetContentRegionAvail().x;
            const float changeW = (row - t.space.sm) * 0.4f;
            if (Button(state.capturing ? "Never Mind" : "Change Key", ButtonStyle::Secondary, ImVec2(changeW, 0.0f)))
            {
                state.capturing = !state.capturing;
                state.refused = false;
                input::CaptureNextKey(state.capturing);
            }
            ImGui::SameLine(0.0f, t.space.sm);
            const bool done = Button("Done", ButtonStyle::Primary, ImVec2(row - t.space.sm - changeW, 0.0f));
            if (done)
                ImGui::CloseCurrentPopup();
            ModalEnd();
            if (!done)
                return;
            if (state.capturing)
                input::CaptureNextKey(false);
            state.capturing = false;
            welcomed->Step(1);
        }

        // PgUp and PgDn walk the tabs, and past either end the pages.
        void StepTab(int direction)
        {
            const auto& pages = catalog::Pages();
            const int count = static_cast<int>(pages.size());
            if (count == 0)
                return;
            int& tab = pageStates[static_cast<size_t>(activePage)].tab;
            const int next = tab + direction;
            if (next >= 0 && next < static_cast<int>(pages[static_cast<size_t>(activePage)].tabs.size()))
            {
                tab = next;
                return;
            }
            activePage = (activePage + direction + count) % count;
            const int tabs = static_cast<int>(pages[static_cast<size_t>(activePage)].tabs.size());
            pageStates[static_cast<size_t>(activePage)].tab = direction > 0 ? 0 : std::max(0, tabs - 1);
        }

        void ResetFrameStacks()
        {
            const int left = detail::ResetContainerStacks() + detail::ResetModalStack() + detail::ResetDisplayDepth() +
                             detail::ResetPanelStack();
            if (left)
                Log::Warn(Cat::Ui, "novus: {} widget frames were left open last frame and were dropped", left);
        }
    }

    int panels::detail::ResetSectionStacks()
    {
        return 0;
    }

    void Show(int page, int tab)
    {
        if (page < 0 || page >= static_cast<int>(catalog::Pages().size()))
            return;
        pageStates.resize(catalog::Pages().size());
        activePage = page;
        if (tab >= 0)
            pageStates[static_cast<size_t>(page)].tab = tab;
    }

    bool Where(int& page, int& tab)
    {
        if (activePage < 0 || activePage >= static_cast<int>(pageStates.size()))
            return false;
        page = activePage;
        tab = pageStates[static_cast<size_t>(activePage)].tab;
        return true;
    }

    bool Frame(bool open)
    {
        ResetFrameStacks();
        ImGui::GetStyle().ItemSpacing = ImVec2(T().space.sm, T().space.xs);
        const float openT = Ease::OutCubic(Anim::To(ImGui::GetID("##shellopen"), open ? 1.0f : 0.0f, T().motion.base));
        if (!open)
            return false;

        const auto& pages = catalog::Pages();
        pageStates.resize(pages.size());
        activePage = std::clamp(activePage, 0, std::max(0, static_cast<int>(pages.size()) - 1));

        // Only presses with the game in front are the menu's, and keys only with the pointer on. A pad's always are.
        auto actions = input::TakeActions();
        if (!input::Focused())
            actions.clear();
        else if (!input::CursorMode())
            std::erase_if(actions, [](const input::Press& press) { return !press.pad; });
        focus::Begin(actions);
        for (const auto& press : actions)
            if (press.action == input::Action::PrevTab || press.action == input::Action::NextTab)
                StepTab(press.action == input::Action::NextTab ? 1 : -1);

        bool keep = true;
        PanelFlags flags;
        flags.closable = true;
        flags.minimisable = false;
        flags.resizable = false;
        flags.scrollable = false;
        flags.branded = true;
        const std::string title = mod::Name();
        if (!PanelBegin(title.c_str(), &keep, flags))
        {
            if (!keep)
                input::Close();
            return true;
        }
        const ImVec2 windowMin = ImGui::GetWindowPos();
        const ImVec2 windowSize = ImGui::GetWindowSize();
        Notify::Anchor(windowMin, ImVec2(windowMin.x + windowSize.x, windowMin.y + windowSize.y));

        std::vector<const char*> names;
        std::vector<IconRef> icons;
        for (const auto& page : pages)
        {
            names.push_back(page.name.c_str());
            icons.push_back(look::IconOf(page));
        }

        const ImVec2 shellSize = ImGui::GetContentRegionAvail();
        // No badges. The tab strip carries what's on.
        NavRail("##nav", &activePage, icons.data(), names.data(), nullptr, nullptr, static_cast<int>(names.size()),
            shellSize.y);
        ImGui::SameLine(0.0f, 0.0f);

        const float gutter = T().space.xl;
        const float top = T().space.md;
        ImGui::BeginGroup();
        {
            const float pageW = std::max(shellSize.x - NavRailWidth(), Px(200.0f));
            const float innerW = std::max(pageW - gutter * 2.0f, Px(160.0f));
            ImGui::Indent(gutter);
            PushColumnWidth(innerW);
            Spacer(top + (1.0f - openT) * T().space.sm);
            if (!pages.empty())
            {
                const float bodyH = std::max(Px(80.0f), ImGui::GetContentRegionAvail().y - top);
                ImGui::BeginChild("##page", ImVec2(innerW, bodyH), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                DrawPage(activePage, pages[static_cast<size_t>(activePage)]);
                ImGui::EndChild();
            }
            PopColumnWidth();
            ImGui::Unindent(gutter);
        }
        ImGui::EndGroup();

        DrawWelcome();
        focus::Draw();
        PanelEnd();
        if (!keep)
            input::Close();
        return true;
    }
}
