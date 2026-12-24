#include "xt/novus/browse.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numeric>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "xt/novus/anim.h"
#include "xt/novus/color.h"
#include "xt/novus/focus.h"
#include "xt/novus/icons.h"
#include "xt/novus/legend.h"
#include "xt/novus/look.h"
#include "xt/novus/panels/common.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"
#include "xt/ui/gameart.h"
#include "xt/ui/thumbs.h"

namespace xt::novus
{
    namespace
    {
        // In reference pixels.
        constexpr float CellWidth = 116.0f;
        constexpr float CellArt = 72.0f;
        constexpr float RowHeight = 44.0f;
        constexpr float RowArt = 32.0f;
        constexpr float DetailLeast = 264.0f;
        // The picture's stage, from as tall as it gets to where it goes and the picture sits beside the name.
        constexpr float DetailStage = 144.0f;
        constexpr float DetailStageLeast = 72.0f;
        constexpr float DetailTile = 88.0f;
        constexpr float DetailArt = 48.0f;
        constexpr float DetailArtMost = 72.0f;
        constexpr float StripHeight = 44.0f;
        constexpr float ColumnWidth = 84.0f;
        constexpr float HeadHeight = 24.0f;
        constexpr float HeadLeast = 56.0f;
        // The grid and list switch.
        constexpr float ViewSwitch = 70.0f;
        // What a list row keeps for the name and for the detail before it shows a number.
        constexpr float NameRoom = 172.0f;
        constexpr float TagRoom = 96.0f;
        constexpr size_t CellLines = 4;
        constexpr size_t TitleLines = 3;
        // A name's line height over its type size.
        constexpr float NameLeading = 1.32f;
        constexpr float AboutLeading = 1.45f;
        // The lane OverlayScrollbar answers to.
        constexpr float ScrollLane = 14.0f;
        // A locked entry's art and a locked control dim to this.
        constexpr float LockedAlpha = 0.45f;
        constexpr float ExtrasMenuMin = 168.0f;
        // A game picture is wide, so a browser with any gets art slots this much wider than tall.
        constexpr float RowArtWide = 1.75f;
        constexpr float CellArtWide = 1.4f;
        constexpr const char* ExtrasPopup = "##extraslist";
        constexpr const char* EntryId = "##entry";

        const browse::Category* CategoryOf(const Browser& browser, int index)
        {
            return index >= 0 && index < static_cast<int>(browser.categories.size())
                       ? &browser.categories[static_cast<size_t>(index)]
                       : nullptr;
        }

        Tile ToneOf(const browse::Category* category)
        {
            return category ? look::ToneNamed(category->tone, category->name) : Tile::Blue;
        }

        // By the entry's key, so a press or the focus ring stays on it when the list comes in again in another order.
        int IdOf(const browse::Entry& entry)
        {
            // Hashed, since a mod may pack two numbers into the halves of a key and a plain fold makes those collide.
            return static_cast<int>(ImHashData(&entry.key, sizeof(entry.key)));
        }

        // The entry's own tone when it has one, or else its category's.
        Tile ToneOf(const Browser& browser, const browse::Entry& entry)
        {
            return entry.tone.empty() ? ToneOf(CategoryOf(browser, entry.category)) : look::ToneNamed(entry.tone, entry.name);
        }

        bool Textured(const Browser& browser)
        {
            return std::any_of(browser.Entries().begin(), browser.Entries().end(),
                [](const browse::Entry& entry) { return entry.texture != nullptr; });
        }

        const std::string& SymbolOf(const Browser& browser, const browse::Entry& entry)
        {
            const browse::Category* category = CategoryOf(browser, entry.category);
            return !entry.symbol.empty() ? entry.symbol : category ? category->symbol : entry.symbol;
        }

        // The entry's art, or its category's glyph on a tone tile until the art lands or when there is none.
        void DrawArt(Browser& browser, const browse::Entry& entry, ImVec2 min, ImVec2 max, ImDrawList* dl, float lift,
            float alpha)
        {
            if (ui::thumbs::Draw(browser, entry.key, min, max, Col::White(alpha), dl))
                return;
            // A quiet pulsing tile while the art is read, so it doesn't flash the stand-in first.
            if (ui::thumbs::Loading(browser, entry.key))
            {
                dl->AddRectFilled(min, max, Col::White((0.04f + 0.03f * Anim::Pulse(1.2f)) * alpha), T().radius.md);
                return;
            }
            const int first = DimBegin();
            DrawIconTile(dl, min, max, ToneOf(browser, entry), IconRef(look::Glyph(SymbolOf(browser, entry))), T().radius.md,
                lift);
            if (alpha < 1.0f)
                DimEnd(first, alpha);
        }

        // The game's own picture in a wide slot. It sits on no tile of its own, so `plate` puts a quiet one in the
        // entry's tone behind it. Until the picture is there the glyph stands in on the same plate, so a list doesn't
        // flash loud tiles while the game loads its pictures.
        void DrawGameArt(Browser& browser, const browse::Entry& entry, ImVec2 min, ImVec2 max, ImDrawList* dl, float lift,
            float alpha, bool plate)
        {
            const Theme& t = T();
            const ThemeTile& hue = Tone(ToneOf(browser, entry));
            const int first = DimBegin();
            if (plate)
                dl->AddRectFilled(min, max, hue.soft, t.radius.md);
            if (alpha < 1.0f)
                DimEnd(first, alpha);
            const float pad = plate ? std::round((max.y - min.y) * 0.12f) : 0.0f;
            const ImVec2 inMin(min.x + pad, min.y + pad);
            const ImVec2 inMax(max.x - pad, max.y - pad);
            // A shape takes the whole tint. A coloured picture only takes its alpha.
            if (ui::gameart::Draw(entry.texture, inMin, inMax, Col::Alpha(entry.tone.empty() ? t.color.ink : hue.text, alpha), dl))
                return;
            const float side = inMax.y - inMin.y;
            const ImVec2 squareMin(std::round((min.x + max.x - side) * 0.5f), inMin.y);
            const ImVec2 squareMax(squareMin.x + side, inMax.y);
            if (ui::thumbs::Draw(browser, entry.key, squareMin, squareMax, Col::White(alpha), dl) ||
                ui::thumbs::Loading(browser, entry.key))
                return;
            DrawIconRef(dl, IconRef(look::Glyph(SymbolOf(browser, entry))), ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f),
                side * (0.84f + 0.06f * lift), Col::Alpha(hue.text, alpha), 1.2f);
        }

        // The name broken at spaces into as few lines as fit the width, evened out so the last isn't a stray word. Past
        // `most` lines the rest stays on the last one, for the draw to cut short.
        std::vector<std::string_view> Wrapped(std::string_view name, float size, TextWeight weight, float width, size_t most)
        {
            const auto measure = [&](std::string_view text) {
                return MeasureText(size, text.data(), text.data() + text.size(), weight).x;
            };
            if (name.find(' ') == std::string_view::npos || measure(name) <= width)
                return {name};

            struct Word
            {
                size_t from = 0;
                size_t to = 0;
                float width = 0.0f;
            };
            std::vector<Word> words;
            for (size_t at = name.find_first_not_of(' '); at != std::string_view::npos;)
            {
                const size_t to = std::min(name.find(' ', at), name.size());
                words.push_back({at, to, measure(name.substr(at, to - at))});
                at = name.find_first_not_of(' ', to);
            }
            const float space = measure(" ");
            float longest = 0.0f;
            const auto fill = [&](float limit) {
                std::vector<std::string_view> lines;
                longest = 0.0f;
                for (size_t i = 0; i < words.size();)
                {
                    float used = words[i].width;
                    size_t last = i;
                    while (last + 1 < words.size() &&
                           (lines.size() + 1 == most || used + space + words[last + 1].width <= limit))
                        used += space + words[++last].width;
                    lines.push_back(name.substr(words[i].from, words[last].to - words[i].from));
                    longest = std::max(longest, used);
                    i = last + 1;
                }
                return lines;
            };
            std::vector<std::string_view> lines = fill(width);
            // Narrower for as long as it takes no more lines and no line grows.
            while (longest <= width)
            {
                const float before = longest;
                std::vector<std::string_view> tighter = fill(before - 0.5f);
                if (tighter.size() > lines.size() || longest >= before)
                    break;
                lines = std::move(tighter);
            }
            return lines;
        }

        // Every line on its own middle, so the space over the first matches the space under the last.
        void DrawLines(ImDrawList* dl, const std::vector<std::string_view>& lines, float size, TextWeight weight, ImVec2 top,
            float width, bool centred, ImU32 col)
        {
            const float lineH = size * NameLeading;
            for (size_t i = 0; i < lines.size(); ++i)
            {
                const std::string text(lines[i]);
                const float used = std::min(MeasureText(size, text.c_str(), nullptr, weight).x, width);
                DrawStringClipped(dl, size,
                    ImVec2(centred ? top.x + (width - used) * 0.5f : top.x,
                        TextTopForCentre(size, top.y + lineH * (static_cast<float>(i) + 0.5f), weight)),
                    col, text.c_str(), width, weight);
            }
        }

        float CategoryChipHeight()
        {
            return T().type.micro + T().space.sm;
        }

        float CategoryChipWidth(const browse::Category& category, bool glyph)
        {
            const Theme& t = T();
            return MeasureText(t.type.micro, category.name.c_str(), nullptr, TextWeight::Semibold).x + t.space.sm * 2.0f +
                   (glyph ? t.type.micro + t.space.xs : 0.0f);
        }

        // The category in its own hue.
        void DrawCategoryChip(ImDrawList* dl, const browse::Category& category, bool glyph, ImVec2 min, float width)
        {
            const Theme& t = T();
            const ThemeTile& hue = Tone(ToneOf(&category));
            const ImVec2 max(min.x + width, min.y + CategoryChipHeight());
            const float midY = (min.y + max.y) * 0.5f;
            dl->AddRectFilled(min, max, hue.soft, t.radius.pill);
            float x = min.x + t.space.sm;
            if (glyph)
            {
                DrawIconRef(dl, IconRef(look::Glyph(category.symbol)), ImVec2(x + t.type.micro * 0.5f, midY), t.type.micro,
                    hue.text, 1.2f);
                x += t.type.micro + t.space.xs;
            }
            DrawStringClipped(dl, t.type.micro, ImVec2(x, TextTopForCentre(t.type.micro, midY, TextWeight::Semibold)),
                hue.text, category.name.c_str(), max.x - t.space.sm - x, TextWeight::Semibold);
        }

        // The resting, hover and selected look every cell, row and chip shares. Returns how far the hover has eased.
        float DrawState(ImDrawList* dl, ImGuiID id, ImVec2 min, ImVec2 max, bool hovered, bool selected, float radius)
        {
            const Theme& t = T();
            const float hoverT = Anim::To(SubId(id, 0), hovered ? 1.0f : 0.0f, t.motion.fast);
            const float selT = Anim::To(SubId(id, 1), selected ? 1.0f : 0.0f, t.motion.fast);
            dl->AddRectFilled(min, max, Col::Mix(Col::White(0.035f + hoverT * 0.03f), t.color.accentWash, selT), radius);
            dl->AddRect(min, max, Col::Mix(Col::Mix(t.color.strokeSoft, Col::White(0.14f), hoverT), t.color.accent, selT),
                radius, 0, 1.0f);
            return hoverT;
        }

        struct Pressed
        {
            bool clicked = false;
            bool twice = false;
            bool hovered = false;
            // Enter on the focus ring.
            bool keyed = false;
            bool focused = false;
            ImGuiID id = 0;
        };

