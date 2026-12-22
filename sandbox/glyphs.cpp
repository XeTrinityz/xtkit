#include "glyphs.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "xt/core/log.h"
#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/novus/icons.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"

namespace sandbox::glyphs
{
    namespace
    {
        using xt::novus::IconNames;

        std::vector<std::string> Groups()
        {
            std::vector<std::string> groups;
            for (const auto& each : IconNames())
                if (std::find(groups.begin(), groups.end(), each.group) == groups.end())
                    groups.emplace_back(each.group);
            return groups;
        }

        bool Copy(const std::string& text)
        {
            if (!OpenClipboard(nullptr))
                return false;
            EmptyClipboard();
            HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
            if (memory)
            {
                memcpy(GlobalLock(memory), text.c_str(), text.size() + 1);
                GlobalUnlock(memory);
                SetClipboardData(CF_TEXT, memory);
            }
            CloseClipboard();
            return memory != nullptr;
        }
    }

    void AddPage()
    {
        using namespace xt;
        auto& page = catalog::AddPage("Glyphs", "grid");
        auto* gallery = catalog::Make<Browser>("glyphs.all", "Glyphs", "Every glyph the kit draws.");
        const char* tones[] = {"blue", "cyan", "amber", "purple", "emerald", "rose"};
        const auto groups = Groups();
        // Each group shows its first glyph on its tile.
        for (size_t i = 0; i < groups.size(); ++i)
        {
            std::string first;
            for (const auto& each : IconNames())
                if (each.group == groups[i] && first.empty())
                    first = each.name;
            gallery->categories.push_back({groups[i], first, tones[i % std::size(tones)]});
        }
        gallery->primary = {"Copy Name",
            [](const browse::Entry& entry, int) {
                log::Info("sandbox: glyph {}", entry.name);
                return Copy(entry.name) ? std::string("Copied") : std::string("Couldn't copy");
            },
            1, "", "For a page or a section's Look."};
        std::vector<browse::Entry> list;
        uint64_t key = 1;
        for (const auto& each : IconNames())
        {
            browse::Entry entry;
            entry.key = key++;
            entry.name = each.name;
            entry.symbol = each.name;
            entry.detail = std::string(each.group);
            entry.category = static_cast<int>(std::find(groups.begin(), groups.end(), each.group) - groups.begin());
            list.push_back(std::move(entry));
        }
        gallery->Set(std::move(list));
        catalog::AddBrowser(page, "All", gallery);
    }

    void DrawSheet(ImDrawList* draw, ImVec2 screen)
    {
        using namespace xt::novus;
        const ImU32 ink = IM_COL32(240, 245, 252, 255);
        const ImU32 faint = IM_COL32(127, 147, 179, 255);
        draw->AddRectFilled(ImVec2(0, 0), screen, IM_COL32(10, 19, 34, 255));
        ImFont* font = render::Fonts::At(14, render::Weight::Medium);
        ImFont* heading = render::Fonts::At(18, render::Weight::SemiBold, render::Face::Display);
        const float cell = 120;
        const float glyph = 40;
        const float margin = 32;
        const int across = std::max(1, static_cast<int>((screen.x - margin * 2) / cell));
        float y = margin;
        draw->AddText(heading, 26, ImVec2(margin, y), ink, "xtkit glyphs");
        y += 48;
        for (const auto& group : Groups())
        {
            draw->AddText(heading, 18, ImVec2(margin, y), faint, group.c_str());
            y += 30;
            int column = 0;
            for (const auto& each : IconNames())
            {
                if (each.group != group)
                    continue;
                const float x = margin + static_cast<float>(column) * cell;
                draw->AddRectFilled(ImVec2(x, y), ImVec2(x + cell - 8, y + 92), IM_COL32(255, 255, 255, 12), 10);
                DrawIconCentred(draw, each.icon, ImVec2(x + (cell - 8) * 0.5f, y + 36), glyph, ink);
                const std::string name(each.name);
                const ImVec2 size = font->CalcTextSizeA(13, FLT_MAX, 0, name.c_str());
                draw->AddText(font, 13, ImVec2(std::round(x + (cell - 8 - size.x) * 0.5f), y + 68), faint, name.c_str());
                if (++column == across)
                {
                    column = 0;
                    y += 100;
                }
            }
            if (column)
                y += 100;
            y += 12;
        }
    }
}
