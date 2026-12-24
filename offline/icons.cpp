#include "scene.h"

#include <algorithm>
#include <string>
#include <vector>

#include "stage.h"
#include "xt/novus/color.h"
#include "xt/novus/icons.h"
#include "xt/novus/prompts.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"

namespace offline
{
    using namespace stage;

    namespace
    {
        constexpr int Columns = 10;
        constexpr int Rows = 6;
        constexpr ImVec2 Cell(150, 170);

        void Backing(ImDrawList* dl, ImU32 colour)
        {
            dl->AddRectFilled(ImVec2(0, 0), ImGui::GetIO().DisplaySize, colour);
        }

        // Each glyph big over its name, with the sizes the menu mostly draws it at in between.
        void Large(size_t page, ImU32 back, ImU32 ink)
        {
            ImDrawList* dl = ImGui::GetForegroundDrawList();
            Backing(dl, back);
            ImFont* font = xt::novus::render::Fonts::At(13, xt::novus::render::Weight::Medium, xt::novus::render::Face::Body);
            const auto names = xt::novus::IconNames();
            const size_t first = page * Columns * Rows;
            for (size_t i = first; i < std::min(names.size(), first + Columns * Rows); ++i)
            {
                const auto at = static_cast<int>(i - first);
                const ImVec2 min(static_cast<float>(at % Columns) * Cell.x, static_cast<float>(at / Columns) * Cell.y);
                // Just off whole pixels. The renderer here draws a pixel twice when its middle is right on the edge between
                // two triangles, which a GPU never does.
                xt::novus::DrawIcon(dl, names[i].icon, ImVec2(min.x + 27.013f, min.y + 6.007f), 96, ink);
                float x = min.x + 30;
                for (const float size : {14.0f, 18.0f, 24.0f})
                {
                    xt::novus::DrawIconCentred(dl, names[i].icon, ImVec2(x + size * 0.5f, min.y + 122), size, ink);
                    x += size + 16;
                }
                const std::string name(names[i].name);
                const float width = font->CalcTextSizeA(13, FLT_MAX, 0, name.c_str()).x;
                dl->AddText(font, 13, ImVec2(min.x + (Cell.x - width) * 0.5f, min.y + 142), ink, name.c_str());
            }
        }

        // The whole set at the menu's own sizes, in gallery order.
        void Small(float scale, float weight)
        {
            ImDrawList* dl = ImGui::GetForegroundDrawList();
            Backing(dl, xt::novus::T().color.surface);
            const auto names = xt::novus::IconNames();
            for (size_t i = 0; i < names.size(); ++i)
            {
                float x = static_cast<float>(i % 12) * 100 + 8;
                for (const float size : {12.0f, 14.0f, 18.0f, 22.0f})
                {
                    xt::novus::DrawIconCentred(dl, names[i].icon,
                        ImVec2((x + size * 0.5f) * scale, (static_cast<float>(i / 12) * 30 + 15) * scale), size * scale,
                        xt::novus::T().color.ink, weight);
                    x += size + 6;
                }
            }
        }

        // Every prompt for each device at the menu's sizes and big, then the free camera's.
        void Prompts(float alpha)
        {
            namespace prompts = xt::novus::prompts;
            ImDrawList* dl = ImGui::GetForegroundDrawList();
            Backing(dl, xt::novus::T().color.surface);
            float y = 40;
            for (const auto device : {xt::input::Device::Keyboard, xt::input::Device::Xbox, xt::input::Device::PlayStation})
                for (const float height : {22.0f, 28.0f, 72.0f})
                {
                    float x = 20;
                    for (int hint = 0; hint <= static_cast<int>(prompts::Hint::Open); ++hint)
                    {
                        // The whole of Tabs is these two already.
                        if (height > 30 && hint == static_cast<int>(prompts::Hint::Tabs))
                            continue;
                        const float width =
                            prompts::DrawHint(dl, device, static_cast<prompts::Hint>(hint), ImVec2(x, y), height, alpha);
                        x += width > 0 ? width + height * 0.4f : 0;
                    }
                    y += height + 26;
                }
            for (const float height : {18.0f, 22.0f, 72.0f})
            {
                float x = 20;
                for (int hint = static_cast<int>(prompts::Hint::LeftClick); hint <= static_cast<int>(prompts::Hint::Wheel); ++hint)
                    x += prompts::DrawHint(dl, xt::input::Device::Keyboard, static_cast<prompts::Hint>(hint), ImVec2(x, y), height,
                             alpha) + height * 0.6f;
                if (height < 30)
                    prompts::DrawRow(dl,
                        {{prompts::Hint::Select, "Select", true}, {prompts::Hint::LeftClick, "Pick"}, {prompts::Hint::DoubleClick, "Give"}, {prompts::Hint::RightClick, "Options"},
                            {prompts::Hint::MiddleClick, "Look around"}, {prompts::Hint::Wheel, "Scroll"}, {prompts::Hint::Open, "Menu"}},
                        ImVec2(300, y), height, 14, false, alpha);
                y += height * 0.5f + 46;
            }
        }