        // What the mouse does on an entry.
        void SayEntry(const Browser& browser, const Pressed& hit, bool marked)
        {
            if (!hit.hovered)
                return;
            using prompts::Hint;
            if (browser.Selecting())
            {
                std::vector<prompts::Prompt> marking = {{Hint::LeftClick, marked ? "Deselect" : "Select"}};
                if (ImGui::GetScrollMaxY() > 0.0f)
                    marking.push_back({Hint::Wheel, "Scroll"});
                legend::Say(std::move(marking));
                return;
            }
            std::vector<prompts::Prompt> hints = {{Hint::LeftClick, "Pick"}};
            // With nothing picked the action is locked, but a double click picks first.
            if (browser.run && (browser.SelectedEntry() ? browser.run->Blocked() : browser.Blocked()).empty())
                hints.push_back({Hint::DoubleClick, browser.run->Label()});
            if (ImGui::GetScrollMaxY() > 0.0f)
                hints.push_back({Hint::Wheel, "Scroll"});
            legend::Say(std::move(hints));
        }

        // Whether the ring is on a chip or an entry this frame, so the reset key knows it's the list's to take.
        bool ringOnList = false;

        // `home` is where the focus ring starts, and where it comes back to from the pane.
        Pressed Hit(const char* id, ImVec2 min, ImVec2 size, bool home = false)
        {
            ImGui::SetCursorScreenPos(min);
            Pressed result;
            result.id = ImGui::GetID(id);
            result.focused = focus::Item(result.id, min, ImVec2(min.x + size.x, min.y + size.y), focus::Kind::Body, home);
            ringOnList = ringOnList || result.focused;
            result.keyed = focus::Pressed(result.id);
            result.clicked = ImGui::InvisibleButton(id, size);
            result.hovered = ImGui::IsItemHovered();
            result.twice = result.hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            return result;
        }

        // What a press on an entry does. True when it's now the picked one. The ring picks what it lands on, like the pad
        // does. Ctrl and Shift start Select mode, the way they pick several in a file list.
        bool Take(Browser& browser, int index, const Pressed& hit, bool& run)
        {
            const bool ringed = hit.focused && browser.Selected() != index;
            const bool ctrl = hit.clicked && ImGui::GetIO().KeyCtrl;
            const bool shift = hit.clicked && ImGui::GetIO().KeyShift;
            if (!browser.Selecting() && !((ctrl || shift) && browser.CanSelect()))
            {
                run = run || hit.twice || hit.keyed;
                return hit.clicked || hit.twice || hit.keyed || ringed;
            }
            if (!hit.clicked && !hit.keyed)
                return ringed;
            if (!browser.Selecting())
            {
                browser.SetSelecting(true);
                if (!shift && browser.Selected() != index)
                    browser.Mark(browser.Selected(), true);
            }
            if (shift)
                browser.MarkTo(index);
            else
                browser.Mark(index, !browser.Marked(index));
            return true;
        }

        float ChipWidth(const std::string& name, int count)
        {
            const Theme& t = T();
            const std::string number = std::to_string(count);
            return t.space.md * 2.0f + MeasureText(t.type.small, name.c_str(), nullptr, TextWeight::Medium).x +
                   t.space.xs + MeasureText(t.type.small, number.c_str()).x;
        }

        bool Chip(int which, const std::string& name, int count, bool on, ImVec2 min, float height)
        {
            const Theme& t = T();
            const panels::IdScope scope(which);
            const float width = ChipWidth(name, count);
            const Pressed hit = Hit("##chip", min, ImVec2(width, height));
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 max(min.x + width, min.y + height);
            const float hoverT = DrawState(dl, hit.id, min, max, hit.hovered, on, t.radius.pill);
            const float y = TextTopForCentre(t.type.small, (min.y + max.y) * 0.5f, TextWeight::Medium);
            const float x = min.x + t.space.md;
            DrawString(dl, t.type.small, ImVec2(x, y), on ? t.color.ink : Col::Mix(t.color.inkMute, t.color.ink, hoverT),
                name.c_str(), nullptr, TextWeight::Medium);
            const std::string number = std::to_string(count);
            DrawString(dl, t.type.small,
                ImVec2(x + MeasureText(t.type.small, name.c_str(), nullptr, TextWeight::Medium).x + t.space.xs,
                    TextTopForCentre(t.type.small, (min.y + max.y) * 0.5f)),
                on ? t.color.accent : t.color.inkFaint, number.c_str());
            return hit.clicked || hit.keyed;
        }

        // Whether the chips pick a state, for a browser with states and no categories to tell apart.
        bool StateChips(const Browser& browser)
        {
            return browser.show && browser.categories.size() <= 1;
        }

        // Chips for All and each category, or each state, with the ones that don't fit in a More list. A browser with both
        // has its states in a list at the right end. One with neither has no chips, and its list starts at the top.
        void DrawChips(Browser& browser, float width)
        {
            const Theme& t = T();
            const float height = FieldHeight();
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float gap = t.space.sm;
            const bool states = StateChips(browser);

            // As wide as its longest choice, so it doesn't move when another is picked. The funnel lights up while the list
            // is filtered.
            float showW = 0.0f;
            if (browser.show && !states)
            {
                std::vector<const char*> names;
                for (const std::string& option : browser.show->Options())
                {
                    names.push_back(option.c_str());
                    showW = std::max(showW, DropdownFieldWidth(option.c_str(), true));
                }
                int index = browser.show->Index();
                ImGui::SetCursorScreenPos(ImVec2(origin.x + width - showW, origin.y));
                if (DropdownField("##show", &index, names.data(), static_cast<int>(names.size()), showW, "Show",
                        IconRef(Icon::Filter), index > 0 ? t.color.accent : 0))
                    browser.show->Pick(index);
            }
            float room = width - (showW > 0.0f ? showW + t.space.lg : 0.0f);
            const float stripEnd = origin.x + room;

            const int choices = static_cast<int>(states ? browser.states.size() : browser.categories.size());
            const int picked = states ? browser.State() : browser.Category();
            const auto nameOf = [&](int which) {
                return which < 0 ? std::string("All")
                       : states  ? browser.states[static_cast<size_t>(which)]
                                 : CategoryOf(browser, which)->name;
            };
            const auto countOf = [&](int which) {
                return which >= 0 && states ? browser.CountInState(which) : browser.CountIn(which);
            };
            const auto pick = [&](int which) {
                if (states)
                    browser.show->Pick(which + 1);
                else
                    browser.SetCategory(which);
            };
            // One with nothing in it leads to an empty list, so it's left out unless it's the one picked.
            const auto listed = [&](int which) { return which < 0 || countOf(which) > 0 || picked == which; };
            std::vector<float> widths;
            float total = 0.0f;
            for (int which = -1; which < choices; ++which)
            {
                widths.push_back(listed(which) ? ChipWidth(nameOf(which), countOf(which)) : 0.0f);
                if (listed(which))
                    total += widths.back() + gap;
            }
            const auto moreName = [&](int which) { return std::format("{}  {}", nameOf(which), countOf(which)); };
            const auto moreText = [](size_t count) { return std::format("{} more", count); };
            if (total - gap > room)
            {
                // The list of the rest shows the picked one when its chip doesn't fit, so it needs room for that name.
                const float strip = room;
                room = strip - DropdownFieldWidth(moreText(88).c_str()) - gap;
                float end = 0.0f;
                for (int which = -1; which <= picked; ++which)
                    if (listed(which))
                        end += widths[static_cast<size_t>(which + 1)] + gap;
                if (end - gap > room && picked >= 0)
                    room = std::max(std::min(room, strip - gap - DropdownFieldWidth(moreName(picked).c_str())), widths.front());
            }

            float x = origin.x;
            std::vector<int> rest;
            for (int which = -1; which < choices; ++which)
            {
                if (!listed(which))
                    continue;
                const float chipW = widths[static_cast<size_t>(which + 1)];
                if (!rest.empty() || x + chipW - origin.x > room)
                {
                    rest.push_back(which);
                    continue;
                }
                if (Chip(which, nameOf(which), countOf(which), picked == which, ImVec2(x, origin.y), height))
                    pick(which);
                x += chipW + gap;
            }
            if (!rest.empty())
            {
                std::vector<std::string> texts;
                std::vector<const char*> names;
                int at = -1;
                for (size_t i = 0; i < rest.size(); ++i)
                {
                    texts.push_back(moreName(rest[i]));
                    if (rest[i] == picked)
                        at = static_cast<int>(i);
                }
                for (const std::string& text : texts)
                    names.push_back(text.c_str());
                const std::string says = at < 0 ? moreText(rest.size()) : texts[static_cast<size_t>(at)];
                ImGui::SetCursorScreenPos(ImVec2(x, origin.y));
                if (DropdownField("##more", &at, names.data(), static_cast<int>(names.size()),
                        std::min(DropdownFieldWidth(says.c_str()), std::max(stripEnd - x, FieldHeight() * 2.0f)), nullptr, {}, 0,
                        says.c_str()))
                    pick(rest[static_cast<size_t>(at)]);
            }

            ImGui::SetCursorScreenPos(origin);
            ImGui::Dummy(ImVec2(width, height));
        }

        // The number columns every row has room for. The name and the detail get theirs first, then the columns in the mod's
        // order, with the one the list is sorted by before the rest. A narrow list keeps one number and squeezes the detail.
        std::vector<int> ColumnsIn(const Browser& browser, float width)
        {
            const bool details =
                std::ranges::any_of(browser.Entries(), [&](const browse::Entry& entry) { return !browser.NoteOf(entry).empty(); });
            const float room = width - Px(NameRoom);
            const int all = static_cast<int>(std::min(browser.columns.size(), browse::Entry{}.values.size()));
            const int least = room >= Px(ColumnWidth) ? 1 : 0;
            const int fit = std::min(std::max(static_cast<int>((room - (details ? Px(TagRoom) : 0.0f)) / Px(ColumnWidth)), least), all);
            std::vector<int> columns(static_cast<size_t>(fit));
            std::iota(columns.begin(), columns.end(), 0);
            const int sorted = browser.SortBy() - 1;
            if (fit > 0 && sorted >= fit)
                columns.back() = sorted;
            return columns;
        }

        // Where a list row's name starts.
        float NameLeft(bool wide)
        {
            return T().space.sm + std::round(Px(RowArt) * (wide ? RowArtWide : 1.0f)) + T().space.md;
        }

        // The list's width beside a pane this wide.
        float ListWidth(float pageW, float paneW)
        {
            return std::max(Px(CellWidth), pageW - std::max(paneW, Px(DetailLeast)) - T().space.lg);
        }

        // The columns the list shows on a page this wide.
        std::vector<int> ColumnsOn(const Browser& browser, float pageW, float paneW)
        {
            if (browser.Grid() || browser.Entries().empty() || browser.columns.empty())
                return {};
            return ColumnsIn(browser, ListWidth(pageW, paneW) - Px(ScrollLane) - NameLeft(Textured(browser)) - T().space.md);
        }

