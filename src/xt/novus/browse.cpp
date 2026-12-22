#include "xt/novus/browse.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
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
#include "xt/ui/thumbs.h"

namespace xt::novus
{
    namespace
    {
        // In reference pixels.
        constexpr float CellWidth = 116.0f;
        constexpr float CellHeight = 132.0f;
        constexpr float CellArt = 80.0f;
        constexpr float RowHeight = 44.0f;
        constexpr float RowArt = 32.0f;
        constexpr float DetailWidth = 300.0f;
        constexpr float DetailArt = 128.0f;
        constexpr float ColumnWidth = 84.0f;
        constexpr float SortWidth = 176.0f;
        constexpr float MoreWidth = 136.0f;
        // The lane OverlayScrollbar answers to.
        constexpr float ScrollLane = 14.0f;
        // A locked entry's art and a locked control dim to this.
        constexpr float LockedAlpha = 0.45f;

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
            return static_cast<int>(entry.key ^ (entry.key >> 32));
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
            const browse::Category* category = CategoryOf(browser, entry.category);
            const std::string& symbol = !entry.symbol.empty() ? entry.symbol : category ? category->symbol : entry.symbol;
            const int first = DimBegin();
            DrawIconTile(dl, min, max, ToneOf(category), IconRef(look::Glyph(symbol)), T().radius.md, lift);
            if (alpha < 1.0f)
                DimEnd(first, alpha);
        }

