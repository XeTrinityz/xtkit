#include "xt/novus/shell.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include <windows.h>

#include <imgui.h>
#include <imgui_internal.h>

#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/features/hotkeys.h"
#include "xt/input/actions.h"
#include "xt/input/held.h"
#include "xt/input/keyboard.h"
#include "xt/input/pad.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/novus/anim.h"
#include "xt/novus/brand.h"
#include "xt/novus/browse.h"
#include "xt/novus/chrome.h"
#include "xt/novus/color.h"
#include "xt/novus/focus.h"
#include "xt/novus/icons.h"
#include "xt/novus/legend.h"
#include "xt/novus/look.h"
#include "xt/novus/notify.h"
#include "xt/novus/panels/common.h"
#include "xt/novus/prompts.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"
#include "xt/toast.h"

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
        // What each text row's value was when it was last drawn, so the box follows the game when that moves.
        std::unordered_map<const Feature*, std::string> seen;
        // Set while a row's options are drawn in their dialog, where Done and Cancel decide what's typed.
        bool inDialog = false;
        // Set while a card that has the page's whole width is drawn. Its rows go two to a line.
        bool twoUp = false;
        // How tall each of those rows is by itself, as last drawn, for the one beside it to match.
        std::unordered_map<const Feature*, float> rowHeights;

        std::atomic<bool> hotkeyOffered = false;
        // The same for the frame that's being drawn.
        bool hotkeyOffering = false;
        // The row that waits for its hotkey.
        const Feature* hotkeyRow = nullptr;
        // When it gives up, so a player who walked off doesn't lose the next key they press.
        ULONGLONG hotkeyUntil = 0;
        constexpr ULONGLONG HotkeyWaitMs = 8000;
        // The row a click just stopped waiting, so the same click on its keycap doesn't start it again.
        const Feature* hotkeyStopped = nullptr;

        void WaitForHotkey(const Feature* row)
        {
            hotkeyRow = row;
            hotkeyUntil = GetTickCount64() + HotkeyWaitMs;
            input::CaptureNextKey(row != nullptr);
        }

        // What stands in the place of the waiting row's keycaps: the prompt, or what's held so far.
        std::vector<std::string> HotkeyPrompt()
        {
            using input::held::Key;
            std::vector<std::string> keys;
            if (Key(VK_CONTROL) || Key(VK_LCONTROL) || Key(VK_RCONTROL))
                keys.push_back("Ctrl");
            if (Key(VK_SHIFT) || Key(VK_LSHIFT) || Key(VK_RSHIFT))
                keys.push_back("Shift");
            keys.push_back(keys.empty() ? "Press a key" : "\xE2\x80\xA6");
            return keys;
        }

        void OfferHotkey(const Feature* row, bool pointed)
        {
            if (!pointed || !hotkeys::Allowed(*row))
                return;
            hotkeyOffering = true;
            if (focus::HotkeyPressed() && !hotkeyRow)
                WaitForHotkey(row);
        }

        void SayHotkey(const Feature* row, std::vector<prompts::Prompt>& hints)
        {
            if (hotkeys::Allowed(*row))
                hints.push_back({prompts::Hint::Hotkey, "Hotkey"});
        }

        // What was pressed for the row that waits. A click anywhere stops the waiting.
        void TakeHotkey()
        {
            const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right);
            if (clicked)
                hotkeyStopped = hotkeyRow;
            if (!hotkeyRow)
                return;
            if (clicked)
            {
                WaitForHotkey(nullptr);
                return;
            }
            const auto again = [](const char* why) {
                toast::Warn(hotkeyRow->Label(), why);
                WaitForHotkey(hotkeyRow);
            };
            if (input::keyboard::TakeAltTried())
            {
                again("Alt can't be part of a hotkey, use Ctrl or Shift");
                return;
            }
            const input::Combo combo = input::TakeCapturedCombo();
            if (!combo.key)
            {
                if (HotkeyPrompt().size() > 1)
                    hotkeyUntil = GetTickCount64() + HotkeyWaitMs;
                else if (GetTickCount64() >= hotkeyUntil)
                    WaitForHotkey(nullptr);
                return;
            }
            const bool alone = !combo.ctrl && !combo.shift;
            if (alone && (combo.key == VK_BACK || combo.key == VK_DELETE))
                hotkeys::Clear(*hotkeyRow);
            else if (combo.key != VK_ESCAPE && !hotkeys::Bind(*hotkeyRow, combo))
            {
                if (alone && combo.key == input::ToggleKey())
                    again((input::NameOfKey(combo.key) + " opens the menu. Add Ctrl or Shift, or try another").c_str());
                else
                    again("That key can't be a hotkey, try another");
                return;
            }
            WaitForHotkey(nullptr);
        }

        // The row's keycaps follow its name for as long as this lives. A click on them asks for a new key.
        struct KeysScope
        {
            explicit KeysScope(const Feature* of) : row(of)
            {
                RowKeysBegin(hotkeys::KeysOf(*row), hotkeys::Allowed(*row),
                    row == hotkeyRow ? HotkeyPrompt() : std::vector<std::string>());
            }
            ~KeysScope()
            {
                if (RowKeysEnd() && row != hotkeyStopped)
                    WaitForHotkey(row);
            }
            KeysScope(const KeysScope&) = delete;
            KeysScope& operator=(const KeysScope&) = delete;

            const Feature* row;
        };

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

        bool Matches(const Feature* row, std::string_view query)
        {
            return panels::Matches(row->Label(), query) || panels::Matches(row->Help(), query) || hotkeys::Matches(*row, query);
        }

        // Whether the search finds one of the row's own options, like a build inside Fit a Build. The row then shows
        // and opens.
        bool OptionMatches(const Feature* row, std::string_view query)
        {
            return !query.empty() && std::any_of(row->options.begin(), row->options.end(), [query](const Feature* option) {
                return !(option->hidden && option->hidden()) && Matches(option, query);
            });
        }

        // Takes up what another thread handed the row, like a choice's list, as the pad does for every row it lists.
        bool Visible(Feature* row, std::string_view query)
        {
            row->Sync();
            if (row->hidden && row->hidden())
                return false;
            return query.empty() || Matches(row, query) || OptionMatches(row, query);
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

        // A right click on the last item, and not on the gap a row leaves under itself.
        bool RowRightClicked()
        {
            const float gap = std::max(SettingRowGap() - ImGui::GetStyle().ItemSpacing.y, 0.0f);
            return ImGui::IsMouseClicked(ImGuiMouseButton_Right) && RowHovered(false) &&
                   ImGui::GetMousePos().y < ImGui::GetItemRectMax().y - gap;
        }

        // Whether a reset would change the row. A text row only has one to go back to when it can be empty.
        bool OffDefault(const Feature* row)
        {
            if (const auto field = dynamic_cast<const xt::TextField*>(row))
                return field->blank && !field->ValueText().empty();
            return !row->IsDefault();
        }

        // Del on the ringed row, a right click and the arrow after a row's name all come here, by the pad's rule for
        // its reset.
        void ResetRow(Feature* row)
        {
            if (!OffDefault(row))
                return;
            if (const auto field = dynamic_cast<xt::TextField*>(row))
                field->Set({});
            else
                row->Reset();
        }

        // Whether a right click resets the row. A switch is one click from its default already.
        bool RightClickResets(const Feature* row)
        {
            return dynamic_cast<const xt::Slider*>(row) || dynamic_cast<const xt::Choice*>(row) ||
                   dynamic_cast<const xt::TextField*>(row);
        }

        // For the pointer on a row's keycaps, which do the same on every row, locked or not.
        bool SayKeys()
        {
            if (RowPartPointed() != RowPart::Keys)
                return false;
            legend::Say({{prompts::Hint::LeftClick, "Set hotkey"}});
            return true;
        }

        // What the mouse does on the row drawn last, for the title bar. `open` is for a row with something under it.
        void SayRow(const Feature* row, bool open)
        {
            using prompts::Hint;
            const RowPart part = RowPartPointed();
            if (SayKeys())
                return;
            const char* click = "Pick";
            if (part == RowPart::Reset)
                click = "Reset";
            else if (part == RowPart::Action)
                click = "Run";
            else if (part == RowPart::Value)
                click = "Type a value";
            else if (part == RowPart::Caret)
                click = open ? "Hide options" : "Show options";
            else if (const auto toggle = dynamic_cast<const xt::Toggle*>(row))
                click = toggle->On() ? "Turn off" : "Turn on";
            else if (dynamic_cast<const xt::Slider*>(row))
                click = "Drag";
            else if (dynamic_cast<const xt::TextField*>(row))
                click = "Type";
            else if (Opens(row))
                click = open ? "Close" : "Open";
            std::vector<prompts::Prompt> hints = {{Hint::LeftClick, click}};
            if (part != RowPart::Reset && RightClickResets(row) && OffDefault(row))
                hints.push_back({Hint::RightClick, "Reset"});
            SayHotkey(row, hints);
            legend::Say(std::move(hints));
        }

        // A locked row keeps its label readable, shows why under it, dims only its control and drops its changes.
        // `draw` says whether the row showed its help itself. The row cuts the reason to one line, and some rows show
        // no help, so resting the pointer anywhere on the row shows it whole.
        // `open` says whether what's under the row shows.
        template <class Draw>
        void Locked(Feature* row, Draw&& draw, const bool* open = nullptr)
        {
            const std::string reason = row->Blocked();
            ImGui::BeginGroup();
            bool helpShown = false;
            {
                const KeysScope keys(row);
                if (reason.empty())
                    helpShown = draw(true);
                else
                {
                    RowLockBegin(reason.c_str());
                    draw(false);
                    RowLockEnd();
                }
            }
            const bool focused = RowFocused();
            ImGui::EndGroup();
            if (reason.empty() && ((focused && focus::ResetPressed()) || (RightClickResets(row) && RowRightClicked())))
                ResetRow(row);
            if ((reason.empty() || Opens(row)) && RowHovered(false))
                SayRow(row, open && *open);
            else if (RowHovered(false) && hotkeys::Allowed(*row) && !SayKeys())
                legend::Say({{prompts::Hint::Hotkey, "Hotkey"}});
            OfferHotkey(row, focus::Shown() ? focused : RowHovered(false));
            const std::string tip = !reason.empty() ? reason : helpShown ? std::string() : row->Help();
            // The keycaps do something else than the row, and the title bar says what.
            if (!tip.empty() && RowHovered(true) && RowPartPointed() != RowPart::Keys)
                Tooltip(tip.c_str());
            // The ring has no pointer to rest, so it reads out what the row had no room for.
            else if (!tip.empty() && focused && (reason.empty() || RowLockCut()))
                TooltipAt(tip.c_str(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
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

        // Whether the row's label sits in the column a list's pictures share. A button holds its picture itself and a
        // text field's label sits over its box, so those only make room for their own.
        bool InColumn(const Feature* row)
        {
            return !dynamic_cast<const xt::Button*>(row) && !dynamic_cast<const xt::TextField*>(row);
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

        void DrawRow(Feature* row, std::string_view query, bool pictures = false, bool alone = false);
        // Without `tip` its help and its lock don't show on hover, for a place that says them itself.
        bool DrawButton(xt::Button* button, float width, bool showValue = true, bool tip = true);

        // The rows on one plate, for values that are only read.
        void DrawReadouts(const std::vector<const Feature*>& rows, bool pictures)
        {
            struct Words
            {
                std::string value;
                std::string under;
            };
            std::vector<Words> words;
            words.reserve(rows.size());
            std::vector<ReadoutLine> lines;
            for (const Feature* row : rows)
            {
                // Why it can't be read takes the help's line.
                const std::string reason = row->Blocked();
                const Words& at = words.emplace_back(row->ValueText(), reason.empty() ? row->Help() : reason);
                // A row with no name of its own is named by its help.
                const bool named = !row->Label().empty();
                lines.push_back({named ? row->Label().c_str() : at.under.c_str(), at.value.empty() ? "--" : at.value.c_str(),
                    named ? at.under.c_str() : nullptr, look::IconOf(*row)});
            }
            ReadoutPlate(lines.data(), static_cast<int>(lines.size()), pictures);
        }

        // Whether the row can share its line. One that opens something keeps the whole line for what it opens.
        bool SharesLine(const Feature* row)
        {
            return !Opens(row) && !look::HasOptions(row);
        }

        // Rows two to a line, each half as tall as the taller of the two. A last odd one keeps its half, so the
        // controls stay in their columns, and one by itself takes the line.
        void DrawTwoUp(const std::vector<Feature*>& rows, std::string_view query, bool pictures)
        {
            const float gap = T().space.md;
            const float full = ImGui::GetContentRegionAvail().x;
            const float half = rows.size() > 1 ? std::floor((full - gap) * 0.5f) : full;
            const auto draw = [&](Feature* row, const Feature* beside) {
                ImGui::BeginGroup();
                PushColumnWidth(half);
                if (beside)
                    RowPaired(rowHeights[beside]);
                DrawRow(row, query, pictures);
                rowHeights[row] = RowNaturalHeight();
                PopColumnWidth();
                ImGui::EndGroup();
            };
            for (size_t i = 0; i < rows.size(); i += 2)
            {
                const bool pair = i + 1 < rows.size();
                draw(rows[i], pair ? rows[i + 1] : nullptr);
                if (pair)
                {
                    ImGui::SameLine(0.0f, gap);
                    draw(rows[i + 1], rows[i]);
                }
                // The row noted its gap inside the group.
                NoteTrailingGap(T().space.md);
            }
        }

        // The room a button needs to show its name whole, with the pencil for its options.
        float ButtonRoom(const xt::Button* button)
        {
            const float pencil = look::HasOptions(button) ? ControlHeight() + T().space.xs : 0.0f;
            return ButtonWidth(button->Label().c_str(), ButtonStyle::Subtle, !look::IconOf(*button).Empty()) + pencil +
                   RowKeysRoom(hotkeys::KeysOf(*button));
        }

        // Buttons two to a line when both names fit their half, like in a card, and one to a line when not, like in a
        // browser's narrow pane. A last odd one takes the whole line. True when one ran.
        bool DrawButtons(const std::vector<xt::Button*>& buttons)
        {
            if (buttons.empty())
                return false;
            const float gap = T().space.sm;
            const float full = ImGui::GetContentRegionAvail().x;
            const float half = std::floor((full - gap) * 0.5f);
            bool ran = false;
            for (size_t i = 0; i < buttons.size();)
            {
                // Lines of buttons as far apart as the two in a line.
                if (i > 0)
                    Spacer(gap - ImGui::GetStyle().ItemSpacing.y * 2.0f);
                const auto shares = [&](size_t at) {
                    return at < buttons.size() && buttons[at]->link.empty() && ButtonRoom(buttons[at]) <= half;
                };
                const bool pair = shares(i) && shares(i + 1);
                ran = DrawButton(buttons[i], pair ? half : full) || ran;
                if (pair)
                {
                    ImGui::SameLine(0.0f, gap);
                    ran = DrawButton(buttons[i + 1], half) || ran;
                }
                i += pair ? 2 : 1;
            }
            NoteTrailingGap(ImGui::GetStyle().ItemSpacing.y);
            return ran;
        }

        // Rows in the order the mod gave them. Buttons that follow each other share lines the way a card's actions do,
        // values to read share a plate, and with `twoUp` the rest go two to a line. `alone` says it's a card's only row.
        // True when a button ran.
        bool DrawRows(const std::vector<Feature*>& rows, std::string_view query = {}, bool alone = false)
        {
            const bool pictures = Pictured(rows);
            // A row leaves a row's gap under itself and a button only the line spacing, so this makes up the rest.
            const float rest = std::max(T().space.md - ImGui::GetStyle().ItemSpacing.y * 2.0f, 0.0f);
            // What's waiting for the rows after it. Only one of them holds anything at a time.
            std::vector<xt::Button*> buttons;
            std::vector<const Feature*> readouts;
            std::vector<Feature*> sharing;
            bool ran = false;
            const auto flush = [&] {
                if (!buttons.empty())
                {
                    ran = DrawButtons(buttons) || ran;
                    Spacer(rest);
                }
                if (!readouts.empty())
                    DrawReadouts(readouts, pictures);
                if (!sharing.empty())
                    DrawTwoUp(sharing, query, pictures);
                buttons.clear();
                readouts.clear();
                sharing.clear();
            };
            for (Feature* row : rows)
            {
                if (!Visible(row, query))
                    continue;
                const auto button = dynamic_cast<xt::Button*>(row);
                const bool reads = !button && dynamic_cast<const Readout*>(row) && !Opens(row);
                const bool shares = !button && !reads && twoUp && !inDialog && SharesLine(row);
                if ((!button && !buttons.empty()) || (!reads && !readouts.empty()) || (!shares && !sharing.empty()))
                    flush();
                if (button)
                    buttons.push_back(button);
                else if (reads)
                    readouts.push_back(row);
                else if (shares)
                    sharing.push_back(row);
                else
                    DrawRow(row, query, pictures, alone);
            }
            flush();
            return ran;
        }

        // A row's options under it, for a row with nothing of its own to open them with.
        void DrawInline(Feature* row)
        {
            ImGui::Indent(T().space.md);
            DrawRows(row->options);
            ImGui::Unindent(T().space.md);
        }

        void DrawOptions(Feature* row, bool open)
        {
            if (!DisclosureBegin("##options", open, StableId(row->Id())))
                return;
            ImGui::Indent(T().space.lg);
            DrawRows(row->options);
            ImGui::Unindent(T().space.lg);
            DisclosureEnd();
            // What the row marks stays marked while the pointer is in its options, as a pad keeps it while they're open.
            if (row->onFocus && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
                ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()))
                row->onFocus();
        }

        // Draws the box a text field is typed in with `box`, which is true when the text changed, and hands on what's
        // typed.
        template <class Box>
        void TypeInto(xt::TextField* field, bool live, Box&& box)
        {
            const std::string current = field->ValueText();
            auto& text = typed.try_emplace(field, current).first->second;
            auto& before = seen.try_emplace(field, current).first->second;
            const bool edited = box(&text);
            const bool left = ImGui::IsItemDeactivatedAfterEdit();
            const bool active = ImGui::IsItemActive();
            // A search takes every key. Anything else is kept on Enter, or on leaving the box when it isn't in a dialog,
            // where Done and Cancel decide. So a count typed as 100 is never 1 on the way.
            const bool entered =
                left && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
            const bool keep = field->blank ? edited : inDialog ? entered : left;
            if (keep && live && text != current && (field->blank || !text.empty()))
                field->Set(text);
            // The box follows the game when the value moves and nothing is being typed.
            if (!active && current != before)
                text = current;
            before = current;
        }

        // What a row needs as a small cell, or 0 for one that keeps its full row, like a slider or a group.
        float CellRoom(const Feature* row)
        {
            if (const auto button = dynamic_cast<const xt::Button*>(row))
                return ButtonRoom(button);
            if (look::HasOptions(row))
                return 0.0f;
            if (dynamic_cast<const xt::Toggle*>(row))
                return SwitchCellWidth(row->Label().c_str()) + RowKeysRoom(hotkeys::KeysOf(*row));
            if (dynamic_cast<const xt::TextField*>(row))
                return TextCellWidth(row->Label().c_str(), row->ValueText().c_str());
            return 0.0f;
        }

        // How tall the rows that keep their full row were drawn last.
        std::unordered_map<const Feature*, float> fullHeights;

        struct CellLine
        {
            Feature* row = nullptr;
            // The one beside it, or null when it has the line to itself.
            Feature* beside = nullptr;
            float height = 0.0f;
        };

        // The rows in the order the mod gave them, two to a line when both fit their half.
        std::vector<CellLine> CellLines(const std::vector<Feature*>& rows, float half)
        {
            std::vector<CellLine> lines;
            float before = 0.0f;
            for (Feature* row : rows)
            {
                if (!Visible(row, {}))
                    continue;
                const float room = CellRoom(row);
                const bool fits = room > 0.0f && room <= half;
                if (fits && before > 0.0f && before <= half && !lines.back().beside)
                {
                    lines.back().beside = row;
                    continue;
                }
                const auto drawn = fullHeights.find(row);
                lines.push_back({row, nullptr, room > 0.0f ? ControlHeight() : drawn != fullHeights.end() ? drawn->second : Px(62.0f)});
                before = room;
            }
            return lines;
        }

        float HalfCell(float width)
        {
            return std::floor((width - T().space.sm) * 0.5f);
        }

        float CellsHeight(const std::vector<Feature*>& rows, float width)
        {
            float height = 0.0f;
            for (const CellLine& line : CellLines(rows, HalfCell(width)))
                height += (height > 0.0f ? T().space.sm : 0.0f) + line.height;
            return height;
        }

        // One row as a cell. True when the pointer or the ring is on it.
        bool DrawCell(Feature* row, ImVec2 min, ImVec2 max)
        {
            ImGui::SetCursorScreenPos(min);
            const float width = max.x - min.x;
            if (const auto button = dynamic_cast<xt::Button*>(row))
            {
                DrawButton(button, width, true, false);
                return RowPointed(min, max);
            }
            const panels::IdScope scope(row->Id());
            const bool live = row->Blocked().empty();
            const int first = live ? 0 : DimBegin();
            if (const auto toggle = dynamic_cast<xt::Toggle*>(row))
            {
                bool on = toggle->On();
                const KeysScope keys(row);
                if (SwitchCell(row->Label().c_str(), &on, width) && live)
                    toggle->Step(on ? 1 : -1);
            }
            else if (const auto field = dynamic_cast<xt::TextField*>(row))
                TypeInto(field, live, [&](std::string* text) { return TextCell(row->Label().c_str(), text, width); });
            const bool pointed = RowPointed(min, max);
            if (!live)
                DimEnd(first, 0.45f);
            else if ((RowFocused() && focus::ResetPressed()) ||
                     (pointed && RightClickResets(row) && ImGui::IsMouseClicked(ImGuiMouseButton_Right) &&
                         !ImGui::IsAnyItemActive()))
                ResetRow(row);
            if (live && pointed)
                SayRow(row, false);
            OfferHotkey(row, pointed);
            if (row->onFocus && pointed)
                row->onFocus();
            return pointed;
        }

        // A browser entry's own rows. Returns the one the pointer or the ring is on, for the pane to say what it does.
        Pointed DrawCells(const std::vector<Feature*>& rows, float width)
        {
            const Theme& t = T();
            const float half = HalfCell(width);
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            Pointed pointed;
            float y = origin.y;
            const auto cell = [&](Feature* row, float left, float wide) {
                const ImVec2 min(left, y);
                const ImVec2 max(left + wide, y + ControlHeight());
                if (DrawCell(row, min, max))
                    pointed = {row, min, max};
            };
            for (const CellLine& line : CellLines(rows, half))
            {
                if (CellRoom(line.row) > 0.0f)
                {
                    cell(line.row, origin.x, line.beside ? half : width);
                    if (line.beside)
                        cell(line.beside, origin.x + width - half, half);
                }
                else
                {
                    ImGui::SetCursorScreenPos(ImVec2(origin.x, y));
                    ImGui::BeginGroup();
                    PushColumnWidth(width);
                    DrawRow(line.row, {});
                    PopColumnWidth();
                    ImGui::EndGroup();
                    // The gap the row leaves under itself isn't part of it.
                    fullHeights[line.row] = ImGui::GetItemRectSize().y;
                }
                y += line.height + t.space.sm;
            }
            return pointed;
        }

        // `pictures` says a row beside this one has a picture, so this one keeps the room for it. `alone` says it's the
        // only thing in its card.
        void DrawRow(Feature* row, std::string_view query, bool pictures, bool alone)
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
                // A search that found one of the options opens them, without changing what the player left open.
                const bool found = OptionMatches(row, query);
                bool open = hasOptions && (found || OpenStore().GetBool(key, false));
                Locked(row, [&](bool live) {
                    bool on = toggle->On();
                    RowLit(live && look::IsOn(row));
                    if (Toggle(label.c_str(), &on, help.empty() ? nullptr : help.c_str(), hasOptions ? &open : nullptr) &&
                        live)
                        toggle->Step(on ? 1 : -1);
                    // Space opens and shuts the options, since Enter is the switch.
                    if (hasOptions && RowFocused() && focus::OptionsPressed())
                        open = !open;
                    StepFocused(row, live);
                    return true;
                }, &open);
                if (hasOptions)
                {
                    if (!found)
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
                    RowLit(live && look::IsOn(row));
                    RowHelpBegin(help.c_str());
                    if (slider->parse)
                        SliderTyped(named.c_str(), &slider->parse);
                    const bool moved =
                        SliderFloat(label.c_str(), &value, slider->Min(), slider->Max(), format.c_str(), nullptr,
                            slider->Live() ? nullptr : &initial, slider->StepSize()) &&
                        live;
                    const bool helpShown = RowHelpEnd();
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
                    return helpShown;
                });
                if (look::HasOptions(row))
                    DrawInline(row);
                return;
            }

            if (const auto choice = dynamic_cast<xt::Choice*>(row))
            {
                Locked(row, [&](bool live) {
                    int index = choice->Index();
                    // A list that hasn't come in yet still shows its row, as on a pad.
                    static const std::vector<std::string> none = {"--"};
                    const bool listed = !choice->Options().empty();
                    const auto& options = listed ? choice->Options() : none;
                    std::vector<const char*> names;
                    for (const auto& option : options)
                        names.push_back(option.c_str());
                    const int count = static_cast<int>(names.size());
                    // A choice that runs ends its row with the button that runs it. Enter on the row presses it, and
                    // picking alone never runs, the same as on a pad.
                    if (choice->run)
                    {
                        const float since = choice->SincePressed();
                        // Not at once, or a job that ends in a frame would flicker.
                        RowActionBegin(IconRef(Icon::Play), "Run", since, since < 1.0f && choice->FlashFailed(),
                            choice->Working() && since > 0.15f);
                    }
                    // Two to four short options are a segmented control when the row can show them whole, and so are
                    // five or six of a few letters, like 1 to 5. Anything else is a dropdown.
                    size_t longest = 0;
                    for (const auto& option : options)
                        longest = std::max(longest, option.size());
                    const bool segmented = count >= 2 && (count <= 4 ? longest <= 14 : count <= 6 && longest <= 3) &&
                                           SegmentedFits(names.data(), count);
                    bool changed = false;
                    bool helpShown = true;
                    RowLit(live && look::IsOn(row));
                    RowResetBegin(live && OffDefault(row));
                    if (segmented)
                        changed = Segmented(label.c_str(), &index, names.data(), count, help.empty() ? nullptr : help.c_str());
                    else
                    {
                        RowHelpBegin(help.c_str());
                        changed = Dropdown(label.c_str(), &index, names.data(), count);
                        helpShown = RowHelpEnd();
                    }
                    const bool ran = choice->run && RowActionEnd();
                    if (RowResetEnd() && live)
                        ResetRow(row);
                    if (changed && live && listed)
                        choice->Pick(index);
                    StepFocused(row, live && listed);
                    if (ran && live && listed)
                        choice->Press();
                    return helpShown;
                });
                if (look::HasOptions(row))
                    DrawInline(row);
                return;
            }

            if (const auto field = dynamic_cast<xt::TextField*>(row))
            {
                Locked(row, [&](bool live) {
                    RowHelpBegin(help.c_str());
                    RowResetBegin(live && OffDefault(row));
                    TypeInto(field, live, [&](std::string* text) { return TextField(label.c_str(), text, "", false, {}, live); });
                    if (RowResetEnd() && live)
                        ResetRow(row);
                    return RowHelpEnd();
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

            // A row that only opens its options: what it is, what it holds now, and a caret. Shut until asked for,
            // since a list of parts would otherwise be every part's every option. One that has its card to itself
            // starts open. A locked one still opens, so the reasons inside can be read.
            if (Opens(row))
            {
                const ImGuiID key = StableId(row->Id());
                const bool found = OptionMatches(row, query);
                bool open = found || OpenStore().GetBool(key, alone);
                const std::string value = row->ValueText();
                Locked(row, [&](bool) {
                    DisclosureRow(label.c_str(), &open, help.empty() ? nullptr : help.c_str(), value.c_str());
                    return true;
                }, &open);
                if (!found)
                    OpenStore().SetBool(key, open);
                DrawOptions(row, open);
                return;
            }

            if (dynamic_cast<xt::Readout*>(row))
                DrawReadouts({row}, pictures);
        }

        // A button's own options, like Rename and Clear on a saved spot, in a dialog of their own. A button in it runs
        // and closes it, the way the pad's options list does.
        void DrawOptions(xt::Button* button, const char* id)
        {
            if (!ModalBegin(id, button->Label().c_str(), IconRef(Icon::Pencil)))
                return;
            inDialog = true;
            const bool ran = DrawRows(button->options);
            inDialog = false;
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
        bool DrawButton(xt::Button* button, float width, bool showValue, bool tip)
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
            // A job that ends later spins on the button. Not at once, or one that ends in a frame would flicker.
            if (button->Working() && button->SincePressed() > 0.15f)
                ButtonBusy();
            const bool linked = !button->link.empty();
            const auto draw = [&] {
                const KeysScope keys(button);
                return linked ? LinkButton(button->Label().c_str(), button->Help().c_str(), IconRef(look::Glyph(button->link)))
                              : Button(button->Label().c_str(), style, ImVec2(width - pencil - gap, 0.0f),
                                    look::IconOf(*button), value.c_str());
            };
            const bool pressed = draw();
            // A press shows on the button at once, and again when its result lands.
            if (const float since = button->SincePressed(); since < 1.0f)
                PressPulse(since, button->FlashFailed());
            const bool rightClicked = hasOptions && ImGui::IsItemClicked(ImGuiMouseButton_Right);
            // The keyboard ring counts as the pointer does, for what the button marks and for its help.
            const bool ringed = RowFocused();
            const bool hovered = ImGui::IsItemHovered();
            bool about = hovered || ringed;
            if (hovered && !SayKeys())
            {
                std::vector<prompts::Prompt> hints;
                if (reason.empty())
                    hints.push_back({prompts::Hint::LeftClick, linked ? "Open" : "Run"});
                if (hasOptions)
                    hints.push_back({prompts::Hint::RightClick, "Options"});
                SayHotkey(button, hints);
                legend::Say(std::move(hints));
            }
            OfferHotkey(button, focus::Shown() ? ringed : hovered);
            if (!reason.empty())
                DimEnd(first, 0.45f);
            else if (ringed && focus::ResetPressed())
                ResetRow(button);
            const std::string& help = reason.empty() ? button->Help() : reason;
            // A link has its help on it.
            if (tip && !(linked && reason.empty()))
            {
                if (RowPartPointed() != RowPart::Keys)
                    HelpTip(help);
                if (ringed && !help.empty())
                    TooltipAt(help.c_str(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
            }
            if (hasOptions)
            {
                const std::string optionsId = "##options" + button->Id();
                ImGui::SameLine(0.0f, gap);
                if (IconButton("##edit", IconRef(Icon::Pencil), "Edit", pencil) || rightClicked ||
                    (ringed && focus::OptionsPressed()))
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

        // A search for a card's own name shows the whole card.
        bool HeadingMatches(const catalog::Section& section, std::string_view query)
        {
            return !query.empty() && panels::Matches(section.heading, query);
        }

        // The first card of the About page: the mod's mark and title with its version and maker under them.
        void DrawHero(const catalog::Section& section)
        {
            const Theme& t = T();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float chip = Px(56.0f);
            const float x = at.x + chip + t.space.lg;
            const float cy = at.y + chip * 0.5f;
            const float room = ImGui::GetContentRegionAvail().x - chip - t.space.lg;
            DrawBrandChip(dl, ImVec2(at.x + chip * 0.5f, cy), chip);
            brand::DrawTitle(dl, ImVec2(x, cy - Px(11.0f)), Px(26.0f), room);
            const std::string line = std::format("Version {}  \xC2\xB7  Made by {}", section.rows.front()->ValueText(),
                section.rows.back()->ValueText());
            DrawStringClipped(dl, t.type.small, ImVec2(x, TextTopForCentre(t.type.small, cy + Px(17.0f))), t.color.inkFaint,
                line.c_str(), room);
            ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, chip));
            NoteTrailingGap(ImGui::GetStyle().ItemSpacing.y);
        }

        void DrawCard(const catalog::Section& section, int index, float width, float fixedHeight, std::string_view query,
            const std::string& title)
        {
            if (HeadingMatches(section, query))
                query = {};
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

            const bool hero = !section.rows.empty() && section.rows.front()->Id() == "settings.about.version";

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
                    width += (width > 0 ? t.space.md : 0.0f) + glyph + t.space.xs +
                             MeasureText(t.type.small, value.c_str(), nullptr, TextWeight::Medium).x;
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
                    DrawString(dl, t.type.small, ImVec2(x, TextTopForCentre(t.type.small, cy, TextWeight::Medium)), t.color.inkMute,
                        value.c_str(), nullptr, TextWeight::Medium);
                    x += MeasureText(t.type.small, value.c_str(), nullptr, TextWeight::Medium).x + t.space.md;
                }
                CardHeaderEnd();
            };
            const int on = static_cast<int>(std::count_if(rows.begin(), rows.end(), IsOn));
            // Its heading is the mod's name, which the title under it says already.
            const char* heading = title.empty() ? nullptr : hero && title == section.heading ? "About" : title.c_str();
            CardBegin(heading, look::IconOf(section), look::ToneOf(section), on, fixedHeight,
                CardHeader::Leading, stats);
            // Nothing to say yet takes no line.
            if (const std::string status = section.status ? section.status->ValueText() : std::string(); !status.empty())
                Faint(status.c_str());
            if (hero)
                DrawHero(section);
            else
                DrawRows(rows, query, rows.size() + buttons.size() == 1);

            if (!rows.empty() && !buttons.empty())
                Divider();
            DrawButtons(buttons);

            CardEnd();
            PopColumnWidth();
        }

        bool HasRows(const catalog::Section& section, std::string_view query)
        {
            if (HeadingMatches(section, query))
                query = {};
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
            const auto browserButton = [](xt::Button* button, float width, bool tip) {
                return DrawButton(button, width, false, tip);
            };
            // A browser's own controls sit beside its search, in the room the tabs leave.
            const float headRoom = stripW - t.space.md -
                                   (names.empty() ? 0.0f : TabStripWidth(names.data(), static_cast<int>(names.size())));
            const float headW = browser ? BrowserHeadWidth(*browser, headRoom) : 0.0f;
            if (browser)
                stripW -= headW + t.space.md;
            if (!names.empty())
            {
                ImGui::BeginGroup();
                PushColumnWidth(stripW);
                TabStrip("##tabs", &state.tab, names.data(), static_cast<int>(names.size()));
                PopColumnWidth();
                ImGui::EndGroup();
                ImGui::SameLine(0.0f, t.space.md);
            }
            if (headW > 0.0f)
            {
                // The strip may have just changed the tab. The room was measured for the old one, so it stays empty
                // for this frame.
                const bool same = browser == browserOf();
                ImGui::BeginGroup();
                if (same)
                    DrawBrowserHead(*browser, headRoom, browserButton);
                else
                    ImGui::Dummy(ImVec2(headW, ControlHeight()));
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
                const int holds = browser->CountIn(-1);
                const std::string hint = holds > 0 ? std::format("Search {} item{}", holds, holds == 1 ? "" : "s") : std::string("Search");
                const std::string found = std::format("{} of {}", browser->Shown().size(), browser->CountIn(-1));
                if (SearchField("##browse", &text, hint.c_str(), found.c_str()))
                    browser->search->Set(text);
            }
            else
                SearchField("##search", &state.search, "Search every page");
            PopColumnWidth();
            ImGui::EndGroup();
            Spacer(t.space.sm);

            if (browser)
            {
                const ImVec2 room = ImGui::GetContentRegionAvail();
                // The picked entry's name is right above its buttons, so they don't repeat it.
                DrawBrowser(*browser, ImVec2(room.x, std::max(Px(160.0f), room.y)), searchW, browserButton,
                    {&CellsHeight, &DrawCells});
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

                // A search covers every page, the same as the pad's, with this page's cards first. Each card then
                // says where it lives, the tab first, or the page when the tab's name would only repeat the card's.
                std::vector<const catalog::Section*> sections;
                std::vector<std::string> titles;
                const auto take = [&](const catalog::Page& from, const catalog::Tab& tab) {
                    const auto add = [&](const catalog::Section& section) {
                        if (!HasRows(section, query))
                            return;
                        sections.push_back(&section);
                        const bool repeats = from.tabs.size() < 2 || tab.name == section.heading;
                        titles.push_back(searching ? (repeats ? from.name : tab.name) + "  \xE2\x80\xBA  " + section.heading
                                                   : section.heading);
                    };
                    for (const auto& section : tab.sections)
                        add(section);
                    if (tab.more)
                        for (const auto& section : tab.more())
                            add(section);
                };
                if (!searching)
                {
                    if (tabCount > 0)
                        take(page, page.tabs[static_cast<size_t>(state.tab)]);
                }
                else
                {
                    for (const auto& tab : page.tabs)
                        take(page, tab);
                    for (const auto& other : catalog::Pages())
                        if (&other != &page)
                            for (const auto& tab : other.tabs)
                                take(other, tab);
                }

                // One card has the whole width, where a switch would end up far from its name.
                const bool lone = sections.size() == 1 && !single;
                std::vector<panels::CardCell> grid;
                grid.reserve(sections.size());
                for (size_t i = 0; i < sections.size(); ++i)
                {
                    const catalog::Section* section = sections[i];
                    const std::string* title = &titles[i];
                    const int index = static_cast<int>(i);
                    grid.emplace_back([section, title, index, lone, &query](float width, float fixedHeight) {
                        twoUp = lone;
                        DrawCard(*section, index, width, fixedHeight, query, *title);
                        twoUp = false;
                    });
                }
                // Stacked cards run their full height and the page scrolls, so there's one scrollbar and not two.
                panels::CardGrid(grid, columnW, gap, searching ? 9000 + pageIndex : pageIndex * 100 + state.tab,
                    single ? 0.0f : bodyH, 0.5f, single);

                if (sections.empty())
                {
                    if (searching)
                        EmptyState(icons::Search, "Nothing matches", "Try a shorter word, or clear the search");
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
            static const auto told = dynamic_cast<xt::Toggle*>(catalog::Find("settings.menu.hotkeytold"));
            if (!welcomed || welcomed->On())
            {
                // The welcome says it too, so this is for a player who had the mod before there were hotkeys or was
                // welcomed on a controller.
                if (told && !told->On())
                {
                    told->Step(1);
                    toast::Info("Hotkeys", "Point at a row and press B to give it a key");
                }
                return;
            }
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
            Spacer(t.space.xs);
            PromptLine(input::Device::Keyboard, prompts::Hint::Hotkey, "gives the row you point at a hotkey.");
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
                MutedWrapped("Auto follows what you used last, keyboard and mouse or a controller");
                Spacer(t.space.md);
            }

            const std::string key = state.capturing ? std::string("Press a key or mouse button") : Pretty(input::CursorKeyName());
            KeyValue("Look-around key", key.c_str());
            Spacer(t.space.xs);
            MutedWrapped(state.refused ? "That one can't be used. The open key and the left and right buttons are taken"
                                       : "With the menu open, press it to look around, and again to use the menu");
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
            if (told && !told->On())
                told->Step(1);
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

    bool HotkeyOffered()
    {
        return hotkeyOffered;
    }

    bool Frame(bool open)
    {
        ResetFrameStacks();
        ImGui::GetStyle().ItemSpacing = ImVec2(T().space.sm, T().space.xs);
        const float openT = Ease::OutCubic(Anim::To(ImGui::GetID("##shellopen"), open ? 1.0f : 0.0f, T().motion.base));
        hotkeyOffered = open && std::exchange(hotkeyOffering, false);
        if (!open)
        {
            if (hotkeyRow)
                WaitForHotkey(nullptr);
            return false;
        }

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
        TakeHotkey();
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
        const std::string version = mod::Version();
        flags.caption = version.c_str();
        if (!PanelBegin(title.c_str(), &keep, flags))
        {
            if (!keep)
                input::Close();
            return true;
        }
        // The whole window, not only the part under its title bar that's current here.
        const ImRect window = ImGui::GetCurrentWindow()->RootWindow->Rect();
        Notify::Anchor(window.Min, window.Max);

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
        // The title bar is the panel's own, above the child the page is drawn in.
        if (const ImGuiWindow* panel = ImGui::GetCurrentWindow()->ParentWindow)
        {
            if (Titlebar().hovered)
                legend::Say({{prompts::Hint::LeftClick, "Move the window"}, {prompts::Hint::Open, "Menu"}});
            if (hotkeyRow)
            {
                std::vector<prompts::Prompt> hints = {{prompts::Hint::Escape, "Cancel"}};
                if (!hotkeys::KeysOf(*hotkeyRow).empty())
                    hints.insert(hints.begin(), {prompts::Hint::Back, "Clear"});
                legend::Say(std::move(hints), true);
            }
            // Clear of the close button on the right and of the title on the left.
            const float right = panel->Pos.x + panel->Size.x - T().space.md - Px(32.0f) - T().space.lg;
            ImDrawList* dl = panel->DrawList;
            dl->PushClipRect(panel->Pos, ImVec2(panel->Pos.x + panel->Size.x, panel->Pos.y + TitlebarHeight()));
            legend::Draw(dl, right, panel->Pos.y + TitlebarHeight() * 0.5f,
                std::min(panel->Size.x * 0.5f, right - Titlebar().titleEnd - T().space.lg));
            dl->PopClipRect();
        }

        focus::Draw();
        PanelEnd();
        if (!keep)
            input::Close();
        return true;
    }
}