        // The name and every column, as the browser's sort. A press sorts by one, and another turns the order around. In a
        // list with sections a third goes back to them. The columns the list shows are named over their numbers. The rest
        // follow the name, and in the grid that's all of them.
        void DrawHead(Browser& browser, const std::vector<int>& columns, float width)
        {
            const Theme& t = T();
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float height = Px(HeadHeight);
            const float midY = origin.y + height * 0.5f;
            const float arrow = t.type.micro * 1.1f;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const auto title = [&](int by, const std::string& text, float left, float right, bool number) {
                const panels::IdScope scope(by);
                // The text keeps clear of the focus ring. A number's name only needs that at its right end.
                const float from = number ? left : left - t.space.sm;
                const Pressed hit = Hit("##head", ImVec2(from, origin.y), ImVec2(right + t.space.sm - from, height));
                const bool on = !browser.Grouped() && browser.SortBy() == by;
                const float lit = Anim::To(hit.id, on || hit.hovered ? 1.0f : 0.0f, t.motion.fast);
                const float used = std::min(MeasureText(t.type.micro, text.c_str(), nullptr, TextWeight::Semibold).x,
                    right - left - arrow - t.space.xs);
                // The arrow goes on the open side, so a name stays right over its numbers.
                const float x = number ? right - used : left;
                DrawStringClipped(dl, t.type.micro, ImVec2(x, TextTopForCentre(t.type.micro, midY, TextWeight::Semibold)),
                    Col::Mix(t.color.inkFaint, t.color.ink, lit), text.c_str(), used + 1.0f, TextWeight::Semibold);
                if (on)
                    DrawIconCentred(dl, browser.Descending() ? Icon::ArrowDown : Icon::ArrowUp,
                        ImVec2(number ? x - t.space.xs - arrow * 0.5f : x + used + t.space.xs + arrow * 0.5f, midY), arrow,
                        t.color.accent, 1.4f);
                if (hit.clicked || hit.keyed)
                {
                    const bool sections = browser.sort->Count() > static_cast<int>(browser.columns.size() + 1) * 2;
                    browser.sort->Pick(!on                      ? by * 2
                                       : !browser.Descending() ? by * 2 + 1
                                       : sections              ? browser.sort->Count() - 1
                                                               : by * 2);
                }
            };
            float right = origin.x + width - t.space.md;
            for (size_t i = columns.size(); i-- > 0;)
            {
                title(columns[i] + 1, browser.columns[static_cast<size_t>(columns[i])].name, right - Px(ColumnWidth) + t.space.sm, right,
                    true);
                right -= Px(ColumnWidth);
            }
            // Over the pictures, where the rows start.
            float left = origin.x + t.space.sm;
            const auto follow = [&](int by, const std::string& text) {
                // With room for the arrow, so the next name stays put when this one gets it.
                const float used = MeasureText(t.type.micro, text.c_str(), nullptr, TextWeight::Semibold).x + t.space.xs + arrow;
                const float end = std::min(left + std::max(used, Px(HeadLeast)), right);
                title(by, text, left, end, false);
                left = end + t.space.lg;
            };
            follow(0, "Name");
            for (int i = 0; i < static_cast<int>(browser.columns.size()); ++i)
                if (std::ranges::find(columns, i) == columns.end())
                    follow(i + 1, browser.columns[static_cast<size_t>(i)].name);
            ImGui::SetCursorScreenPos(origin);
            ImGui::Dummy(ImVec2(width, height));
        }

        float CellHeight(size_t lines)
        {
            const Theme& t = T();
            return std::round(t.space.md * 2.0f + Px(CellArt) + t.space.sm +
                              static_cast<float>(lines) * t.type.small * NameLeading);
        }

        // The line a cell's detail takes under its name.
        float CellDetailHeight()
        {
            return std::round(T().type.micro * NameLeading + T().space.xs);
        }

        std::vector<std::string_view> CellName(const browse::Entry& entry, float cellW)
        {
            const Theme& t = T();
            return Wrapped(entry.name, t.type.small, TextWeight::Medium, cellW - t.space.sm * 2.0f, CellLines);
        }

        // How many lines a name takes. Kept between frames, since a browser can have thousands and every row above the one
        // on screen needs its height.
        size_t CellNameLines(const browse::Entry& entry, float cellW)
        {
            static std::unordered_map<std::string, size_t> kept;
            static float keptW = 0.0f;
            static float keptType = 0.0f;
            const float type = FontPixels(T().type.small);
            if (keptW != cellW || keptType != type || kept.size() > 20000)
            {
                kept.clear();
                keptW = cellW;
                keptType = type;
            }
            const auto [found, fresh] = kept.try_emplace(entry.name, 0);
            if (fresh)
                found->second = CellName(entry, cellW).size();
            return found->second;
        }

        // One grid cell: art on top, the name under it.
        bool DrawCell(Browser& browser, int index, ImVec2 min, ImVec2 size, bool home, ImDrawList* dl, bool wide, bool& run)
        {
            const Theme& t = T();
            const browse::Entry& entry = browser.Entries()[static_cast<size_t>(index)];
            const panels::IdScope scope(IdOf(entry));
            const Pressed hit = Hit(EntryId, min, size, home);
            const bool marked = browser.Marked(index);
            SayEntry(browser, hit, marked);
            const ImVec2 max(min.x + size.x, min.y + size.y);
            dl->ChannelsSetCurrent(0);
            const float lift = DrawState(dl, hit.id, min, max, hit.hovered, browser.Selecting() ? marked : browser.Selected() == index,
                t.radius.md);
            const float art = Px(CellArt);
            const float artW = wide ? std::min(size.x - t.space.md * 2.0f, std::round(art * CellArtWide)) : art;
            const ImVec2 artMin(std::round((min.x + max.x - artW) * 0.5f), min.y + t.space.md);
            const ImVec2 artMax(artMin.x + artW, artMin.y + art);
            dl->ChannelsSetCurrent(1);
            const bool locked = browser.lock && !browser.lock(entry).empty();
            if (wide)
                DrawGameArt(browser, entry, artMin, artMax, dl, lift, locked ? LockedAlpha : 1.0f, true);
            else
                DrawArt(browser, entry, artMin, artMax, dl, lift, locked ? LockedAlpha : 1.0f);
            if (browser.Selecting())
            {
                dl->ChannelsSetCurrent(2);
                const float mark = Px(22.0f);
                DrawMark(dl, ImVec2(min.x + t.space.sm + mark * 0.5f, min.y + t.space.sm + mark * 0.5f), mark, marked);
            }
            dl->ChannelsSetCurrent(0);
            // The same lock the controller layout puts on a locked cell.
            if (locked)
            {
                const float badge = Px(22.0f);
                const ImVec2 at(max.x - t.space.sm - badge * 0.5f, min.y + t.space.sm + badge * 0.5f);
                dl->AddCircleFilled(at, badge * 0.5f, Col::Alpha(t.color.surface, 0.9f));
                DrawIconCentred(dl, Icon::Lock, at, badge * 0.66f, t.color.warn, 1.2f);
            }
            const auto name = CellName(entry, size.x);
            const float nameY = artMin.y + art + t.space.sm;
            const float room = size.x - t.space.sm * 2.0f;
            DrawLines(dl, name, t.type.small, TextWeight::Medium, ImVec2(min.x + t.space.sm, nameY), room, true, t.color.ink);
            if (const std::string note = browser.NoteOf(entry); !note.empty())
            {
                const float used = std::min(MeasureText(t.type.micro, note.c_str()).x, room);
                const float midY = nameY + static_cast<float>(name.size()) * t.type.small * NameLeading + t.space.xs +
                                   t.type.micro * NameLeading * 0.5f;
                DrawStringClipped(dl, t.type.micro,
                    ImVec2(min.x + t.space.sm + (room - used) * 0.5f, TextTopForCentre(t.type.micro, midY)), t.color.inkFaint,
                    note.c_str(), room);
            }
            return Take(browser, index, hit, run);
        }

        // One list row: art, name, detail, category chip, then a column per number on the right.
        bool DrawListRow(Browser& browser, int index, ImVec2 min, ImVec2 size, bool home, ImDrawList* dl, bool wide,
            const std::vector<int>& columns, bool& run)
        {
            const Theme& t = T();
            const browse::Entry& entry = browser.Entries()[static_cast<size_t>(index)];
            const panels::IdScope scope(IdOf(entry));
            const Pressed hit = Hit(EntryId, min, size, home);
            const bool marked = browser.Marked(index);
            SayEntry(browser, hit, marked);
            const ImVec2 max(min.x + size.x, min.y + size.y);
            const float midY = (min.y + max.y) * 0.5f;
            dl->ChannelsSetCurrent(0);
            const float lift = DrawState(dl, hit.id, min, max, hit.hovered, browser.Selecting() ? marked : browser.Selected() == index,
                t.radius.md);
            const float art = Px(RowArt);
            const float artW = wide ? std::round(art * RowArtWide) : art;
            const ImVec2 artMin(min.x + t.space.sm, std::round(midY - art * 0.5f));
            const ImVec2 artMax(artMin.x + artW, artMin.y + art);
            dl->ChannelsSetCurrent(1);
            const bool locked = browser.lock && !browser.lock(entry).empty();
            if (wide)
                DrawGameArt(browser, entry, artMin, artMax, dl, lift, locked ? LockedAlpha : 1.0f, true);
            else
                DrawArt(browser, entry, artMin, artMax, dl, lift, locked ? LockedAlpha : 1.0f);
            if (browser.Selecting())
            {
                dl->ChannelsSetCurrent(2);
                const float mark = Px(16.0f);
                DrawMark(dl, ImVec2(artMax.x - mark * 0.3f, artMax.y - mark * 0.3f), mark, marked);
            }
            dl->ChannelsSetCurrent(0);

            const float nameX = min.x + NameLeft(wide);
            const float columnW = Px(ColumnWidth);
            float right = max.x - t.space.md;
            for (size_t i = columns.size(); i-- > 0;)
            {
                const std::string value = browser.Format(columns[i], entry.values[static_cast<size_t>(columns[i])]);
                const float width =
                    std::min(MeasureText(t.type.small, value.c_str(), nullptr, TextWeight::Medium).x, columnW - t.space.sm);
                // The one the list is sorted by stands out, like its name over the list.
                DrawStringClipped(dl, t.type.small, ImVec2(right - width, TextTopForCentre(t.type.small, midY, TextWeight::Medium)),
                    browser.SortBy() == columns[i] + 1 ? t.color.ink : t.color.inkMute, value.c_str(), columnW - t.space.sm,
                    TextWeight::Medium);
                right -= columnW;
            }

            // The detail is a quiet tag, whole when the name leaves it the room. It outlasts the category's chip, since it's
            // often the entry's state.
            const browse::Category* category = CategoryOf(browser, entry.category);
            const float chipW = category ? CategoryChipWidth(*category, false) : 0.0f;
            const float nameFull = MeasureText(t.type.body, entry.name.c_str(), nullptr, TextWeight::Medium).x;
            const float lockW = locked ? t.space.sm + t.type.body : 0.0f;
            const float spare = right - nameX - nameFull - lockW - t.space.md;
            const std::string note = browser.NoteOf(entry);
            const float tagW = note.empty()
                                   ? 0.0f
                                   : std::min(MeasureText(t.type.micro, note.c_str(), nullptr, TextWeight::Semibold).x +
                                                  t.space.sm * 2.0f,
                                         std::max(spare, Px(TagRoom) - t.space.md));
            // Only under All of several categories, with the name whole. With one picked, every row's chip would say the
            // same, and so would it under a group's heading.
            if (category && !browser.Grouped() && browser.categories.size() > 1 && browser.Category() < 0 &&
                chipW + (tagW > 0.0f ? tagW + t.space.md : 0.0f) <= spare)
            {
                const ImVec2 chipMin(right - chipW, std::round(midY - CategoryChipHeight() * 0.5f));
                DrawCategoryChip(dl, *category, false, chipMin, chipW);
                right = chipMin.x - t.space.md;
            }

            if (tagW > 0.0f && right - tagW - t.space.md - nameX >= Px(60.0f))
            {
                const ImVec2 tagMin(right - tagW, std::round(midY - CategoryChipHeight() * 0.5f));
                const ImVec2 tagMax(right, tagMin.y + CategoryChipHeight());
                dl->AddRectFilled(tagMin, tagMax, Col::White(0.06f), t.radius.pill);
                DrawStringClipped(dl, t.type.micro,
                    ImVec2(tagMin.x + t.space.sm, TextTopForCentre(t.type.micro, midY, TextWeight::Semibold)), t.color.inkMute,
                    note.c_str(), tagW - t.space.sm * 2.0f, TextWeight::Semibold);
                right = tagMin.x - t.space.md;
            }

            if (const float nameW = right - nameX - lockW; nameW > 0.0f)
            {
                // A name too long for one line takes two smaller ones.
                const float type = nameFull <= nameW ? t.type.body : t.type.small;
                const auto lines = Wrapped(entry.name, type, TextWeight::Medium, nameW, 2);
                DrawLines(dl, lines, type, TextWeight::Medium,
                    ImVec2(nameX, midY - static_cast<float>(lines.size()) * type * NameLeading * 0.5f), nameW, false, t.color.ink);
                if (locked)
                    DrawIconCentred(dl, Icon::Lock, ImVec2(nameX + std::min(nameFull, nameW) + t.space.sm + t.type.body * 0.5f, midY),
                        t.type.body, t.color.warn, 1.2f);
            }
            return Take(browser, index, hit, run);
        }