        // The name over at most two lines, centred, breaking at a space. What's left past the second line is cut
        // short with an ellipsis.
        void DrawName(ImDrawList* dl, const std::string& name, ImVec2 top, float width, ImU32 col)
        {
            const Theme& t = T();
            const float size = t.type.small;
            const auto measure = [&](size_t from, size_t to) {
                return MeasureText(size, name.c_str() + from, name.c_str() + to, TextWeight::Medium).x;
            };
            size_t split = name.size();
            if (measure(0, name.size()) > width)
                for (size_t at = name.find(' '); at != std::string::npos && measure(0, at) <= width;
                     at = name.find(' ', at + 1))
                    split = at;
            const auto line = [&](size_t from, size_t to, float y) {
                const std::string text = name.substr(from, to - from);
                const float used = std::min(measure(from, to), width);
                DrawStringClipped(dl, size, ImVec2(top.x + (width - used) * 0.5f, y), col, text.c_str(), width,
                    TextWeight::Medium);
            };
            line(0, split, top.y);
            if (split < name.size())
                line(split + 1, name.size(), top.y + SmallLineHeight());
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

        Pressed Hit(const char* id, ImVec2 min, ImVec2 size)
        {
            ImGui::SetCursorScreenPos(min);
            Pressed result;
            result.id = ImGui::GetID(id);
            result.focused = focus::Item(result.id, min, ImVec2(min.x + size.x, min.y + size.y), focus::Kind::Body);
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
        void DrawToolbar(Browser& browser, float width)
        {
            const Theme& t = T();
            const float height = FieldHeight();
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float gap = t.space.sm;

            const float iconW = height;
            float sortW = Px(SortWidth);
            if (browser.sort && !browser.sort->Options().empty())
            {
                const std::vector<std::string>& options = browser.sort->Options();
                const int at = std::clamp(browser.sort->Index(), 0, static_cast<int>(options.size()) - 1);
                // Wide enough for the whole sort name, within reason.
                sortW = std::clamp(DropdownFieldWidth(options[static_cast<size_t>(at)].c_str()), sortW, Px(SortWidth * 1.5f));
            }
            const std::string count = std::format("{} shown", browser.Shown().size());
            const float countW = MeasureText(t.type.small, count.c_str()).x;
            const float rightW = countW + t.space.md + sortW + gap + iconW * 2.0f + t.space.xs;
            float room = width - rightW - t.space.lg;
            const float stripEnd = origin.x + room;

            const int categories = static_cast<int>(browser.categories.size());
            const auto nameOf = [&](int which) { return which < 0 ? std::string("All") : CategoryOf(browser, which)->name; };
            std::vector<float> widths;
            float total = 0.0f;
            for (int which = -1; which < categories; ++which)
            {
                widths.push_back(ChipWidth(nameOf(which), browser.CountIn(which)));
                total += widths.back() + gap;
            }
            if (total - gap > room)
                room -= Px(MoreWidth) + gap;

            float x = origin.x;
            std::vector<int> rest;
            for (int which = -1; which < categories; ++which)
            {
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
                    names.push_back(std::format("{}  {}", nameOf(rest[i]), browser.CountIn(rest[i])));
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
            right -= t.space.md + countW;
            DrawString(ImGui::GetWindowDrawList(), t.type.small,
                ImVec2(right, TextTopForCentre(t.type.small, origin.y + height * 0.5f)), t.color.inkFaint, count.c_str());

            ImGui::SetCursorScreenPos(origin);
            ImGui::Dummy(ImVec2(width, height));
        }

        // One grid cell: art on top, the name under it.
        bool DrawCell(Browser& browser, int index, ImVec2 min, ImVec2 size, ImDrawList* dl, bool& run)
        {
            const Theme& t = T();
            const browse::Entry& entry = browser.Entries()[static_cast<size_t>(index)];
            const panels::IdScope scope(IdOf(entry));
            const Pressed hit = Hit("##cell", min, size);
            const ImVec2 max(min.x + size.x, min.y + size.y);
            dl->ChannelsSetCurrent(0);
            const float lift = DrawState(dl, hit.id, min, max, hit.hovered, browser.Selected() == index, t.radius.md);
            const float art = Px(CellArt);
            const ImVec2 artMin(std::round((min.x + max.x - art) * 0.5f), min.y + t.space.sm);
            dl->ChannelsSetCurrent(1);
            const bool locked = browser.lock && !browser.lock(entry).empty();
            DrawArt(browser, entry, artMin, ImVec2(artMin.x + art, artMin.y + art), dl, lift, locked ? LockedAlpha : 1.0f);
            dl->ChannelsSetCurrent(0);
            // The same lock the controller layout puts on a locked cell.
            if (locked)
            {
                const float badge = Px(22.0f);
                const ImVec2 at(max.x - t.space.sm - badge * 0.5f, min.y + t.space.sm + badge * 0.5f);
                dl->AddCircleFilled(at, badge * 0.5f, Col::Alpha(t.color.surface, 0.9f));
                DrawIconCentred(dl, Icon::Lock, at, badge * 0.66f, t.color.warn, 1.2f);
            }
            DrawName(dl, entry.name, ImVec2(min.x + t.space.sm, artMin.y + art + t.space.sm), size.x - t.space.sm * 2.0f,
                t.color.ink);
            run = run || hit.twice || hit.keyed;
            // The ring picks what it lands on, like the pad does.
            return hit.clicked || hit.twice || hit.keyed || (hit.focused && browser.Selected() != index);
        }

        // One list row: art, name, category chip, then a column per number on the right.
        bool DrawListRow(Browser& browser, int index, ImVec2 min, ImVec2 size, ImDrawList* dl, bool& run)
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
            const ImVec2 artMin(min.x + t.space.sm, std::round(midY - art * 0.5f));
            dl->ChannelsSetCurrent(1);
            DrawArt(browser, entry, artMin, ImVec2(artMin.x + art, artMin.y + art), dl, lift, 1.0f);
            dl->ChannelsSetCurrent(0);

            // The name gets its room first. The category chip goes when it doesn't fit, then columns from the left.
            // Grouped, the heading over the rows already names the category.
            const float nameX = artMin.x + art + t.space.md;
            const float columnW = Px(ColumnWidth);
            const browse::Category* category = CategoryOf(browser, entry.category);
            const float chipW = category ? MeasureText(t.type.micro, category->name.c_str(), nullptr, TextWeight::Semibold).x +
                                               t.space.sm * 2.0f
                                         : 0.0f;
            const float room = max.x - t.space.md - nameX;
            const float nameNeed = std::min(MeasureText(t.type.body, entry.name.c_str(), nullptr, TextWeight::Medium).x, Px(180));
            size_t columns = std::min(browser.columns.size(), entry.values.size());
            const auto used = [&](size_t count, bool chip) {
                return static_cast<float>(count) * columnW + (chip && category ? chipW + t.space.md : 0.0f);
            };
            bool chip = category != nullptr && !browser.Grouped();
            if (used(columns, chip) + nameNeed > room)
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
                const ThemeTile& hue = Tone(ToneOf(category));
                const float chipH = t.type.micro + t.space.sm;
                const ImVec2 chipMin(right - chipW, std::round(midY - chipH * 0.5f));
                dl->AddRectFilled(chipMin, ImVec2(chipMin.x + chipW, chipMin.y + chipH), hue.soft, t.radius.pill);
                DrawString(dl, t.type.micro,
                    ImVec2(chipMin.x + t.space.sm, TextTopForCentre(t.type.micro, midY, TextWeight::Semibold)), hue.text,
                    category->name.c_str(), nullptr, TextWeight::Semibold);
                right = chipMin.x - t.space.md;
            }

            if (right > nameX)
                DrawStringClipped(dl, t.type.body, ImVec2(nameX, TextTopForCentre(t.type.body, midY, TextWeight::Medium)),
                    t.color.ink, entry.name.c_str(), right - nameX, TextWeight::Medium);
            run = run || hit.twice || hit.keyed;
            return hit.clicked || hit.twice || hit.keyed || (hit.focused && browser.Selected() != index);
        }

        // Only the cells on screen are drawn. Art goes on its own channel so the font and art textures don't
        // alternate. True when an entry was asked to run, by a double click or Enter.
        bool DrawEntries(Browser& browser, ImVec2 size)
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
            const ImVec2 cell(grid ? std::min(std::floor((width - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns)),
                                         Px(CellWidth * 1.3f))
                                   : width,
                grid ? Px(CellHeight) : Px(RowHeight));
            const float pitch = cell.y + (grid ? gap : t.space.xs);

            // Each line is a heading or a row of entries. A new group starts a new line, so its cells start a new
            // grid row.
            struct Line
            {
                float y = 0.0f;
                size_t first = 0;
                size_t count = 0;
                bool heading = false;
            };
            const bool grouped = browser.Grouped();
            const float headingH = OverlineHeight();
            std::vector<Line> lines;
            float bottom = 0.0f;
            for (size_t at = 0, column = 0; at < shown.size(); ++at)
            {
                const std::string& group = browser.GroupOf(shown[at]);
                if (grouped && (at == 0 || group != browser.GroupOf(shown[at - 1])))
                {
                    column = 0;
                    // Entries without a group still start their own row, just with no heading over it.
                    if (!group.empty())
                    {
                        lines.push_back({bottom, at, 0, true});
                        bottom += headingH;
                    }
                }
                if (column == 0)
                {
                    lines.push_back({bottom, at, 0, false});
                    bottom += pitch;
                }
                ++lines.back().count;
                column = (column + 1) % static_cast<size_t>(columns);
            }

            const ImVec2 origin = ImGui::GetCursorScreenPos();
            // A row past each end too, so the focus ring has somewhere to go.
            const float from = ImGui::GetScrollY() - pitch;
            const float to = ImGui::GetScrollY() + ImGui::GetWindowHeight() + pitch;

            // A grid whose cells hit their widest sits in the middle of the room it has.
            const float inset = grid ? std::max(0.0f, std::floor((width - static_cast<float>(columns) * (cell.x + gap) + gap) * 0.5f)) : 0.0f;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->ChannelsSplit(2);
            const auto start = std::lower_bound(lines.begin(), lines.end(), from,
                [&](const Line& line, float y) { return line.y + (line.heading ? headingH : pitch) <= y; });
            for (auto line = start; line != lines.end() && line->y < to; ++line)
            {
                if (line->heading)
                {
                    dl->ChannelsSetCurrent(0);
                    ImGui::SetCursorScreenPos(ImVec2(origin.x + inset + t.space.xs, origin.y + line->y));
                    Overline(browser.GroupOf(shown[line->first]).c_str());
                    continue;
                }
                for (size_t column = 0; column < line->count; ++column)
                {
                    const int index = shown[line->first + column];
                    const ImVec2 min(origin.x + inset + static_cast<float>(column) * (cell.x + gap), origin.y + line->y);
                    if (grid ? DrawCell(browser, index, min, cell, dl, run) : DrawListRow(browser, index, min, cell, dl, run))
                        browser.Select(index);
                }
            }
            dl->ChannelsMerge();

            ImGui::SetCursorScreenPos(origin);
            ImGui::Dummy(ImVec2(width, std::max(0.0f, bottom - (grid ? gap : t.space.xs))));

            if (shown.empty())
            {
                ImGui::SetCursorScreenPos(origin);
                if (browser.Entries().empty())
                    EmptyState(icons::Info, "Nothing here yet", "The list hasn't come in from the game yet.");
                else
                    EmptyState(icons::Search, "Nothing matches", "Try a shorter word, or pick All.");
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

        // The selected entry: big art, name, detail and category, the numbers, the about text, then what it can do.
        void DrawDetail(Browser& browser, ImVec2 size, RowDrawer row, ButtonDrawer button)
        {
            const Theme& t = T();
            const ImVec2 min = ImGui::GetCursorScreenPos();
            GlassRect(ImGui::GetWindowDrawList(), min, ImVec2(min.x + size.x, min.y + size.y), t.radius.lg);
            const browse::Entry* entry = browser.SelectedEntry();
            if (!entry)
            {
                ImGui::BeginChild("##detail", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
                EmptyState(IconRef(Icon::Package), "Pick something first", "Its picture, numbers and actions show here.");
                ImGui::EndChild();
                return;
            }
            // The actions stay pinned to the bottom and the rest scrolls above them, so they're never cut off. Their
            // height is last frame's, measured as they're drawn.
            ImGuiStorage* store = ImGui::GetStateStorage();
            const ImGuiID actionsKey = ImGui::GetID("##detailactionsheight");
            const float actionsH = std::min(store->GetFloat(actionsKey, Px(140.0f)), size.y * 0.6f);
            ImGui::BeginChild("##detail", ImVec2(size.x, size.y - actionsH), ImGuiChildFlags_None,
                ImGuiWindowFlags_NoScrollbar);

            const float pad = t.space.lg;
            const float inner = size.x - pad * 2.0f;
            ImGui::Indent(pad);
            PushColumnWidth(inner);
            Spacer(pad);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const std::string locked = browser.Locked();

            // Smaller on a short window, so the numbers stay in view.
            const float art = std::min(Px(DetailArt), ImGui::GetContentRegionAvail().y * 0.4f);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const ImVec2 artMin(std::round(at.x + (inner - art) * 0.5f), at.y);
            DrawArt(browser, *entry, artMin, ImVec2(artMin.x + art, artMin.y + art), dl, 0.0f,
                locked.empty() ? 1.0f : LockedAlpha);
            ImGui::Dummy(ImVec2(inner, art));
            Spacer(t.space.md);

            {
                DisplayFace face;
                const ImVec2 nameAt = ImGui::GetCursorScreenPos();
                DrawStringClipped(dl, t.type.cardTitle, nameAt, t.color.ink, entry->name.c_str(), inner, TextWeight::Semibold);
                ImGui::Dummy(ImVec2(inner, MeasureText(t.type.cardTitle, "H", nullptr, TextWeight::Semibold).y));
            }
            {
                // The category only when the detail doesn't already say it, like the controller layout's strip.
                std::string line = entry->detail;
                if (const browse::Category* category = CategoryOf(browser, entry->category))
                {
                    if (line.empty())
                        line = category->name;
                    else if (category->name.rfind(line, 0) != 0)
                        line += "  \xC2\xB7  " + category->name;
                }
                if (!line.empty())
                {
                    DrawStringClipped(dl, t.type.small, ImGui::GetCursorScreenPos(), t.color.inkMute, line.c_str(), inner);
                    ImGui::Dummy(ImVec2(inner, SmallLineHeight()));
                }
            }
            Spacer(t.space.md);

            for (size_t i = 0; i < browser.columns.size() && i < entry->values.size(); ++i)
            {
                const std::string value = browser.Format(static_cast<int>(i), entry->values[i]);
                KeyValue(browser.columns[i].name.c_str(), value.c_str());
            }
            if (!entry->about.empty())
            {
                Spacer(t.space.sm);
                MutedWrapped(entry->about.c_str(), inner);
            }
            Spacer(pad);
            PopColumnWidth();
            ImGui::Unindent(pad);
            // No scrollbar, since it takes room the text needs. The wheel scrolls, and a fade at either edge says
            // there's more.
            {
                ImGuiWindow* w = ImGui::GetCurrentWindow();
                const float fade = Px(28.0f);
                const ImRect r = w->InnerRect;
                ImDrawList* fl = w->DrawList;
                const ImU32 solid = Col::Alpha(t.color.card, 0.95f);
                const ImU32 clear = Col::Alpha(t.color.card, 0.0f);
                if (w->Scroll.y > 0.5f)
                    fl->AddRectFilledMultiColor(r.Min, ImVec2(r.Max.x, r.Min.y + fade), solid, solid, clear, clear);
                if (w->Scroll.y < w->ScrollMax.y - 0.5f)
                    fl->AddRectFilledMultiColor(ImVec2(r.Min.x, r.Max.y - fade), r.Max, clear, clear, solid, solid);
            }
            ImGui::EndChild();

            // Straight under the info, inside the panel.
            ImGui::SetCursorScreenPos(ImVec2(min.x, min.y + size.y - actionsH));
            const ImVec2 split = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(split.x + pad, split.y), ImVec2(split.x + size.x - pad, split.y),
                t.color.strokeSoft, 1.0f);
            ImGui::BeginChild("##detailactions", ImVec2(size.x, actionsH), ImGuiChildFlags_None,
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            ImGui::Indent(pad);
            PushColumnWidth(inner);
            const float top = ImGui::GetCursorPosY();
            Spacer(t.space.md);
            if (!locked.empty())
                DrawLock(locked, inner);
            else
            {
                if (browser.amount)
                    row(browser.amount);
                if (browser.run)
                    button(browser.run, inner);
                if (browser.runSecond)
                    button(browser.runSecond, inner);
            }
            Spacer(t.space.md);
            store->SetFloat(actionsKey, ImGui::GetCursorPosY() - top);
            PopColumnWidth();
            ImGui::Unindent(pad);
            ImGui::EndChild();
        }
    }

    void DrawBrowser(Browser& browser, ImVec2 size, RowDrawer row, ButtonDrawer button)
    {
        const Theme& t = T();
        const panels::IdScope scope(browser.Id());
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        DrawToolbar(browser, size.x);
        Spacer(t.space.md);

        const float top = ImGui::GetCursorScreenPos().y;
        const float height = std::max(Px(120.0f), origin.y + size.y - top);
        const float detailW = Px(DetailWidth);
        const float listW = std::max(Px(CellWidth), size.x - detailW - t.space.lg);
        ImGui::SetCursorScreenPos(ImVec2(origin.x, top));
        const bool run = DrawEntries(browser, ImVec2(listW, height));
        ImGui::SetCursorScreenPos(ImVec2(origin.x + listW + t.space.lg, top));
        DrawDetail(browser, ImVec2(detailW, height), row, button);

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
        if (ConfirmModal("##run", primary->Label().c_str(), primary->confirm.c_str(), primary->Label().c_str(), true) ==
            ModalResult::Confirm)
            primary->Press();
    }
}