        void Icons()
        {
            open = false;
            const auto& color = xt::novus::T().color;
            Size(static_cast<int>(Cell.x) * Columns, static_cast<int>(Cell.y) * Rows);
            Steps(2);
            const size_t pages = (xt::novus::IconNames().size() + Columns * Rows - 1) / (Columns * Rows);
            for (size_t page = 0; page < pages; ++page)
            {
                const std::string number = std::to_string(page + 1);
                eachFrame = [&] { Large(page, color.surface, color.ink); };
                Shot("large-" + number);
                eachFrame = [&] { Large(page, color.surface, xt::novus::Col::Alpha(color.ink, 0.4f)); };
                Shot("faint-" + number);
                eachFrame = [&] { Large(page, IM_COL32(236, 240, 246, 255), IM_COL32(20, 34, 61, 255)); };
                Shot("light-" + number);
            }
            for (const int scale : {1, 2})
            {
                Size(1200 * scale, 420 * scale);
                eachFrame = [&] { Small(static_cast<float>(scale), 1.0f); };
                Shot(scale == 1 ? "small" : "small-4k");
                // The heaviest the menu draws them.
                eachFrame = [&] { Small(static_cast<float>(scale), 1.4f); };
                Shot(scale == 1 ? "small-heavy" : "small-heavy-4k");
            }
            // For the rows, which go by the device in use.
            desk = true;
            Size(1500, 860);
            for (const float alpha : {1.0f, 0.6f, 0.4f})
            {
                eachFrame = [&] { Prompts(alpha); };
                Shot(alpha == 1.0f ? "prompts" : alpha > 0.5f ? "prompts-60" : "prompts-faint");
            }
            desk = false;
            Size(700, 80);
            Steps(5);
            eachFrame = [] {
                namespace prompts = xt::novus::prompts;
                ImDrawList* dl = ImGui::GetForegroundDrawList();
                Backing(dl, xt::novus::T().color.surface);
                const std::vector<prompts::Prompt> row = {{prompts::Hint::Move, "Move"}, {prompts::Hint::Select, "Select", true},
                    {prompts::Hint::LeftClick, "Pick"}, {prompts::Hint::Back, "Back"}, {prompts::Hint::Options, "Options"}};
                const float width = prompts::DrawRow(dl, row, ImVec2(20, 40), 28, 16);
                // RowWidth has to agree with where the row really ends.
                dl->AddLine(ImVec2(20, 70), ImVec2(20 + width, 70), xt::novus::T().color.inkMute);
            };
            Shot("prompts-pad-row");
            namespace prompts = xt::novus::prompts;
            bool shown = true, hidden = true;
            for (int hint = static_cast<int>(prompts::Hint::LeftClick); hint <= static_cast<int>(prompts::Hint::Wheel); ++hint)
            {
                const auto use = static_cast<prompts::Hint>(hint);
                shown = shown && prompts::HintWidth(xt::input::Device::Keyboard, use, 18) > 0;
                for (const auto device : {xt::input::Device::Xbox, xt::input::Device::PlayStation})
                    hidden = hidden && prompts::HintWidth(device, use, 18) == 0;
            }
            Check(shown && hidden, "the mouse prompts take room for a keyboard and none for a pad");
            Size(1920, 1080);
            eachFrame = [] {
                ImDrawList* dl = ImGui::GetForegroundDrawList();
                Backing(dl, xt::novus::T().color.surface);
                xt::novus::prompts::DrawCameraPanel(dl, ImGui::GetIO().DisplaySize, "Free Camera", "100%", true);
            };
            for (const bool layout : {true, false})
            {
                desk = layout;
                Steps(20);
                Shot(layout ? "camera-keys" : "camera-pad");
            }
            eachFrame = nullptr;
        }

        constexpr Scene scenes[] = {
            {"icons", [] {}, &Icons},
        };
    }

    std::span<const Scene> IconScenes()
    {
        return scenes;
    }
}