        // Only the cells on screen are drawn. Art goes on its own channel so the font and art textures don't
        // alternate, and the marks go over it. True when an entry was asked to run, by a double click or Enter.
        bool DrawEntries(Browser& browser, ImVec2 size, bool wide, const std::vector<int>& numbers)
        {
            const Theme& t = T();
            bool run = false;
            ImGui::BeginChild("##entries", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
            const std::vector<int>& shown = browser.Shown();
            const bool grid = browser.Grid();
            const float width = std::max(Px(CellWidth), ImGui::GetContentRegionAvail().x - Px(ScrollLane));
            const float gap = t.space.sm;
            const int columns = grid ? std::max(1, static_cast<int>((width + gap) / (Px(CellWidth) + gap))) : 1;
            // Cells stretch to fill a row, but not so far that two of them look like banners.
            const float cellW = grid ? std::min(std::floor((width - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns)),
                                           Px(CellWidth * 1.3f))
                                     : width;
            const float below = grid ? gap : t.space.xs;

            // A row of entries, with its group's heading over the first. In the grid, small groups that follow each other
            // share a row, each under its own heading.
            struct Line
            {
                float y = 0.0f;
                float height = 0.0f;
                size_t first = 0;
                size_t count = 0;
                size_t column = 0;
                bool heading = false;
            };
            const bool grouped = browser.Grouped();
            const float headingH = OverlineHeight();
            const size_t across = static_cast<size_t>(columns);
            std::vector<Line> lines;
            // Columns taken in the last row, or all of them when the next group can't join it.
            size_t taken = across;
            for (size_t at = 0; at < shown.size();)
            {
                const std::string& group = browser.GroupOf(shown[at]);
                size_t end = at + 1;
                while (end < shown.size() && (!grouped || browser.GroupOf(shown[end]) == group))
                    ++end;
                const size_t count = end - at;
                // Entries without a group still start their own row, just with no heading over it.
                const bool heading = grouped && !group.empty();
                size_t span = count;
                if (grid && heading && count < across)
                {
                    const float needs = MeasureTracked(t.type.micro, group.c_str()) + t.space.xs + gap;
                    span = std::clamp(static_cast<size_t>(std::ceil(needs / (cellW + gap))), count, across);
                }
                if (grid && heading && taken + span <= across)
                {
                    lines.push_back({0.0f, 0.0f, at, count, taken, true});
                    taken += span;
                }
                else
                {
                    for (size_t first = at; first < end; first += across)
                        lines.push_back({0.0f, 0.0f, first, std::min(across, end - first), 0, heading && first == at});
                    taken = heading ? span : across;
                }
                at = end;
            }
            // A grid row is as tall as its longest name needs.
            float bottom = 0.0f;
            for (size_t from = 0; from < lines.size();)
            {
                size_t to = from + 1;
                while (to < lines.size() && lines[to].column > 0)
                    ++to;
                float height = Px(RowHeight);
                if (grid)
                {
                    // Each cell's detail goes right under its own name, so the row fits the tallest of the two together.
                    height = CellHeight(1);
                    for (size_t i = from; i < to; ++i)
                        for (size_t n = 0; n < lines[i].count; ++n)
                        {
                            const browse::Entry& entry = browser.Entries()[static_cast<size_t>(shown[lines[i].first + n])];
                            height = std::max(height, CellHeight(std::min(CellNameLines(entry, cellW), CellLines)) +
                                                          (browser.NoteOf(entry).empty() ? 0.0f : CellDetailHeight()));
                        }
                }
                if (lines[from].heading)
                    height += headingH;
                for (size_t i = from; i < to; ++i)
                {
                    lines[i].y = bottom;
                    lines[i].height = height;
                }
                bottom += height + below;
                from = to;
            }

            const ImVec2 origin = ImGui::GetCursorScreenPos();
            // A row past each end too, so the focus ring has somewhere to go.
            const float past = headingH + below + (grid ? CellHeight(CellLines) + CellDetailHeight() : Px(RowHeight));
            const float from = ImGui::GetScrollY() - past;
            const float to = ImGui::GetScrollY() + ImGui::GetWindowHeight() + past;

            // A grid whose cells hit their widest sits in the middle of the room it has.
            const float inset = grid ? std::max(0.0f, std::floor((width - static_cast<float>(columns) * (cellW + gap) + gap) * 0.5f)) : 0.0f;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->ChannelsSplit(3);
            const auto boxOf = [&](const Line& line, size_t i) {
                const float left = origin.x + inset + static_cast<float>(line.column + i) * (cellW + gap);
                return ImRect(left, origin.y + line.y + (line.heading ? headingH : 0.0f), left + cellW, origin.y + line.y + line.height);
            };
            const auto start = std::lower_bound(lines.begin(), lines.end(), from,
                [](const Line& line, float y) { return line.y + line.height <= y; });
            const auto end = std::lower_bound(start, lines.end(), to, [](const Line& line, float y) { return line.y < y; });
            // The focus ring starts on the picked entry, or on the first in view when that one isn't in the list.
            const auto top = std::find_if(start, end, [](const Line& line) { return line.y >= ImGui::GetScrollY(); });
            int home = top == end ? -1 : shown[top->first];
            if (const auto picked = std::ranges::find(shown, browser.Selected()); picked != shown.end())
            {
                home = *picked;
                const auto at = static_cast<size_t>(picked - shown.begin());
                const auto line = std::prev(std::ranges::upper_bound(lines, at, {}, &Line::first));
                // One that's scrolled away can still take the ring, which scrolls it back.
                if (line < start || line >= end)
                {
                    const panels::IdScope scope(IdOf(browser.Entries()[static_cast<size_t>(home)]));
                    const ImRect box = boxOf(*line, at - line->first);
                    focus::Item(ImGui::GetID(EntryId), box.Min, box.Max, focus::Kind::Body, true);
                }
            }
            for (auto line = start; line != end; ++line)
            {
                if (line->heading)
                {
                    dl->ChannelsSetCurrent(0);
                    ImGui::SetCursorScreenPos(ImVec2(boxOf(*line, 0).Min.x + t.space.xs, origin.y + line->y));
                    Overline(browser.GroupOf(shown[line->first]).c_str());
                }
                for (size_t i = 0; i < line->count; ++i)
                {
                    const int index = shown[line->first + i];
                    const ImRect box = boxOf(*line, i);
                    if (grid ? DrawCell(browser, index, box.Min, box.GetSize(), index == home, dl, wide, run)
                             : DrawListRow(browser, index, box.Min, box.GetSize(), index == home, dl, wide, numbers, run))
                        browser.Select(index);
                }
            }
            dl->ChannelsMerge();

            ImGui::SetCursorScreenPos(origin);
            ImGui::Dummy(ImVec2(width, std::max(0.0f, bottom - below)));

            if (shown.empty())
            {
                // One press for the search, the category and the filter, the same as Clear on a pad.
                ImGui::SetCursorScreenPos(origin);
                if (EmptyState(icons::Search, "Nothing matches", "Try a shorter word, or pick All.", "Show Everything"))
                    browser.ClearFilters();
            }

            ScrollFade();
            OverlayScrollbar();
            ImGui::EndChild();
            return run;
        }

        // Why nothing can be done, where the buttons would be, and never shorter than they are.
        float LockHeight(const std::string& reason, float width, float least)
        {
            const Theme& t = T();
            const float textW = width - t.space.md * 3.0f - t.type.body;
            return std::max(least, WrappedTextHeight(reason.c_str(), t.type.small, textW, NameLeading) + t.space.sm * 2.0f);
        }

        void DrawLock(ImDrawList* dl, const std::string& reason, ImVec2 min, float width, float height)
        {
            const Theme& t = T();
            const float glyph = t.type.body;
            const ImVec2 max(min.x + width, min.y + height);
            dl->AddRectFilled(min, max, Col::White(0.035f), t.radius.md);
            dl->AddRect(min, max, t.color.strokeSoft, t.radius.md, 0, 1.0f);
            const float room = width - t.space.md * 3.0f - glyph;
            const float textW = std::min(MeasureText(t.type.small, reason.c_str()).x + 1.0f, room);
            const float textH = WrappedTextHeight(reason.c_str(), t.type.small, room, NameLeading);
            const float left = std::round(min.x + (width - glyph - t.space.sm - textW) * 0.5f);
            const float midY = (min.y + max.y) * 0.5f;
            DrawIconRef(dl, icons::Lock, ImVec2(left + glyph * 0.5f, midY), glyph, t.color.inkFaint);
            WrappedText(dl, reason.c_str(), t.type.small, ImVec2(left + glyph + t.space.sm, midY - textH * 0.5f), room,
                t.color.inkMute, TextWeight::Regular, NameLeading);
        }

        struct Number
        {
            std::string name;
            std::string value;
        };

        std::vector<Number> NumbersOf(const Browser& browser, const browse::Entry& entry)
        {
            std::vector<Number> numbers;
            for (size_t i = 0; i < std::min(browser.columns.size(), entry.values.size()); ++i)
                numbers.push_back({browser.columns[i].name, browser.Format(static_cast<int>(i), entry.values[i])});
            return numbers;
        }

        float NumberWidth(const Number& number)
        {
            const Theme& t = T();
            const float name = MeasureText(t.type.micro, number.name.c_str()).x;
            const DisplayFace face;
            return std::max(MeasureText(t.type.h2, number.value.c_str(), nullptr, TextWeight::Semibold).x, name);
        }

        // How many numbers share a line of the strip. Fewer when one of them wouldn't show whole.
        size_t StripColumns(const std::vector<Number>& numbers, float width)
        {
            float widest = 0.0f;
            for (const Number& number : numbers)
                widest = std::max(widest, NumberWidth(number) + T().space.md * 2.0f);
            const size_t fit = static_cast<size_t>(std::max(1.0f, std::floor(width / std::max(widest, 1.0f))));
            // Four in a line of three leaves one alone, so they go two and two.
            const size_t columns = std::min(fit, numbers.size());
            return columns > 2 && numbers.size() % columns == 1 ? columns - 1 : columns;
        }

        float StripsHeight(const std::vector<Number>& numbers, float width)
        {
            const size_t columns = StripColumns(numbers, width);
            return static_cast<float>((numbers.size() + columns - 1) / columns) * Px(StripHeight);
        }

        // The numbers in one frame, each with its name over it.
        void DrawStrips(ImDrawList* dl, const std::vector<Number>& numbers, ImVec2 min, float width)
        {
            const Theme& t = T();
            const size_t columns = StripColumns(numbers, width);
            const float height = Px(StripHeight);
            const ImVec2 max(min.x + width, min.y + StripsHeight(numbers, width));
            dl->AddRectFilled(min, max, Col::White(0.035f), t.radius.md);
            dl->AddRect(min, max, t.color.strokeSoft, t.radius.md, 0, 1.0f);
            for (size_t i = 0; i < numbers.size(); ++i)
            {
                const size_t row = i / columns;
                // A short last line spreads over the whole width.
                const size_t inRow = std::min(columns, numbers.size() - row * columns);
                const float cell = width / static_cast<float>(inRow);
                const float left = std::round(min.x + cell * static_cast<float>(i % columns));
                const float top = min.y + height * static_cast<float>(row);
                if (i % columns > 0)
                    dl->AddLine(ImVec2(left, top), ImVec2(left, top + height), t.color.strokeSoft, 1.0f);
                else if (row > 0)
                    dl->AddLine(ImVec2(min.x, top), ImVec2(max.x, top), t.color.strokeSoft, 1.0f);
                const float room = cell - t.space.md * 2.0f;
                const float x = left + t.space.md;
                const float midY = top + height * 0.5f;
                DrawStringClipped(dl, t.type.micro, ImVec2(x, TextTopForCentre(t.type.micro, midY - t.type.h2 * 0.62f)),
                    t.color.inkFaint, numbers[i].name.c_str(), room);
                const DisplayFace face;
                DrawStringClipped(dl, t.type.h2,
                    ImVec2(x, TextTopForCentre(t.type.h2, midY + t.type.micro * 0.66f, TextWeight::Semibold)), t.color.ink,
                    numbers[i].value.c_str(), room, TextWeight::Semibold);
            }
        }

        // A choice an action reads, like where a given item goes, on one line: its name on the left and the choice on the
        // right. Segments when every option fits beside the name, so one click changes it, and a list when not.
        void DrawPick(xt::Choice& pick, float width)
        {
            const Theme& t = T();
            const panels::IdScope scope(pick.Id());
            const std::string reason = pick.Blocked();
            std::vector<const char*> names;
            // The list is as wide as its longest option, so it doesn't move when another is picked.
            float listW = 0.0f;
            for (const std::string& option : pick.Options())
            {
                names.push_back(option.c_str());
                listW = std::max(listW, DropdownFieldWidth(option.c_str()));
            }
            const int count = static_cast<int>(names.size());
            const float gap = t.space.sm;
            const float nameW = MeasureText(t.type.small, pick.Label().c_str()).x;
            const float segmentsW = SegmentedFieldWidth(names.data(), count);
            const bool segments = count <= 4 && nameW + gap + segmentsW <= width;
            // A long name keeps two fifths of the line and the list takes the rest.
            const float controlW = segments ? segmentsW : std::min(listW, width - gap - std::min(nameW, width * 0.4f));
            const float controlH = segments ? ControlHeight() * 0.84f : FieldHeight();
            const float lineH = ControlHeight();

            const ImVec2 at = ImGui::GetCursorScreenPos();
            const int first = reason.empty() ? 0 : DimBegin();
            FaintOnRow(pick.Label().c_str(), width - gap - controlW);
            ImGui::SetCursorScreenPos(ImVec2(at.x + width - controlW, at.y + std::round((lineH - controlH) * 0.5f)));
            int index = pick.Index();
            RowResetBegin(reason.empty() && !pick.IsDefault());
            const bool changed = segments ? SegmentedField("##pick", &index, names.data(), count)
                                          : DropdownField("##pick", &index, names.data(), count, controlW);
            RowResetEnd();
            if (!reason.empty())
                DimEnd(first, LockedAlpha);
            if (changed && reason.empty())
                pick.Pick(index);
        }

        // No scrollbar in the detail pane, since it takes room the text needs. The wheel scrolls, and what was drawn since
        // `first` fades out at an edge of the current window that has more past it.
        void ScrollFades(int first)
        {
            const ImGuiWindow* w = ImGui::GetCurrentWindow();
            const ImRect view = w->InnerRect;
            const float fade = std::min(Px(24.0f), view.GetHeight() * 0.5f);
            if (w->Scroll.y > 0.5f)
                FadeOut(w->DrawList, first, ImVec2(0.0f, view.Min.y + fade), ImVec2(0.0f, view.Min.y));
            if (w->Scroll.y < w->ScrollMax.y - 0.5f)
                FadeOut(w->DrawList, first, ImVec2(0.0f, view.Max.y - fade), ImVec2(0.0f, view.Max.y));
        }

        // The art or the glyph's tile in `min` to `max`.
        void DrawPicture(Browser& browser, const browse::Entry& entry, ImVec2 min, ImVec2 max, ImDrawList* dl, bool wide,
            float alpha)
        {
            if (wide)
                DrawGameArt(browser, entry, min, max, dl, 0.0f, alpha, false);
            else
                DrawArt(browser, entry, min, max, dl, 0.0f, alpha);
        }

        // What an entry is called and what kind it is. A lone number sits at the right with its name under it, since a
        // strip for one would be a wide box around a word.
        struct Title
        {
            std::vector<std::string_view> lines;
            const browse::Category* category = nullptr;
            std::string detail;
            // The detail beside the chip and not under it.
            bool beside = false;
            const Number* number = nullptr;
            float nameW = 0.0f;
            float metaH = 0.0f;
            float height = 0.0f;
        };

        Title TitleOf(const Browser& browser, const browse::Entry& entry, const std::vector<Number>& numbers, float width)
        {
            const Theme& t = T();
            Title title;
            title.nameW = width;
            if (numbers.size() == 1 && NumberWidth(numbers.front()) <= width * 0.4f)
            {
                title.number = &numbers.front();
                title.nameW -= NumberWidth(numbers.front()) + t.space.md;
            }
            {
                const DisplayFace face;
                title.lines = Wrapped(entry.name, t.type.cardTitle, TextWeight::Semibold, title.nameW, TitleLines);
            }
            title.category = browser.categories.size() > 1 ? CategoryOf(browser, entry.category) : nullptr;
            // Not when the category's chip already says it.
            if (!(title.category && title.category->name.starts_with(entry.detail)))
                title.detail = entry.detail;
            const float detailH = title.detail.empty()
                                      ? 0.0f
                                      : WrappedTextHeight(title.detail.c_str(), t.type.small, title.nameW, NameLeading);
            if (title.category)
            {
                const float chipW = CategoryChipWidth(*title.category, true);
                title.beside = !title.detail.empty() &&
                               chipW + t.space.sm + MeasureText(t.type.small, title.detail.c_str()).x <= title.nameW;
                title.metaH = CategoryChipHeight() + (title.beside || title.detail.empty() ? 0.0f : t.space.xs + detailH);
            }
            else
                title.metaH = detailH;
            if (title.number)
                title.metaH = std::max(title.metaH, t.type.micro * NameLeading);
            title.height = static_cast<float>(title.lines.size()) * t.type.cardTitle * NameLeading +
                           (title.metaH > 0.0f ? t.space.xs + title.metaH : 0.0f);
            return title;
        }

        void DrawTitle(ImDrawList* dl, const Title& title, ImVec2 at, float width)
        {
            const Theme& t = T();
            const float lineH = t.type.cardTitle * NameLeading;
            {
                const DisplayFace face;
                DrawLines(dl, title.lines, t.type.cardTitle, TextWeight::Semibold, at, title.nameW, false, t.color.ink);
            }
            const float metaY = at.y + static_cast<float>(title.lines.size()) * lineH + t.space.xs;
            if (title.number)
            {
                const float right = at.x + width;
                const float valueW = MeasureText(t.type.h2, title.number->value.c_str(), nullptr, TextWeight::Semibold).x;
                DrawString(dl, t.type.h2, ImVec2(right - valueW, TextTopForCentre(t.type.h2, at.y + lineH * 0.5f, TextWeight::Semibold)),
                    t.color.ink, title.number->value.c_str(), nullptr, TextWeight::Semibold);
                // Right under its value, also when the name runs to a second line.
                const float nameW = MeasureText(t.type.micro, title.number->name.c_str()).x;
                const float midY = at.y + lineH + t.space.xs + CategoryChipHeight() * 0.5f;
                DrawString(dl, t.type.micro, ImVec2(right - nameW, TextTopForCentre(t.type.micro, midY)), t.color.inkFaint,
                    title.number->name.c_str());
            }
            float y = metaY;
            if (title.category)
            {
                const float chipW = std::min(CategoryChipWidth(*title.category, true), title.nameW);
                DrawCategoryChip(dl, *title.category, true, ImVec2(at.x, y), chipW);
                if (title.beside)
                {
                    DrawString(dl, t.type.small,
                        ImVec2(at.x + chipW + t.space.sm, TextTopForCentre(t.type.small, y + CategoryChipHeight() * 0.5f)),
                        t.color.inkMute, title.detail.c_str());
                    return;
                }
                y += CategoryChipHeight() + t.space.xs;
            }
            if (!title.detail.empty())
                WrappedText(dl, title.detail.c_str(), t.type.small, ImVec2(at.x, y), title.nameW, t.color.inkMute,
                    TextWeight::Regular, NameLeading);
        }

        // What an entry says about itself, with the names of its facts in a column of their own. Draws from `at` and
        // returns the height, and only measures without `dl`.
        float About(ImDrawList* dl, const std::string& about, ImVec2 at, float width)
        {
            const Theme& t = T();
            const std::vector<browse::AboutLine> lines = browse::LinesOf(about);
            float nameW = 0.0f;
            for (const browse::AboutLine& line : lines)
                nameW = std::max(nameW, MeasureText(t.type.small, line.name.c_str()).x);
            // Without the spare pixel a name can miss its own width by a rounding and lose its last letter to a new line.
            const float left = std::min(std::ceil(nameW) + 1.0f, width * 0.4f);
            float y = 0.0f;
            for (const browse::AboutLine& line : lines)
            {
                if (y > 0.0f)
                    y += t.space.xs;
                const bool fact = !line.name.empty();
                const float x = fact ? left + t.space.md : 0.0f;
                if (dl)
                {
                    if (fact)
                        WrappedText(dl, line.name.c_str(), t.type.small, ImVec2(at.x, at.y + y), left, t.color.inkFaint,
                            TextWeight::Regular, AboutLeading);
                    WrappedText(dl, line.text.c_str(), t.type.small, ImVec2(at.x + x, at.y + y), width - x,
                        fact ? t.color.inkMute : t.color.inkFaint, TextWeight::Regular, AboutLeading);
                }
                y += WrappedTextHeight(line.text.c_str(), t.type.small, width - x, AboutLeading);
            }
            return y;
        }

        // The numbers and the words under an entry's title. Draws from `at` and returns the height, and only measures
        // without `dl`.
        float Facts(ImDrawList* dl, const browse::Entry& entry, const std::vector<Number>& numbers, const Title& title, ImVec2 at,
            float width)
        {
            const Theme& t = T();
            float y = 0.0f;
            if (!title.number && !numbers.empty())
            {
                y += t.space.md;
                if (dl)
                    DrawStrips(dl, numbers, ImVec2(at.x, at.y + y), width);
                y += StripsHeight(numbers, width);
            }
            if (!entry.about.empty())
            {
                y += t.space.md;
                y += About(dl, entry.about, ImVec2(at.x, at.y + y), width);
            }
            return y;
        }

        // The selected entry's own rows by where they go. A choice sits over the button that reads it, which is the
        // second action when that one's name has the choice's in it, like Mood and Set Mood.
        struct OwnRows
        {
            std::vector<Feature*> cells;
            std::vector<xt::Choice*> first;
            std::vector<xt::Choice*> second;
        };

        bool Usable(xt::Choice* choice)
        {
            choice->Sync();
            return !(choice->hidden && choice->hidden()) && !choice->Options().empty();
        }

        OwnRows SortOut(const Browser& browser)
        {
            OwnRows own;
            for (Feature* row : browser.More())
            {
                if (!row)
                    continue;
                const auto choice = dynamic_cast<xt::Choice*>(row);
                if (!choice || choice->run || look::HasOptions(choice))
                    own.cells.push_back(row);
                else if (!Usable(choice))
                    continue;
                else if (browser.runSecond && browser.runSecond->Label().find(choice->Label()) != std::string::npos)
                    own.second.push_back(choice);
                else
                    own.first.push_back(choice);
            }
            for (xt::Choice* pick : browser.picks)
                if (Usable(pick))
                    own.first.push_back(pick);
            return own;
        }

        // Whether the pane says what its actions do on a line under them.
        bool Hints(const Browser& browser)
        {
            return !browser.primary.help.empty() || !browser.secondary.help.empty();
        }

        // From the last button to the pane's edge.
        float HintHeight(bool hint)
        {
            const Theme& t = T();
            return hint ? t.space.sm + t.type.small * NameLeading + t.space.md : t.space.lg;
        }

        // Whether the two actions can share a line. Not with a choice to go between them.
        bool ShareLine(const Browser& browser, const OwnRows& own, float width)
        {
            const float half = (width - T().space.sm) * 0.5f;
            return browser.run && browser.runSecond && own.second.empty() && ButtonWidth(browser.run->Label().c_str()) <= half &&
                   ButtonWidth(browser.runSecond->Label().c_str()) <= half;
        }

        // The two actions with the choices between them.
        float ButtonsHeight(const Browser& browser, const OwnRows& own, bool beside)
        {
            const Theme& t = T();
            const float line = ControlHeight();
            return (browser.run ? line : 0.0f) + static_cast<float>(own.second.size()) * (line + t.space.sm) +
                   (browser.runSecond && !beside ? line + t.space.sm : 0.0f);
        }

        // Everything under the pane's rule, from the rule to the pane's edge.
        float ActionsHeight(const Browser& browser, const OwnRows& own, float cellsH, float buttonsH, bool hint)
        {
            const Theme& t = T();
            const float lines = static_cast<float>(own.first.size()) + (browser.amount ? 1.0f : 0.0f);
            return t.space.md + (cellsH > 0.0f ? cellsH + t.space.sm : 0.0f) + lines * (ControlHeight() + t.space.sm) + buttonsH + HintHeight(hint);
        }

        // The count for an action. Max is one step past the most, and the slider names it.
        void DrawAmount(Slider& amount, float width)
        {
            const panels::IdScope scope(amount.Id());
            const bool live = amount.Blocked().empty();
            const int first = live ? 0 : DimBegin();
            const int hi = static_cast<int>(amount.Max());
            const std::string top = amount.text ? amount.text(amount.Max()) : std::string();
            int count = static_cast<int>(amount.Value());
            RowResetBegin(live && !amount.IsDefault());
            const bool changed =
                CountLine(amount.Label().c_str(), &count, static_cast<int>(amount.Min()), top.empty() ? hi : hi - 1, top.c_str(), width);
            RowResetEnd();
            if (!live)
            {
                DimEnd(first, LockedAlpha);
                return;
            }
            if (changed)
                amount.SetValue(static_cast<float>(count));
            if (!RowFocused())
                return;
            if (const int step = focus::Step())
                amount.Step(step);
            if (focus::ResetPressed())
                amount.Reset();
        }

        // What a row does, or why it can't, beside the row itself. For a pane with no line that says it.
        void DrawTip(const Pointed& pointed)
        {
            const std::string lock = pointed.row->Blocked();
            const std::string& text = lock.empty() ? pointed.row->Help() : lock;
            if (focus::Shown())
            {
                // A question over the page has the ring then.
                if (!ImGui::GetTopMostPopupModal())
                    TooltipAt(text.c_str(), pointed.min, pointed.max);
            }
            else if (!ImGui::IsAnyItemActive() && GImGui->MouseStationaryTimer >= ImGui::GetStyle().HoverStationaryDelay)
                Tooltip(text.c_str());
        }

        void DrawHint(ImDrawList* dl, const Browser& browser, const Pointed& pointed, ImVec2 at, float width)
        {
            const Theme& t = T();
            const Feature* row = pointed.row ? pointed.row : browser.run;
            if (!row)
                return;
            // At rest it's about the main action, and the plate or the empty pane already says why that can't run.
            const std::string lock = pointed.row ? pointed.row->Blocked() : std::string();
            const std::string& text = lock.empty() ? row->Help() : lock;
            if (text.empty())
                return;
            const float nameW =
                std::ceil(MeasureText(t.type.small, row->Label().c_str(), nullptr, TextWeight::Semibold).x) + t.space.sm;
            const float textW = MeasureText(t.type.small, text.c_str()).x;
            const bool named = nameW + textW <= width;
            float x = std::round(at.x + std::max(0.0f, (width - textW - (named ? nameW : 0.0f)) * 0.5f));
            const float midY = at.y + t.type.small * NameLeading * 0.5f;
            if (named)
            {
                DrawString(dl, t.type.small, ImVec2(x, TextTopForCentre(t.type.small, midY, TextWeight::Semibold)), t.color.inkMute,
                    row->Label().c_str(), nullptr, TextWeight::Semibold);
                x += nameW;
            }
            DrawStringClipped(dl, t.type.small, ImVec2(x, TextTopForCentre(t.type.small, midY)), t.color.inkFaint, text.c_str(),
                at.x + width - x);
            if (pointed.row && textW > width)
                DrawTip(pointed);
        }

        // The picture small beside the name, for a pane with no room for a stage.
        struct Band
        {
            ImVec2 art;
            float left = 0.0f;
            float room = 0.0f;
            float height = 0.0f;
            Title title;
        };

        Band BandOf(const Browser& browser, const browse::Entry& entry, const std::vector<Number>& numbers, float width, bool wide,
            float art)
        {
            const Theme& t = T();
            Band band;
            band.art = ImVec2(std::round(art * (wide ? RowArtWide : 1.0f)), art);
            band.left = t.space.sm + band.art.x + t.space.md;
            band.room = width - band.left - t.space.md;
            band.title = TitleOf(browser, entry, numbers, band.room);
            band.height = std::max(band.art.y, band.title.height) + t.space.sm * 2.0f;
            return band;
        }

        // How the pane is shared out.
        struct Shares
        {
            // The height of the picture's stage, or 0 for the picture beside the name.
            float stage = 0.0f;
            // The height of the picture beside the name.
            float art = 0.0f;
            // Whether the two actions share a line.
            bool beside = false;
            // Whether the line under the actions says what they do. Without it that shows beside the one it's about.
            bool hint = false;
            // Whether the entry's own rows stay with the actions and don't scroll with the words.
            bool pinned = true;
        };

        // What the entry is, over its actions. With a stage the picture has one the width of the text, and without it sits
        // beside the name. Scrolls when there's more than fits. `rows` are its own rows when they have no room under the
        // rule, and the one the pointer or the ring is on is returned.
        Pointed DrawEntry(Browser& browser, const browse::Entry& entry, ImVec2 size, const Shares& shares, bool wide,
            float alpha, const std::vector<Feature*>& rows, const CellDrawer& cells)
        {
            const Theme& t = T();
            const float pad = t.space.lg;
            const float inner = size.x - pad * 2.0f;
            ImGui::BeginChild("##detail", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
            // Each entry starts at its top.
            ImGuiStorage* store = ImGui::GetStateStorage();
            const ImGuiID shownKey = ImGui::GetID("##detailentry");
            if (store->GetInt(shownKey, 0) != IdOf(entry))
                ImGui::SetScrollY(0.0f);
            store->SetInt(shownKey, IdOf(entry));

            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const std::vector<Number> numbers = NumbersOf(browser, entry);
            const float x = origin.x + pad;
            float y = origin.y + pad;
            // Where the words start. The picture is cut at an edge as a row in a list is, since a fade over something that
            // tall would wash it all out.
            int words = 0;
            Title title;
            const auto plate = [&](ImVec2 at, ImVec2 end) {
                dl->AddRectFilled(at, end, Tone(ToneOf(browser, entry)).soft, t.radius.md);
                dl->AddRect(at, end, t.color.strokeSoft, t.radius.md, 0, 1.0f);
            };
            if (const float stage = shares.stage; stage > 0.0f)
            {
                const ImVec2 at(x, y);
                const ImVec2 end(x + inner, y + stage);
                plate(at, end);
                if (wide)
                    // The stage is already the plate, so a game picture gets its whole width.
                    DrawPicture(browser, entry, ImVec2(at.x + t.space.lg, at.y + t.space.md),
                        ImVec2(end.x - t.space.lg, end.y - t.space.md), dl, true, alpha);
                else
                {
                    // A glyph says no more when it's bigger, so only a picture takes the whole height.
                    const float side = browser.art ? stage - t.space.md * 2.0f
                                                   : std::min(stage - t.space.lg * 2.0f, Px(DetailTile));
                    const ImVec2 from(std::round(at.x + (inner - side) * 0.5f), std::round(at.y + (stage - side) * 0.5f));
                    DrawPicture(browser, entry, from, ImVec2(from.x + side, from.y + side), dl, false, alpha);
                }
                y += stage + t.space.md;
                title = TitleOf(browser, entry, numbers, inner);
                DrawTitle(dl, title, ImVec2(x, y), inner);
                y += title.height;
            }
            else
            {
                Band band = BandOf(browser, entry, numbers, inner, wide, shares.art);
                plate(ImVec2(x, y), ImVec2(x + inner, y + band.height));
                const ImVec2 art(x + t.space.sm, y + std::round((band.height - band.art.y) * 0.5f));
                DrawPicture(browser, entry, art, ImVec2(art.x + band.art.x, art.y + band.art.y), dl, wide, alpha);
                words = dl->VtxBuffer.Size;
                DrawTitle(dl, band.title, ImVec2(x + band.left, y + std::round((band.height - band.title.height) * 0.5f)), band.room);
                y += band.height;
                title = std::move(band.title);
            }
            y += Facts(dl, entry, numbers, title, ImVec2(x, y), inner);
            Pointed pointed;
            if (!rows.empty())
            {
                y += t.space.lg;
                ImGui::SetCursorScreenPos(ImVec2(x, y));
                pointed = cells.draw(rows, inner);
                y += cells.height(rows, inner);
            }
            ImGui::SetCursorScreenPos(origin);
            ImGui::Dummy(ImVec2(size.x, y + t.space.md - origin.y));
            ScrollFades(words);
            ImGui::EndChild();
            return pointed;
        }

        // The entry with the most to say. The picture is sized for it, so it's as tall for every entry in the list and
        // nothing moves when another is picked.
        const browse::Entry& Fullest(const Browser& browser)
        {
            return *std::max_element(browser.Entries().begin(), browser.Entries().end(),
                [](const browse::Entry& a, const browse::Entry& b) { return a.about.size() < b.about.size(); });
        }

        // The stage gives its room up first, down to a picture beside the name. Then the two actions share a line, the hint
        // goes, and last the entry's own rows scroll.
        Shares Share(const Browser& browser, const browse::Entry& entry, const OwnRows& own, ImVec2 size, float cellsH, bool wide)
        {
            const Theme& t = T();
            const float inner = size.x - t.space.lg * 2.0f;
            const browse::Entry& fullest = Fullest(browser);
            Shares shares;
            shares.hint = Hints(browser);
            // What the pane has over with the picture beside the name this tall, or on its stage with 0.
            const auto left = [&](float art, float rows) {
                float words = 0.0f;
                for (const browse::Entry* each : {&entry, &fullest})
                {
                    const std::vector<Number> numbers = NumbersOf(browser, *each);
                    Band band;
                    if (art > 0.0f)
                        band = BandOf(browser, *each, numbers, inner, wide, art);
                    else
                    {
                        band.title = TitleOf(browser, *each, numbers, inner);
                        band.height = band.title.height;
                    }
                    words = std::max(words, band.height + Facts(nullptr, *each, numbers, band.title, {}, inner));
                }
                return size.y - t.space.lg - words - t.space.md -
                       ActionsHeight(browser, own, rows, ButtonsHeight(browser, own, shares.beside), shares.hint);
            };
            const float stage = std::round(std::min(Px(DetailStage), left(0.0f, cellsH) - t.space.md));
            if (stage >= Px(DetailStageLeast))
            {
                shares.stage = stage;
                return shares;
            }
            shares.art = Px(DetailArtMost);
            if (left(shares.art, cellsH) >= 0.0f)
                return shares;
            shares.art = Px(DetailArt);
            if (left(shares.art, cellsH) >= 0.0f)
                return shares;
            shares.beside = ShareLine(browser, own, inner);
            if (left(shares.art, cellsH) >= 0.0f)
                return shares;
            shares.hint = false;
            if (left(shares.art, cellsH) >= 0.0f)
                return shares;
            // Own rows that scroll make room for the line again, but never at the cost of the entry's words.
            shares.pinned = false;
            shares.hint = Hints(browser);
            shares.hint = shares.hint && left(shares.art, 0.0f) >= 0.0f;
            return shares;
        }

        // What's marked in Select mode, as many names as fit, over the two buttons that change it.
        Pointed DrawMarked(Browser& browser, ImVec2 size, ButtonDrawer button)
        {
            const Theme& t = T();
            const float pad = t.space.lg;
            const float inner = size.x - pad * 2.0f;
            const float line = ControlHeight();
            const ImVec2 min = ImGui::GetCursorScreenPos();
            const float buttonsY = min.y + size.y - t.space.md - line;
            ImGui::BeginChild("##detail", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const std::vector<int> marked = browser.MarkedEntries();
            if (marked.empty())
            {
                ImGui::SetCursorScreenPos(ImVec2(min.x + pad, min.y + pad));
                ImGui::BeginChild("##nomarks", ImVec2(inner, std::max(1.0f, buttonsY - t.space.sm - min.y - pad)), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar);
                EmptyState(IconRef(Icon::CheckCircle), "Nothing selected", "Click the ones you want. Shift takes everything in between.");
                ImGui::EndChild();
            }
            else
            {
                const float titleH = t.type.cardTitle * NameLeading;
                {
                    const DisplayFace face;
                    DrawString(dl, t.type.cardTitle,
                        ImVec2(min.x + pad, TextTopForCentre(t.type.cardTitle, min.y + pad + titleH * 0.5f, TextWeight::Semibold)),
                        t.color.ink, std::format("{} selected", marked.size()).c_str(), nullptr, TextWeight::Semibold);
                }
                const float top = min.y + pad + titleH + t.space.sm;
                const float lineH = t.type.small * AboutLeading;
                const auto fit = static_cast<size_t>(std::max(0.0f, std::floor((buttonsY - t.space.sm - top) / lineH)));
                // The last line says how many more there are.
                const size_t names = marked.size() <= fit ? marked.size() : fit > 0 ? fit - 1 : 0;
                for (size_t i = 0; i < std::min(fit, names + 1) && i < marked.size(); ++i)
                {
                    const float y = TextTopForCentre(t.type.small, top + lineH * (static_cast<float>(i) + 0.5f));
                    const std::string text =
                        i < names ? browser.Entries()[static_cast<size_t>(marked[i])].name : std::format("and {} more", marked.size() - names);
                    DrawStringClipped(dl, t.type.small, ImVec2(min.x + pad, y), i < names ? t.color.inkMute : t.color.inkFaint, text.c_str(),
                        inner);
                }
            }
            Pointed pointed;
            const float half = std::floor((inner - t.space.sm) * 0.5f);
            float x = min.x + pad;
            for (xt::Button* each : {browser.selectAll, browser.selectNone})
            {
                ImGui::SetCursorScreenPos(ImVec2(x, buttonsY));
                button(each, half, false);
                if (const ImVec2 from(x, buttonsY), to(x + half, buttonsY + line); RowPointed(from, to))
                    pointed = {each, from, to};
                x += half + t.space.sm;
            }
            ImGui::EndChild();
            return pointed;
        }

        // The selected entry: its picture, name, kind, numbers and words, then its own rows and what can be done with it.
        void DrawDetail(Browser& browser, ImVec2 size, bool wide, ButtonDrawer button, const CellDrawer& cells)
        {
            const Theme& t = T();
            const ImVec2 min = ImGui::GetCursorScreenPos();
            const ImVec2 max(min.x + size.x, min.y + size.y);
            GlassRect(ImGui::GetWindowDrawList(), min, max, t.radius.lg);
            const bool selecting = browser.Selecting();
            const browse::Entry* entry = selecting ? nullptr : browser.SelectedEntry();
            const std::string blocked = browser.Blocked();
            if (!entry && !blocked.empty())
            {
                ImGui::BeginChild("##detail", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
                EmptyState(icons::Lock, "Locked", blocked.c_str());
                ImGui::EndChild();
                return;
            }

            const float pad = t.space.lg;
            const float inner = size.x - pad * 2.0f;
            const std::string locked = !entry ? std::string() : blocked.empty() ? browser.Locked() : blocked;
            const OwnRows own = SortOut(browser);
            const float cellsH = own.cells.empty() ? 0.0f : cells.height(own.cells, inner);
            Pointed pointed;

            // With nothing picked it's shared out for the first one, so the buttons stay put when one is.
            const Shares shares = Share(browser, entry ? *entry : browser.Entries().front(), own, size, cellsH, wide);
            const float buttonsH = ButtonsHeight(browser, own, shares.beside);
            const float lockH = locked.empty() ? buttonsH : LockHeight(locked, inner, buttonsH);
            const float actionsH = ActionsHeight(browser, own, shares.pinned ? cellsH : 0.0f, lockH, shares.hint);

            if (selecting)
                pointed = DrawMarked(browser, ImVec2(size.x, size.y - actionsH), button);
            else if (entry)
                pointed = DrawEntry(browser, *entry, ImVec2(size.x, size.y - actionsH), shares, wide,
                    locked.empty() ? 1.0f : LockedAlpha, shares.pinned ? std::vector<Feature*>() : own.cells, cells);
            else
            {
                ImGui::SetCursorScreenPos(ImVec2(min.x + pad, min.y + pad));
                ImGui::BeginChild("##detail", ImVec2(inner, size.y - actionsH - pad), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
                const std::string& help = browser.Help();
                EmptyState(IconRef(Icon::Package), "Pick something first",
                    help.empty() ? "Its picture, numbers and actions show here." : help.c_str());
                ImGui::EndChild();
            }

            // The actions stay at the bottom, so they're never cut off and never move when another entry is picked.
            ImGui::SetCursorScreenPos(ImVec2(min.x, max.y - actionsH));
            ImGui::GetWindowDrawList()->AddLine(ImVec2(min.x + pad, max.y - actionsH), ImVec2(max.x - pad, max.y - actionsH),
                t.color.strokeSoft, 1.0f);
            ImGui::BeginChild("##detailactions", ImVec2(size.x, actionsH), ImGuiChildFlags_None,
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float x = min.x + pad;
            const float line = ControlHeight();
            float y = max.y - actionsH + t.space.md;
            // Right after the row at this height is drawn.
            const auto drawn = [&](Feature* row, float left, float width) {
                const ImVec2 from(left, y);
                const ImVec2 to(left + width, y + line);
                if (!RowPointed(from, to))
                    return;
                pointed = {row, from, to};
                // The same right click as on a page's rows. A button says and does its own.
                if (dynamic_cast<xt::Button*>(row) || !row->Blocked().empty())
                    return;
                const bool off = !row->IsDefault();
                std::vector<prompts::Prompt> hints = {{prompts::Hint::LeftClick, row == browser.amount ? "Drag" : "Pick"}};
                if (off)
                    hints.push_back({prompts::Hint::RightClick, "Reset"});
                legend::Say(std::move(hints));
                if (off && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !ImGui::IsAnyItemActive())
                    row->Reset();
            };
            const auto choice = [&](xt::Choice* pick) {
                ImGui::SetCursorScreenPos(ImVec2(x, y));
                DrawPick(*pick, inner);
                drawn(pick, x, inner);
                y += line + t.space.sm;
            };
            if (shares.pinned && cellsH > 0.0f)
            {
                ImGui::SetCursorScreenPos(ImVec2(x, y));
                pointed = cells.draw(own.cells, inner);
                y += cellsH + t.space.sm;
            }
            // How many, then where or how, then the button that does it.
            if (browser.amount)
            {
                ImGui::SetCursorScreenPos(ImVec2(x, y));
                DrawAmount(*browser.amount, inner);
                drawn(browser.amount, x, inner);
                y += line + t.space.sm;
            }
            for (xt::Choice* pick : own.first)
                choice(pick);

            const float actionW = shares.beside ? std::floor((inner - t.space.sm) * 0.5f) : inner;
            const auto action = [&](xt::Button* each, float left) {
                ImGui::SetCursorScreenPos(ImVec2(left, y));
                button(each, actionW, false);
                drawn(each, left, actionW);
            };
            if (!locked.empty())
                DrawLock(dl, locked, ImVec2(x, y), inner, lockH);
            else
            {
                if (browser.run)
                {
                    action(browser.run, x);
                    if (!shares.beside)
                        y += line + t.space.sm;
                }
                for (xt::Choice* pick : own.second)
                    choice(pick);
                if (browser.runSecond)
                    action(browser.runSecond, x + inner - actionW);
            }
            if (shares.hint)
                DrawHint(dl, browser, pointed, ImVec2(x, max.y - t.space.md - t.type.small * NameLeading), inner);
            else if (pointed.row)
                DrawTip(pointed);
            ImGui::EndChild();
        }

        // A whole-list button at its own width, with the pencil when it has options.
        float ExtraWidth(const xt::Button* extra)
        {
            return ButtonWidth(extra->Label().c_str(), ButtonStyle::Subtle) +
                   (look::HasOptions(extra) ? ControlHeight() + T().space.xs : 0.0f);
        }

        float ExtrasWidth(const Browser& browser)
        {
            float width = 0.0f;
            for (const xt::Button* extra : browser.extras)
                width += ExtraWidth(extra) + T().space.sm;
            return width - T().space.sm;
        }

        float ExtrasMenuWidth()
        {
            return ButtonWidth("Actions", ButtonStyle::Subtle, true);
        }

        // What the page head has room for: the whole-list buttons side by side or behind one.
        struct HeadPlan
        {
            bool menu = false;
            float extras = 0.0f;
            // Select mode's switch, with its name when there's room, or 0 for none.
            float select = 0.0f;
            float width = 0.0f;
        };

        constexpr const char* SelectName = "Select";
        constexpr float SelectGlyph = 16.0f;

        HeadPlan PlanHead(const Browser& browser, float room)
        {
            const float gap = T().space.md;
            const float whole = browser.extras.empty() ? 0.0f : ExtrasWidth(browser) + gap;
            const float menu = whole > 0.0f ? ExtrasMenuWidth() + gap : 0.0f;
            const bool selects = browser.CanSelect() && !browser.Entries().empty();
            const float glyph = selects ? ControlHeight() : 0.0f;
            const float named = selects ? Px(SelectGlyph) + T().space.md * 2.0f + T().space.xs +
                                              MeasureText(T().type.small, SelectName, nullptr, TextWeight::Semibold).x
                                        : 0.0f;
            const float view = Px(ViewSwitch) + (selects ? T().space.sm : 0.0f);
            // The buttons keep their names for as long as they can, so the switch gives its own up first.
            for (const float extras : {whole, menu})
                for (const float select : {named, glyph})
                    if (extras + select + view <= room || (extras == menu && select == glyph))
                        return {extras != whole, std::max(0.0f, extras - gap), select, extras + select + view};
            return {};
        }

        // The grid and the list as one switch, built like a row of segments.
        void DrawViewSwitch(Browser& browser)
        {
            const Theme& t = T();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 min = ImGui::GetCursorScreenPos();
            const ImVec2 size(Px(ViewSwitch), ControlHeight());
            dl->AddRectFilled(min, ImVec2(min.x + size.x, min.y + size.y), t.color.well, t.radius.md);
            dl->AddRect(min, ImVec2(min.x + size.x, min.y + size.y), t.color.strokeSoft, t.radius.md, 0, 1.0f);
            const float pad = Px(2.0f);
            const ImVec2 cell((size.x - pad * 3.0f) * 0.5f, size.y - pad * 2.0f);
            const auto side = [&](int index, const char* id, Icon icon, const char* tip) {
                const ImVec2 at(min.x + pad + static_cast<float>(index) * (cell.x + pad), min.y + pad);
                const ImVec2 to(at.x + cell.x, at.y + cell.y);
                ImGui::SetCursorScreenPos(at);
                const ImGuiID key = ImGui::GetID(id);
                focus::Item(key, at, to, focus::Kind::Body);
                const bool picked = browser.view->Index() == index;
                if (ImGui::InvisibleButton(id, cell) || focus::Pressed(key))
                    browser.view->Pick(index);
                const float hoverT = Anim::To(SubId(key, 0), ImGui::IsItemHovered() ? 1.0f : 0.0f, t.motion.fast);
                const float radius = t.radius.md - Px(3.0f);
                if (picked)
                    DrawPicked(dl, at, to, radius);
                else
                    dl->AddRectFilled(at, to, Col::White(0.05f * hoverT), radius);
                DrawIconRef(dl, IconRef(icon), ImVec2((at.x + to.x) * 0.5f, (at.y + to.y) * 0.5f), Px(16.0f),
                    picked ? t.color.accent : Col::Mix(t.color.inkFaint, t.color.ink, hoverT), 1.1f);
                if (ImGui::IsItemHovered())
                    Tooltip(tip);
            };
            side(0, "##grid", Icon::Grid, "Grid");
            side(1, "##list", Icon::List, "List");
        }

        // Turns Select mode on and off, and stays lit while it's on.
        void DrawSelectSwitch(Browser& browser, float width)
        {
            const Theme& t = T();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 min = ImGui::GetCursorScreenPos();
            const ImVec2 max(min.x + width, min.y + ControlHeight());
            const ImGuiID key = ImGui::GetID("##select");
            focus::Item(key, min, max, focus::Kind::Body);
            if (ImGui::InvisibleButton("##select", ImVec2(max.x - min.x, max.y - min.y)) || focus::Pressed(key))
                browser.selectSeveral->Press();
            const bool on = browser.Selecting();
            const float hoverT = Anim::To(SubId(key, 0), ImGui::IsItemHovered() ? 1.0f : 0.0f, t.motion.fast);
            dl->AddRectFilled(min, max, t.color.well, t.radius.md);
            if (on)
                DrawPicked(dl, min, max, t.radius.md);
            else
            {
                dl->AddRectFilled(min, max, Col::White(0.05f * hoverT), t.radius.md);
                dl->AddRect(min, max, t.color.strokeSoft, t.radius.md, 0, 1.0f);
            }
            const ImU32 ink = on ? t.color.accent : Col::Mix(t.color.inkMute, t.color.ink, hoverT);
            const float glyph = Px(SelectGlyph);
            const float midY = (min.y + max.y) * 0.5f;
            const bool named = width > max.y - min.y;
            const float glyphX = named ? min.x + t.space.md + glyph * 0.5f : (min.x + max.x) * 0.5f;
            DrawIconRef(dl, IconRef(Icon::CheckCircle), ImVec2(glyphX, midY), glyph, ink, 1.1f);
            if (named)
                DrawString(dl, t.type.small,
                    ImVec2(glyphX + glyph * 0.5f + t.space.xs, TextTopForCentre(t.type.small, midY, TextWeight::Semibold)), ink, SelectName,
                    nullptr, TextWeight::Semibold);
            if (ImGui::IsItemHovered())
                Tooltip(on ? browser.selectSeveral->Label().c_str() : "Pick several, then act on all of them");
        }

        // The whole-list buttons, side by side or behind one Actions button.
        void DrawExtras(Browser& browser, bool menu, ButtonDrawer button)
        {
            const Theme& t = T();
            if (!menu)
            {
                for (size_t i = 0; i < browser.extras.size(); ++i)
                {
                    if (i > 0)
                        ImGui::SameLine(0.0f, t.space.sm);
                    button(browser.extras[i], ExtraWidth(browser.extras[i]), true);
                }
                return;
            }

            // Only opens, like a dropdown. A click on it while open is an outside click, which already shuts the list.
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float menuW = ExtrasMenuWidth();
            const bool open = ImGui::IsPopupOpen(ExtrasPopup);
            if (Button("Actions##extras", ButtonStyle::Subtle, ImVec2(menuW, 0.0f), IconRef(Icon::Bolt)) && !open)
                ImGui::OpenPopup(ExtrasPopup);
            if (!ImGui::IsPopupOpen(ExtrasPopup))
                return;

            const float pad = t.space.sm;
            const float gap = t.space.xs;
            const float count = static_cast<float>(browser.extras.size());
            float widest = Px(ExtrasMenuMin);
            for (const xt::Button* extra : browser.extras)
                widest = std::max(widest, ExtraWidth(extra));
            const ImVec2 screen = ImGui::GetIO().DisplaySize;
            const float edge = Px(6.0f);
            const float plateW = std::min(widest + pad * 2.0f, screen.x - edge * 2.0f);
            const float plateH = count * ControlHeight() + (count - 1.0f) * gap + pad * 2.0f;
            // Its right edge under the button's, since the button sits at the right of the page.
            const float left = std::clamp(at.x + menuW - plateW, edge, std::max(edge, screen.x - edge - plateW));
            const float bottom = at.y + ControlHeight();
            const float top = bottom + edge + plateH < screen.y ? bottom + edge : at.y - edge - plateH;
            // A margin around the plate for the shadow, since a popup clips to its rect.
            const float margin = Px(14.0f);
            ImGui::SetNextWindowPos(ImVec2(left - margin, top - margin));
            ImGui::SetNextWindowSize(ImVec2(plateW + margin * 2.0f, plateH + margin * 2.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
            ImGui::PushStyleColor(ImGuiCol_PopupBg, 0);
            const bool begun = ImGui::BeginPopup(ExtrasPopup, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                                                  ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                                                                  ImGuiWindowFlags_NoScrollWithMouse);
            ImGui::PopStyleColor();
            ImGui::PopStyleVar(2);
            if (!begun)
                return;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 min(left, top);
            const ImVec2 max(left + plateW, top + plateH);
            DropShadow(dl, min, max, t.radius.md, t.elev.modal);
            GradientRect(dl, min, max, t.color.card, t.color.cardAlt, t.radius.md);
            dl->AddRect(min, max, t.color.stroke, t.radius.md, 0, 1.0f);
            // The real buttons, so one that asks first opens its dialog over the list and a locked one says why.
            bool ran = false;
            for (size_t i = 0; i < browser.extras.size(); ++i)
            {
                ImGui::SetCursorScreenPos(ImVec2(min.x + pad, min.y + pad + static_cast<float>(i) * (ControlHeight() + gap)));
                ran = button(browser.extras[i], plateW - pad * 2.0f, true) || ran;
            }
            if (ran)
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    void DrawMark(ImDrawList* dl, ImVec2 centre, float size, bool on)
    {
        const Theme& t = T();
        dl->AddCircleFilled(centre, size * 0.5f, on ? t.color.accent : Col::Alpha(t.color.surface, 0.9f));
        if (on)
            DrawIconCentred(dl, Icon::Check, centre, size * 0.66f, t.color.onAccent, 1.8f);
        else
            dl->AddCircle(centre, size * 0.5f, t.color.inkFaint, 0, size * 0.07f);
    }

    float BrowserHeadWidth(const Browser& browser, float room)
    {
        return PlanHead(browser, room).width;
    }

    void DrawBrowserHead(Browser& browser, float room, ButtonDrawer button)
    {
        const Theme& t = T();
        const panels::IdScope scope(browser.Id());
        const HeadPlan plan = PlanHead(browser, room);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        float x = origin.x;
        if (plan.extras > 0.0f)
        {
            ImGui::SetCursorScreenPos(ImVec2(x, origin.y));
            DrawExtras(browser, plan.menu, button);
            x += plan.extras + t.space.md;
        }

        if (plan.select > 0.0f)
        {
            ImGui::SetCursorScreenPos(ImVec2(x, origin.y));
            DrawSelectSwitch(browser, plan.select);
            x += plan.select + t.space.sm;
        }
        ImGui::SetCursorScreenPos(ImVec2(x, origin.y));
        DrawViewSwitch(browser);
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(plan.width, ControlHeight()));
    }

    void DrawBrowser(Browser& browser, ImVec2 size, float paneW, ButtonDrawer button, const CellDrawer& cells)
    {
        const Theme& t = T();
        const panels::IdScope scope(browser.Id());
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ringOnList = false;
        // With nothing to pick from and nothing to show, the page says why once.
        if (browser.Entries().empty())
        {
            const std::string why = browser.Blocked();
            ImGui::BeginChild("##none", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
            if (why.empty())
                EmptyState(icons::Info, "Nothing here yet", "The list hasn't come in from the game yet.");
            else
                EmptyState(icons::Lock, "Locked", why.c_str());
            ImGui::EndChild();
            return;
        }
        const float detailW = std::max(paneW, Px(DetailLeast));
        const float listW = ListWidth(size.x, paneW);
        const float rowW = listW - Px(ScrollLane);
        const bool wide = Textured(browser);
        // What the list is picked and read by sits over the list alone, so the pane has the page's whole height.
        float top = origin.y;
        if (browser.show || browser.categories.size() > 1)
        {
            DrawChips(browser, rowW);
            top += FieldHeight() + t.space.sm;
        }
        const std::vector<int> numbers = ColumnsOn(browser, size.x, paneW);
        ImGui::SetCursorScreenPos(ImVec2(origin.x, top));
        DrawHead(browser, numbers, rowW);
        top += Px(HeadHeight);
        ImGui::SetCursorScreenPos(ImVec2(origin.x, top));
        const bool run = DrawEntries(browser, ImVec2(listW, std::max(Px(120.0f), origin.y + size.y - top)), wide, numbers);
        ImGui::SetCursorScreenPos(ImVec2(origin.x + listW + t.space.lg, origin.y));
        DrawDetail(browser, ImVec2(detailW, size.y), wide, button, cells);
        // Del with the ring on the list clears the search, the category and the filter, like the pad's reset there.
        if (ringOnList && focus::ResetPressed())
            browser.ClearFilters();

        // A double click or Enter runs the main action, asking first when it asks.
        xt::Button* primary = browser.run;
        if (!primary)
            return;
        if (run && primary->Blocked().empty())
        {
            if (primary->ask)
                primary->confirm = primary->ask();
            if (primary->confirm.empty())
                primary->Press();
            else
                ModalOpen("##run");
        }
        // The same question, in the same colour, as pressing the button itself.
        const ModalResult answer = ConfirmModal("##run", primary->Label().c_str(), primary->confirm.c_str(),
            primary->Label().c_str(), primary->danger);
        if (answer == ModalResult::Confirm)
            primary->Press();
    }
}
