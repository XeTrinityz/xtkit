#include "xt/novus/browse.h"

#include <algorithm>
#include <cmath>
#include <format>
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
        constexpr float DetailWidth = 300.0f;
        constexpr float DetailStage = 156.0f;
        constexpr float ColumnWidth = 84.0f;
        constexpr float SortWidth = 176.0f;
        constexpr float MoreWidth = 136.0f;
        constexpr size_t CellLines = 4;
        constexpr size_t TitleLines = 4;
        // A name's line height over its type size.
        constexpr float NameLeading = 1.32f;
        // The lane OverlayScrollbar answers to.
        constexpr float ScrollLane = 14.0f;
        // A locked entry's art and a locked control dim to this.
        constexpr float LockedAlpha = 0.45f;
        constexpr float ExtrasMenuMin = 168.0f;
        constexpr float TagWidth = 160.0f;
        // A game picture is wide, so a browser with any gets art slots this much wider than tall.
        constexpr float RowArtWide = 1.75f;
        constexpr float CellArtWide = 1.4f;
        // The sort gives up this much of its width to a Show filter beside it.
        constexpr float SortWidthTight = 120.0f;
        constexpr const char* ExtrasPopup = "##extraslist";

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
            dl->AddRect(min, max, Col::Mix(Col::Mix(t.color.strokeSoft, t.color.stroke, hoverT), t.color.accent, selT),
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

        // Whether the ring is on a chip or an entry this frame, so the reset key knows it's the list's to take.
        bool ringOnList = false;

        Pressed Hit(const char* id, ImVec2 min, ImVec2 size)
        {
            ImGui::SetCursorScreenPos(min);
            Pressed result;
            result.id = ImGui::GetID(id);
            result.focused = focus::Item(result.id, min, ImVec2(min.x + size.x, min.y + size.y), focus::Kind::Body);
            ringOnList = ringOnList || result.focused;
            result.keyed = focus::Pressed(result.id);
            result.clicked = ImGui::InvisibleButton(id, size);
            result.hovered = ImGui::IsItemHovered();
            result.twice = result.hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            return result;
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

        // Chips for All and each category, the ones that don't fit in a More list, then the count, sort and view on
        // the right.
        // Without category chips or a filter the toolbar is only the count, the sort and the view, which fit over the
        // detail pane. The list then starts level with them.
        bool ToolbarOverDetail(const Browser& browser)
        {
            return browser.categories.size() <= 1 && !browser.show;
        }

        void DrawToolbar(Browser& browser, float width)
        {
            const Theme& t = T();
            const float height = FieldHeight();
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float gap = t.space.sm;

            const float iconW = height;
            const std::string count = std::format("{} shown", browser.Shown().size());
            const float countW = MeasureText(t.type.small, count.c_str()).x;
            // The Show filter is a list like the sort, with a funnel to say what it is. As wide as its longest choice, so
            // it doesn't move when another is picked.
            std::vector<const char*> showNames;
            float showW = 0.0f;
            if (browser.show)
                for (const std::string& option : browser.show->Options())
                {
                    showNames.push_back(option.c_str());
                    showW = std::max(showW, DropdownFieldWidth(option.c_str(), true));
                }
            const float showTakes = showW > 0.0f ? showW + gap : 0.0f;
            // What the sort can't have: the filter, the count, both view buttons, All and the More list.
            const float taken = showTakes + countW + t.space.md + gap + iconW * 2.0f + t.space.xs + t.space.lg +
                                ChipWidth("All", browser.CountIn(-1)) + gap + Px(MoreWidth);
            float sortW = Px(showW > 0.0f ? SortWidthTight : SortWidth);
            float sortNeed = sortW;
            if (browser.sort && !browser.sort->Options().empty())
            {
                const std::vector<std::string>& options = browser.sort->Options();
                const int at = std::clamp(browser.sort->Index(), 0, static_cast<int>(options.size()) - 1);
                sortNeed = DropdownFieldWidth(options[static_cast<size_t>(at)].c_str());
                sortW = std::clamp(sortNeed, sortW, std::max(sortW, width - taken));
            }
            bool counted = true;
            if (ToolbarOverDetail(browser))
            {
                // The sort takes what's left of the pane's width. The count goes when the sort's name needs its room.
                sortW = width - iconW * 2.0f - t.space.xs - gap;
                counted = !browser.sort || sortNeed <= sortW - countW - t.space.md;
                if (counted)
                    sortW -= countW + t.space.md;
            }
            const float rightW = showTakes + countW + t.space.md + sortW + gap + iconW * 2.0f + t.space.xs;
            float room = width - rightW - t.space.lg;
            const float stripEnd = origin.x + room;

            const int categories = static_cast<int>(browser.categories.size());
            const auto nameOf = [&](int which) { return which < 0 ? std::string("All") : CategoryOf(browser, which)->name; };
            // A category with nothing in it leads to an empty list, so it's left out unless it's the one picked.
            const auto listed = [&](int which) {
                return which < 0 || browser.CountIn(which) > 0 || browser.Category() == which;
            };
            std::vector<float> widths;
            float total = 0.0f;
            for (int which = -1; which < categories; ++which)
            {
                widths.push_back(listed(which) ? ChipWidth(nameOf(which), browser.CountIn(which)) : 0.0f);
                if (listed(which))
                    total += widths.back() + gap;
            }
            const auto moreName = [&](int which) { return std::format("{}  {}", nameOf(which), browser.CountIn(which)); };
            if (total - gap > room)
            {
                // The More list shows the picked category when its chip doesn't fit, so it needs room for that name.
                const float strip = room;
                room = strip - Px(MoreWidth) - gap;
                float end = 0.0f;
                for (int which = -1; which <= browser.Category(); ++which)
                    if (listed(which))
                        end += widths[static_cast<size_t>(which + 1)] + gap;
                if (end - gap > room && browser.Category() >= 0)
                    room = std::max(std::min(room, strip - gap - DropdownFieldWidth(moreName(browser.Category()).c_str())),
                        widths.front());
            }

            float x = origin.x;
            std::vector<int> rest;
            // One category is the whole list, so All and its one chip would only say the same thing twice.
            for (int which = -1; which < categories && categories > 1; ++which)
            {
                if (!listed(which))
                    continue;
                const float chipW = widths[static_cast<size_t>(which + 1)];
                if (!rest.empty() || x + chipW - origin.x > room)
                {
                    rest.push_back(which);
                    continue;
                }
                if (Chip(which, nameOf(which), browser.CountIn(which), browser.Category() == which, ImVec2(x, origin.y),
                        height))
                    browser.SetCategory(which);
                x += chipW + gap;
            }
            if (!rest.empty())
            {
                std::vector<std::string> names = {"More"};
                int picked = 0;
                for (size_t i = 0; i < rest.size(); ++i)
                {
                    names.push_back(moreName(rest[i]));
                    if (rest[i] == browser.Category())
                        picked = static_cast<int>(i) + 1;
                }
                // As wide as the picked name needs, up to what's left of the strip.
                const float moreW = std::clamp(DropdownFieldWidth(names[static_cast<size_t>(picked)].c_str()), Px(MoreWidth),
                    std::max(Px(MoreWidth), stripEnd - x));
                ImGui::SetCursorScreenPos(ImVec2(x, origin.y));
                if (DropdownField("##more", &picked, names, moreW, "More categories") && picked > 0)
                    browser.SetCategory(rest[static_cast<size_t>(picked - 1)]);
            }

            float right = origin.x + width - iconW * 2.0f - t.space.xs;
            if (browser.view)
            {
                const bool grid = browser.Grid();
                ImGui::SetCursorScreenPos(ImVec2(right, origin.y));
                if (IconButton("##grid", IconRef(Icon::Grid), "Grid", iconW, grid ? t.color.accent : 0))
                    browser.view->Pick(0);
                ImGui::SetCursorScreenPos(ImVec2(right + iconW + t.space.xs, origin.y));
                if (IconButton("##list", IconRef(Icon::List), "List", iconW, grid ? 0 : t.color.accent))
                    browser.view->Pick(1);
            }
            right -= gap + sortW;
            if (browser.sort)
            {
                int index = browser.sort->Index();
                ImGui::SetCursorScreenPos(ImVec2(right, origin.y));
                if (DropdownField("##sort", &index, browser.sort->Options(), sortW, "Sort"))
                    browser.sort->Pick(index);
            }
            if (showW > 0.0f)
            {
                right -= gap + showW;
                int index = browser.show->Index();
                // The funnel lights up while the list is filtered.
                ImGui::SetCursorScreenPos(ImVec2(right, origin.y));
                if (DropdownField("##show", &index, showNames.data(), static_cast<int>(showNames.size()), showW, "Show",
                        IconRef(Icon::Filter), index > 0 ? t.color.accent : 0))
                    browser.show->Pick(index);
            }
            right -= t.space.md + countW;
            if (counted)
                DrawString(ImGui::GetWindowDrawList(), t.type.small,
                    ImVec2(right, TextTopForCentre(t.type.small, origin.y + height * 0.5f)), t.color.inkFaint, count.c_str());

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
        bool DrawCell(Browser& browser, int index, ImVec2 min, ImVec2 size, ImDrawList* dl, bool wide, bool& run)
        {
            const Theme& t = T();
            const browse::Entry& entry = browser.Entries()[static_cast<size_t>(index)];
            const panels::IdScope scope(IdOf(entry));
            const Pressed hit = Hit("##cell", min, size);
            const ImVec2 max(min.x + size.x, min.y + size.y);
            dl->ChannelsSetCurrent(0);
            const float lift = DrawState(dl, hit.id, min, max, hit.hovered, browser.Selected() == index, t.radius.md);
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
            if (!entry.detail.empty())
            {
                const float used = std::min(MeasureText(t.type.micro, entry.detail.c_str()).x, room);
                const float midY = nameY + static_cast<float>(name.size()) * t.type.small * NameLeading + t.space.xs +
                                   t.type.micro * NameLeading * 0.5f;
                DrawStringClipped(dl, t.type.micro,
                    ImVec2(min.x + t.space.sm + (room - used) * 0.5f, TextTopForCentre(t.type.micro, midY)), t.color.inkFaint,
                    entry.detail.c_str(), room);
            }
            run = run || hit.twice || hit.keyed;
            // The ring picks what it lands on, like the pad does.
            return hit.clicked || hit.twice || hit.keyed || (hit.focused && browser.Selected() != index);
        }

        // One list row: art, name, category chip, then a column per number on the right.
        bool DrawListRow(Browser& browser, int index, ImVec2 min, ImVec2 size, ImDrawList* dl, bool wide, bool& run)
        {
            const Theme& t = T();
            const browse::Entry& entry = browser.Entries()[static_cast<size_t>(index)];
            const panels::IdScope scope(IdOf(entry));
            const Pressed hit = Hit("##row", min, size);
            const ImVec2 max(min.x + size.x, min.y + size.y);
            const float midY = (min.y + max.y) * 0.5f;
            dl->ChannelsSetCurrent(0);
            const float lift = DrawState(dl, hit.id, min, max, hit.hovered, browser.Selected() == index, t.radius.md);
            const float art = Px(RowArt);
            const float artW = wide ? std::round(art * RowArtWide) : art;
            const ImVec2 artMin(min.x + t.space.sm, std::round(midY - art * 0.5f));
            const ImVec2 artMax(artMin.x + artW, artMin.y + art);
            dl->ChannelsSetCurrent(1);
            if (wide)
                DrawGameArt(browser, entry, artMin, artMax, dl, lift, 1.0f, true);
            else
                DrawArt(browser, entry, artMin, artMax, dl, lift, 1.0f);
            dl->ChannelsSetCurrent(0);

            // The name gets its room first. The category chip goes when it doesn't fit, then columns from the left.
            // Grouped, the heading over the rows already names the category.
            const float nameX = artMax.x + t.space.md;
            const float columnW = Px(ColumnWidth);
            const browse::Category* category = CategoryOf(browser, entry.category);
            const float chipW = category ? CategoryChipWidth(*category, false) : 0.0f;
            const float room = max.x - t.space.md - nameX;
            const float nameFull = MeasureText(t.type.body, entry.name.c_str(), nullptr, TextWeight::Medium).x;
            const float nameNeed = std::min(nameFull, Px(180));
            size_t columns = std::min(browser.columns.size(), entry.values.size());
            // The detail is a quiet tag after the name's room. It outlasts the chip and the columns, since it's often
            // the entry's state.
            const float tagW = entry.detail.empty() ? 0.0f
                                                    : std::min(MeasureText(t.type.micro, entry.detail.c_str(), nullptr, TextWeight::Semibold).x +
                                                                   t.space.sm * 2.0f,
                                                          Px(TagWidth));
            const auto used = [&](size_t count, bool chip) {
                return static_cast<float>(count) * columnW + (chip && category ? chipW + t.space.md : 0.0f) +
                       (tagW > 0.0f ? tagW + t.space.md : 0.0f);
            };
            // Only under All of several categories. With one picked, every row's chip would say the same.
            bool chip = category != nullptr && !browser.Grouped() && browser.categories.size() > 1 && browser.Category() < 0;
            if (used(columns, chip) + nameFull > room)
                chip = false;
            while (columns > 0 && used(columns, chip) + nameNeed > room)
                --columns;

            float right = max.x - t.space.md;
            const size_t firstColumn = std::min(browser.columns.size(), entry.values.size()) - columns;
            for (size_t i = firstColumn + columns; i-- > firstColumn;)
            {
                const std::string value = browser.Format(static_cast<int>(i), entry.values[i]);
                const float width = std::min(MeasureText(t.type.small, value.c_str()).x, columnW - t.space.sm);
                DrawStringClipped(dl, t.type.small, ImVec2(right - width, TextTopForCentre(t.type.small, midY)),
                    t.color.inkMute, value.c_str(), columnW - t.space.sm);
                right -= columnW;
            }

            if (chip)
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
                    entry.detail.c_str(), tagW - t.space.sm * 2.0f, TextWeight::Semibold);
                right = tagMin.x - t.space.md;
            }

            if (const float nameW = right - nameX; nameW > 0.0f)
            {
                // A name too long for one line takes two smaller ones.
                const float type = nameFull <= nameW ? t.type.body : t.type.small;
                const auto lines = Wrapped(entry.name, type, TextWeight::Medium, nameW, 2);
                DrawLines(dl, lines, type, TextWeight::Medium,
                    ImVec2(nameX, midY - static_cast<float>(lines.size()) * type * NameLeading * 0.5f), nameW, false, t.color.ink);
            }
            run = run || hit.twice || hit.keyed;
            return hit.clicked || hit.twice || hit.keyed || (hit.focused && browser.Selected() != index);
        }

        // Only the cells on screen are drawn. Art goes on its own channel so the font and art textures don't
        // alternate. True when an entry was asked to run, by a double click or Enter.
        bool DrawEntries(Browser& browser, ImVec2 size, bool wide)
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
                                                          (entry.detail.empty() ? 0.0f : CellDetailHeight()));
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
            dl->ChannelsSplit(2);
            const auto start = std::lower_bound(lines.begin(), lines.end(), from,
                [](const Line& line, float y) { return line.y + line.height <= y; });
            for (auto line = start; line != lines.end() && line->y < to; ++line)
            {
                const float left = origin.x + inset + static_cast<float>(line->column) * (cellW + gap);
                const float cellY = origin.y + line->y + (line->heading ? headingH : 0.0f);
                const ImVec2 cell(cellW, line->height - (line->heading ? headingH : 0.0f));
                if (line->heading)
                {
                    dl->ChannelsSetCurrent(0);
                    ImGui::SetCursorScreenPos(ImVec2(left + t.space.xs, origin.y + line->y));
                    Overline(browser.GroupOf(shown[line->first]).c_str());
                }
                for (size_t i = 0; i < line->count; ++i)
                {
                    const int index = shown[line->first + i];
                    const ImVec2 min(left + static_cast<float>(i) * (cellW + gap), cellY);
                    if (grid ? DrawCell(browser, index, min, cell, dl, wide, run) : DrawListRow(browser, index, min, cell, dl, wide, run))
                        browser.Select(index);
                }
            }
            dl->ChannelsMerge();

            ImGui::SetCursorScreenPos(origin);
            ImGui::Dummy(ImVec2(width, std::max(0.0f, bottom - below)));

            if (shown.empty())
            {
                ImGui::SetCursorScreenPos(origin);
                if (const std::string why = browser.Blocked(); !why.empty())
                    EmptyState(icons::Lock, "Locked", why.c_str());
                else if (browser.Entries().empty())
                    EmptyState(icons::Info, "Nothing here yet", "The list hasn't come in from the game yet.");
                // One press for the search, the category and the filter, the same as Clear on a pad.
                else if (EmptyState(icons::Search, "Nothing matches", "Try a shorter word, or pick All.", "Show Everything"))
                    browser.ClearFilters();
            }

            OverlayScrollbar();
            ImGui::EndChild();
            return run;
        }

        void DrawLock(const std::string& reason, float width)
        {
            const Theme& t = T();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float glyph = t.type.body * 1.2f;
            const float textW = width - t.space.md * 3.0f - glyph;
            const float height = std::max(glyph, WrappedTextHeight(reason.c_str(), t.type.small, textW)) + t.space.md * 2.0f;
            const ImVec2 min = ImGui::GetCursorScreenPos();
            const ImVec2 max(min.x + width, min.y + height);
            dl->AddRectFilled(min, max, Col::White(0.035f), t.radius.md);
            dl->AddRect(min, max, t.color.strokeSoft, t.radius.md, 0, 1.0f);
            DrawIconRef(dl, icons::Lock, ImVec2(min.x + t.space.md + glyph * 0.5f, min.y + t.space.md + glyph * 0.5f), glyph,
                t.color.inkFaint);
            WrappedText(dl, reason.c_str(), t.type.small, ImVec2(min.x + t.space.md * 2.0f + glyph, min.y + t.space.md), textW,
                t.color.inkMute);
            ImGui::Dummy(ImVec2(width, height));
        }

        // One number: its name small, the value under it.
        void DrawStat(ImDrawList* dl, const std::string& name, const std::string& value, ImVec2 min, ImVec2 size)
        {
            const Theme& t = T();
            const ImVec2 max(min.x + size.x, min.y + size.y);
            dl->AddRectFilled(min, max, Col::White(0.035f), t.radius.md);
            dl->AddRect(min, max, t.color.strokeSoft, t.radius.md, 0, 1.0f);
            const float room = size.x - t.space.md * 2.0f;
            const float x = min.x + t.space.md;
            const float midY = (min.y + max.y) * 0.5f;
            DrawStringClipped(dl, t.type.micro, ImVec2(x, TextTopForCentre(t.type.micro, midY - t.type.h2 * 0.65f)),
                t.color.inkFaint, name.c_str(), room);
            DrawStringClipped(dl, t.type.h2,
                ImVec2(x, TextTopForCentre(t.type.h2, midY + t.type.micro * 0.7f, TextWeight::Semibold)), t.color.ink,
                value.c_str(), room, TextWeight::Semibold);
        }

        // Two to a row. One left over takes the whole row, and so does one that half a row is too narrow for.
        void DrawStats(Browser& browser, const browse::Entry& entry, float width)
        {
            const Theme& t = T();
            const size_t count = std::min(browser.columns.size(), entry.values.size());
            if (count == 0)
                return;
            const float gap = t.space.sm;
            const float half = std::floor((width - gap) * 0.5f);
            const float height = std::round(t.type.micro + t.type.h2 + t.space.xs + t.space.sm * 2.0f + Px(4.0f));
            std::vector<std::string> values;
            std::vector<bool> narrow;
            for (size_t i = 0; i < count; ++i)
            {
                values.push_back(browser.Format(static_cast<int>(i), entry.values[i]));
                const float valueW = MeasureText(t.type.h2, values[i].c_str(), nullptr, TextWeight::Semibold).x;
                const float nameW = MeasureText(t.type.micro, browser.columns[i].name.c_str()).x;
                narrow.push_back(std::max(valueW, nameW) + t.space.md * 2.0f <= half);
            }
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            float y = 0.0f;
            for (size_t i = 0; i < count;)
            {
                const bool two = i + 1 < count && narrow[i] && narrow[i + 1];
                const ImVec2 min(origin.x, origin.y + y);
                DrawStat(ImGui::GetWindowDrawList(), browser.columns[i].name, values[i], min, ImVec2(two ? half : width, height));
                if (two)
                    DrawStat(ImGui::GetWindowDrawList(), browser.columns[i + 1].name, values[i + 1],
                        ImVec2(min.x + width - half, min.y), ImVec2(half, height));
                i += two ? 2 : 1;
                y += height + gap;
            }
            ImGui::Dummy(ImVec2(width, y - gap));
        }

        // A choice for the whole list, like where a given item goes, on one line over the buttons it changes: its name
        // on the left and the choice on the right. Segments when every option fits beside the name, so one click
        // changes it, and a list when not. Its help shows when the pointer rests on the line.
        void DrawPick(xt::Choice& pick, float width)
        {
            const Theme& t = T();
            pick.Sync();
            if ((pick.hidden && pick.hidden()) || pick.Options().empty())
                return;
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
            const bool changed = segments ? SegmentedField("##pick", &index, names.data(), count)
                                          : DropdownField("##pick", &index, names.data(), count, controlW);
            if (!reason.empty())
                DimEnd(first, LockedAlpha);
            if (changed && reason.empty())
                pick.Pick(index);
            ImGui::SetCursorScreenPos(at);
            ImGui::Dummy(ImVec2(width, lineH));
            const std::string& tip = reason.empty() ? pick.Help() : reason;
            if (!tip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                Tooltip(tip.c_str());
        }

        // No scrollbar in the detail pane, since it takes room the text needs. The wheel scrolls, and a fade at either
        // edge of the current window says there's more.
        void ScrollFades(float pad)
        {
            const Theme& t = T();
            ImGuiWindow* w = ImGui::GetCurrentWindow();
            const float fade = Px(28.0f);
            const ImRect r = w->InnerRect;
            ImDrawList* fl = w->DrawList;
            // The ground behind the panel darkens on the way down, so each edge fades to its own shade.
            const auto edge = [&](ImU32 ground, bool under) {
                const ImU32 solid = Col::Alpha(ground, 0.95f);
                const ImU32 clear = Col::Alpha(ground, 0.0f);
                const float left = r.Min.x + pad;
                const float right = r.Max.x - pad;
                if (under)
                    fl->AddRectFilledMultiColor(ImVec2(left, r.Max.y - fade), ImVec2(right, r.Max.y), clear, clear, solid, solid);
                else
                    fl->AddRectFilledMultiColor(ImVec2(left, r.Min.y), ImVec2(right, r.Min.y + fade), solid, solid, clear, clear);
            };
            if (w->Scroll.y > 0.5f)
                edge(Col::Mix(t.color.surfaceAlt, t.color.card, 0.5f), false);
            if (w->Scroll.y < w->ScrollMax.y - 0.5f)
                edge(Col::Mix(t.color.surfaceAlt, t.color.veil, 0.4f), true);
        }

        // The selected entry: big art, name, detail, category, the numbers, the about text, then what it can do.
        void DrawDetail(Browser& browser, ImVec2 size, bool wide, RowDrawer row, ButtonDrawer button, RowsDrawer more)
        {
            const Theme& t = T();
            const ImVec2 min = ImGui::GetCursorScreenPos();
            GlassRect(ImGui::GetWindowDrawList(), min, ImVec2(min.x + size.x, min.y + size.y), t.radius.lg);
            const browse::Entry* entry = browser.SelectedEntry();
            if (!entry)
            {
                ImGui::BeginChild("##detail", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
                const std::string why = browser.Blocked();
                const std::string& help = browser.Help();
                if (!why.empty())
                    EmptyState(icons::Lock, "Locked", why.c_str());
                else
                    EmptyState(IconRef(Icon::Package), "Pick something first",
                        help.empty() ? "Its picture, numbers and actions show here." : help.c_str());
                ImGui::EndChild();
                return;
            }
            // The actions stay pinned to the bottom and the rest scrolls above them, so they're never cut off. Their
            // height is last frame's, measured as they're drawn.
            ImGuiStorage* store = ImGui::GetStateStorage();
            const ImGuiID actionsKey = ImGui::GetID("##detailactionsheight");
            const float actionsNeed = store->GetFloat(actionsKey, Px(140.0f));
            // The entry's own rows wait behind More, as they do on a pad, so the picture and the text keep their room.
            // Open, they take all but the name.
            const ImGuiID moreKey = ImGui::GetID("##detailmore");
            bool moreOpen = store->GetBool(moreKey, false);
            const float actionsH = std::min(actionsNeed, moreOpen ? size.y - Px(96.0f) : size.y * 0.66f);
            // An entry with many rows of its own scrolls them under its actions. Each entry starts at the top, where
            // its main action is.
            const bool actionsScroll = actionsNeed > actionsH + 0.5f;
            const ImGuiID shownKey = ImGui::GetID("##detailentry");
            const bool another = store->GetInt(shownKey, 0) != IdOf(*entry);
            store->SetInt(shownKey, IdOf(*entry));
            ImGui::BeginChild("##detail", ImVec2(size.x, size.y - actionsH), ImGuiChildFlags_None,
                ImGuiWindowFlags_NoScrollbar);

            const float pad = t.space.lg;
            const float inner = size.x - pad * 2.0f;
            ImGui::Indent(pad);
            PushColumnWidth(inner);
            ImGui::SetCursorPosY(pad);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const std::string locked = browser.Locked();

            const browse::Category* category = browser.categories.size() > 1 ? CategoryOf(browser, entry->category) : nullptr;
            const auto gapBelow = [](float height) {
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y + height);
            };
            // A stage the width of the text, so the picture shares its edges. Smaller on a short window, so the numbers
            // stay in view, and never so tall that the name under it sits in the fade at the bottom.
            const float stageRoom = ImGui::GetContentRegionAvail().y;
            const float stage = std::round(std::min({Px(DetailStage), stageRoom * 0.38f,
                stageRoom - t.space.md - t.type.cardTitle * NameLeading - Px(28.0f)}));
            // A sliver of a picture says nothing, so it goes when there's no room for a real one.
            if (stage >= Px(64.0f))
            {
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const ImVec2 end(at.x + inner, at.y + stage);
                dl->AddRectFilled(at, end, Tone(ToneOf(browser, *entry)).soft, t.radius.md);
                dl->AddRect(at, end, t.color.strokeSoft, t.radius.md, 0, 1.0f);
                const float art = stage - t.space.md * 2.0f;
                const ImVec2 artMin(std::round(at.x + (inner - art) * 0.5f), at.y + t.space.md);
                const float alpha = locked.empty() ? 1.0f : LockedAlpha;
                // The stage is already the plate, so a game picture gets its whole width.
                if (wide)
                    DrawGameArt(browser, *entry, ImVec2(at.x + t.space.lg, at.y + t.space.md),
                        ImVec2(end.x - t.space.lg, end.y - t.space.md), dl, 0.0f, alpha, false);
                else
                    DrawArt(browser, *entry, artMin, ImVec2(artMin.x + art, artMin.y + art), dl, 0.0f, alpha);
                ImGui::Dummy(ImVec2(inner, stage));
                gapBelow(t.space.md);
            }
            {
                DisplayFace face;
                const auto lines = Wrapped(entry->name, t.type.cardTitle, TextWeight::Semibold, inner, TitleLines);
                DrawLines(dl, lines, t.type.cardTitle, TextWeight::Semibold, ImGui::GetCursorScreenPos(), inner, false,
                    t.color.ink);
                ImGui::Dummy(ImVec2(inner, static_cast<float>(lines.size()) * t.type.cardTitle * NameLeading));
            }
            // Not when the category's chip already says it.
            if (!entry->detail.empty() && !(category && category->name.starts_with(entry->detail)))
            {
                gapBelow(t.space.xs);
                WrappedText(dl, entry->detail.c_str(), t.type.small, ImGui::GetCursorScreenPos(), inner, t.color.inkMute,
                    TextWeight::Regular, NameLeading);
                ImGui::Dummy(ImVec2(inner, WrappedTextHeight(entry->detail.c_str(), t.type.small, inner, NameLeading)));
            }
            if (category)
            {
                gapBelow(t.space.sm);
                DrawCategoryChip(dl, *category, true, ImGui::GetCursorScreenPos(),
                    std::min(CategoryChipWidth(*category, true), inner));
                ImGui::Dummy(ImVec2(inner, CategoryChipHeight()));
            }
            gapBelow(t.space.lg);
            DrawStats(browser, *entry, inner);
            if (!entry->about.empty())
            {
                gapBelow(t.space.md);
                MutedWrapped(entry->about.c_str(), inner);
            }
            Spacer(pad);
            PopColumnWidth();
            ImGui::Unindent(pad);
            ScrollFades(pad);
            ImGui::EndChild();

            // Straight under the info, inside the panel.
            ImGui::SetCursorScreenPos(ImVec2(min.x, min.y + size.y - actionsH));
            const ImVec2 split = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(split.x + pad, split.y), ImVec2(split.x + size.x - pad, split.y),
                t.color.strokeSoft, 1.0f);
            ImGui::BeginChild("##detailactions", ImVec2(size.x, actionsH), ImGuiChildFlags_None,
                ImGuiWindowFlags_NoScrollbar | (actionsScroll ? 0 : ImGuiWindowFlags_NoScrollWithMouse));
            if (another)
                ImGui::SetScrollY(0.0f);
            ImGui::Indent(pad);
            PushColumnWidth(inner);
            const float top = ImGui::GetCursorPosY();
            Spacer(t.space.md);
            // The browser's own lock comes before the entry's, and says why where the buttons would be.
            const std::string blocked = browser.Blocked();
            if (!blocked.empty() || !locked.empty())
                DrawLock(blocked.empty() ? locked : blocked, inner);
            else
            {
                if (browser.amount)
                    row(browser.amount);
                // How many, then where or how, then the button that does it.
                for (xt::Choice* pick : browser.picks)
                    DrawPick(*pick, inner);
                if (!browser.picks.empty())
                    Spacer(t.space.xs);
                if (browser.run)
                    button(browser.run, inner);
                if (browser.runSecond)
                    button(browser.runSecond, inner);
            }
            // The entry's own rows come after its actions, as they do behind More on a pad. They lock themselves, so
            // they show for a locked entry too.
            if (const std::vector<Feature*> rows = browser.More(); !rows.empty())
            {
                Spacer(t.space.xs);
                DisclosureRow("More", &moreOpen);
                store->SetBool(moreKey, moreOpen);
                if (moreOpen && more)
                    more(rows);
                else if (moreOpen)
                    for (Feature* each : rows)
                        row(each);
            }
            Spacer(t.space.md);
            store->SetFloat(actionsKey, ImGui::GetCursorPosY() - top);
            PopColumnWidth();
            ImGui::Unindent(pad);
            if (actionsScroll)
                ScrollFades(pad);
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
    }

    float BrowserExtrasWidth(const Browser& browser, float room)
    {
        if (browser.extras.empty())
            return 0.0f;
        const float all = ExtrasWidth(browser);
        return all <= room ? all : ExtrasMenuWidth();
    }

    void DrawBrowserExtras(Browser& browser, float room, ButtonDrawer button)
    {
        if (browser.extras.empty())
            return;
        const Theme& t = T();
        const panels::IdScope scope(browser.Id());
        if (ExtrasWidth(browser) <= room)
        {
            for (size_t i = 0; i < browser.extras.size(); ++i)
            {
                if (i > 0)
                    ImGui::SameLine(0.0f, t.space.sm);
                button(browser.extras[i], ExtraWidth(browser.extras[i]));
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
            ran = button(browser.extras[i], plateW - pad * 2.0f) || ran;
        }
        if (ran)
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    void DrawBrowser(Browser& browser, ImVec2 size, RowDrawer row, ButtonDrawer button)
    {
        DrawBrowser(browser, size, row, button, nullptr);
    }

    void DrawBrowser(Browser& browser, ImVec2 size, RowDrawer row, ButtonDrawer button, RowsDrawer more)
    {
        const Theme& t = T();
        const panels::IdScope scope(browser.Id());
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ringOnList = false;
        const float detailW = Px(DetailWidth);
        const float listW = std::max(Px(CellWidth), size.x - detailW - t.space.lg);
        const bool over = ToolbarOverDetail(browser);
        if (over)
            ImGui::SetCursorScreenPos(ImVec2(origin.x + listW + t.space.lg, origin.y));
        DrawToolbar(browser, over ? detailW : size.x);
        Spacer(t.space.md);

        const float top = ImGui::GetCursorScreenPos().y;
        const float height = std::max(Px(120.0f), origin.y + size.y - top);
        const float listTop = over ? origin.y : top;
        ImGui::SetCursorScreenPos(ImVec2(origin.x, listTop));
        const bool wide = Textured(browser);
        const bool run = DrawEntries(browser, ImVec2(listW, height + top - listTop), wide);
        ImGui::SetCursorScreenPos(ImVec2(origin.x + listW + t.space.lg, top));
        DrawDetail(browser, ImVec2(detailW, height), wide, row, button, more);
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
