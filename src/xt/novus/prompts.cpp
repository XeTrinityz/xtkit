#include "xt/novus/prompts.h"

#include <algorithm>
#include <cmath>

#include "xt/features/catalog.h"
#include "xt/input/wndproc.h"
#include "xt/novus/color.h"
#include "xt/novus/icons.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"

namespace xt::novus::prompts
{
    namespace
    {
        using input::Device;

        enum class Shape
        {
            Face,
            Bumper,
            DPad,
            Key,
            // A stick seen from above, pressed in.
            Stick,
        };

        // One button's look: its shape, the letter or name on it, and for a PlayStation face button which symbol.
        struct Part
        {
            Shape shape = Shape::Key;
            const char* text = "";
            int symbol = -1;
            // For the D-pad, which arms are lit: up, right, down, left.
            bool arms[4] = {};
            Icon glyph = Icon::None;
        };

        constexpr float FaceText = 0.6f;

        ImFont* Font(float size)
        {
            return render::Fonts::At(size, render::Weight::SemiBold, render::Face::Display);
        }

        float Em(float size, render::Face face = render::Face::Display)
        {
            return size * render::Fonts::EmScale(face);
        }

        ImVec2 Measure(const char* text, float size)
        {
            return Font(size)->CalcTextSizeA(Em(size), FLT_MAX, 0.0f, text);
        }

        std::vector<Part> PartsOf(Device device, Hint hint)
        {
            const bool xbox = device == Device::Xbox;
            const auto face = [&](const char* letter, int symbol) {
                Part part;
                part.shape = Shape::Face;
                part.text = xbox ? letter : "";
                part.symbol = xbox ? -1 : symbol;
                return part;
            };
            const auto bumper = [](const char* text) {
                Part part;
                part.shape = Shape::Bumper;
                part.text = text;
                return part;
            };
            const auto dpad = [](bool up, bool right, bool down, bool left) {
                Part part;
                part.shape = Shape::DPad;
                part.arms[0] = up;
                part.arms[1] = right;
                part.arms[2] = down;
                part.arms[3] = left;
                return part;
            };
            const auto key = [](const char* text, Icon glyph = Icon::None) {
                Part part;
                part.text = text;
                part.glyph = glyph;
                return part;
            };

            if (device == Device::Keyboard)
                switch (hint)
                {
                case Hint::Move: return {key("", Icon::ChevronUp), key("", Icon::ChevronDown)};
                case Hint::Change: return {key("", Icon::ChevronLeft), key("", Icon::ChevronRight)};
                case Hint::Select:
                case Hint::Enter: return {key("Enter")};
                case Hint::Back: return {key("Backspace")};
                case Hint::Escape: return {key("Esc")};
                case Hint::Reset: return {key("Del")};
                case Hint::Options: return {key("Space")};
                case Hint::Tabs: return {key("PgUp"), key("PgDn")};
                case Hint::PrevTab: return {key("PgUp")};
                case Hint::NextTab: return {key("PgDn")};
                case Hint::Cursor: {
                    static std::string name;
                    name = input::CursorKeyName();
                    return {key(name.c_str())};
                }
                case Hint::Open: {
                    static std::string name;
                    name = input::NameOfKey(input::ToggleKey());
                    return {key(name.c_str())};
                }
                }
            // PlayStation symbols: 0 cross, 1 circle, 2 square, 3 triangle.
            switch (hint)
            {
            case Hint::Move: return {dpad(true, false, true, false)};
            case Hint::Change: return {dpad(false, true, false, true)};
            case Hint::Select:
            case Hint::Enter: return {face("A", 0)};
            case Hint::Back:
            case Hint::Escape: return {face("B", 1)};
            case Hint::Reset: return {face("Y", 3)};
            case Hint::Options: return {face("X", 2)};
            case Hint::Tabs: return {bumper(xbox ? "LB" : "L1"), bumper(xbox ? "RB" : "R1")};
            case Hint::PrevTab: return {bumper(xbox ? "LB" : "L1")};
            case Hint::NextTab: return {bumper(xbox ? "RB" : "R1")};
            case Hint::Cursor: return {};
            case Hint::Open: {
                Part left;
                left.shape = Shape::Stick;
                left.text = xbox ? "LS" : "L3";
                Part right = left;
                right.text = xbox ? "RS" : "R3";
                return {left, right};
            }
            }
            return {};
        }

        float PartWidth(const Part& part, float h)
        {
            switch (part.shape)
            {
            case Shape::Face:
            case Shape::Stick:
            case Shape::DPad: return h;
            case Shape::Bumper: return std::max(h * 1.5f, Measure(part.text, h * 0.5f).x + h * 0.6f);
            case Shape::Key:
                if (part.glyph != Icon::None)
                    return h;
                return std::max(h, Measure(part.text, h * 0.46f).x + h * 0.6f);
            }
            return h;
        }

        void Centered(ImDrawList* dl, const char* text, ImVec2 centre, float size, ImU32 colour)
        {
            const ImVec2 extent = Measure(text, size);
            dl->AddText(Font(size), Em(size), ImVec2(std::round(centre.x - extent.x * 0.5f), std::round(centre.y - extent.y * 0.5f)),
                colour, text);
        }

        void DrawPart(ImDrawList* dl, const Part& part, ImVec2 min, float h, float alpha)
        {
            const Theme& t = T();
            const ImU32 fill = Col::White(0.12f * alpha);
            const ImU32 edge = Col::White(0.22f * alpha);
            const ImU32 ink = Col::Alpha(t.color.ink, alpha);
            const float w = PartWidth(part, h);
            const ImVec2 max(min.x + w, min.y + h);
            const ImVec2 centre((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
            const float line = std::max(1.0f, h * 0.06f);
            switch (part.shape)
            {
            case Shape::Face:
            {
                const float r = h * 0.5f;
                dl->AddCircleFilled(centre, r, fill, 0);
                dl->AddCircle(centre, r - line * 0.5f, edge, 0, line);
                const float s = h * 0.22f;
                const float stroke = std::max(1.0f, h * 0.085f);
                switch (part.symbol)
                {
                case 0:
                    dl->AddLine(ImVec2(centre.x - s, centre.y - s), ImVec2(centre.x + s, centre.y + s), ink, stroke);
                    dl->AddLine(ImVec2(centre.x + s, centre.y - s), ImVec2(centre.x - s, centre.y + s), ink, stroke);
                    break;
                case 1: dl->AddCircle(centre, s * 1.05f, ink, 0, stroke); break;
                case 2:
                    dl->AddRect(ImVec2(centre.x - s, centre.y - s), ImVec2(centre.x + s, centre.y + s), ink, 0.0f, 0,
                        stroke);
                    break;
                case 3:
                    dl->AddTriangle(ImVec2(centre.x, centre.y - s * 1.15f), ImVec2(centre.x + s * 1.1f, centre.y + s * 0.8f),
                        ImVec2(centre.x - s * 1.1f, centre.y + s * 0.8f), ink, stroke);
                    break;
                default: Centered(dl, part.text, centre, h * FaceText, ink); break;
                }
                break;
            }
            case Shape::Stick:
            {
                // The rim of the stick's well, then its cap with the side it's on.
                dl->AddCircle(centre, h * 0.5f - line * 0.5f, edge, 0, line);
                dl->AddCircleFilled(centre, h * 0.36f, Col::White(0.20f * alpha), 0);
                Centered(dl, part.text, centre, h * 0.36f, ink);
                break;
            }
            case Shape::Bumper:
            {
                const ImVec2 top(min.x, min.y + h * 0.14f);
                const ImVec2 bottom(max.x, max.y - h * 0.14f);
                dl->AddRectFilled(top, bottom, fill, h * 0.3f);
                dl->AddRect(top, bottom, edge, h * 0.3f, 0, line);
                Centered(dl, part.text, centre, h * 0.5f, ink);
                break;
            }
            case Shape::DPad:
            {
                // The whole plus with an outline, so it reads as a D-pad, and the arms in use lit short of the hub.
                const float half = h * 0.20f;
                const float round = h * 0.08f;
                const ImU32 body = Col::White(0.22f * alpha);
                dl->AddRectFilled(ImVec2(centre.x - half, min.y), ImVec2(centre.x + half, max.y), body, round);
                dl->AddRectFilled(ImVec2(min.x, centre.y - half), ImVec2(max.x, centre.y + half), body, round);
                dl->PathClear();
                const ImVec2 outline[] = {{centre.x - half, min.y}, {centre.x + half, min.y}, {centre.x + half, centre.y - half},
                    {max.x, centre.y - half}, {max.x, centre.y + half}, {centre.x + half, centre.y + half},
                    {centre.x + half, max.y}, {centre.x - half, max.y}, {centre.x - half, centre.y + half},
                    {min.x, centre.y + half}, {min.x, centre.y - half}, {centre.x - half, centre.y - half}};
                for (const ImVec2& point : outline)
                    dl->PathLineTo(point);
                dl->PathStroke(edge, ImDrawFlags_Closed, line);
                const float inset = line + h * 0.04f;
                const ImVec2 arms[4][2] = {
                    {{centre.x - half + inset, min.y + inset}, {centre.x + half - inset, centre.y - half}},
                    {{centre.x + half, centre.y - half + inset}, {max.x - inset, centre.y + half - inset}},
                    {{centre.x - half + inset, centre.y + half}, {centre.x + half - inset, max.y - inset}},
                    {{min.x + inset, centre.y - half + inset}, {centre.x - half, centre.y + half - inset}},
                };
                for (int i = 0; i < 4; ++i)
                    if (part.arms[i])
                        dl->AddRectFilled(arms[i][0], arms[i][1], ink, round * 0.6f);
                dl->AddCircleFilled(centre, half * 0.45f, Col::Black(0.25f * alpha), 0);
                break;
            }
            case Shape::Key:
            {
                dl->AddRectFilled(min, max, fill, h * 0.22f);
                dl->AddRect(min, max, edge, h * 0.22f, 0, line);
                // A keycap's bottom lip, so it reads as a key and not a tag.
                dl->AddLine(ImVec2(min.x + h * 0.2f, max.y - line), ImVec2(max.x - h * 0.2f, max.y - line),
                    Col::White(0.10f * alpha), line);
                if (part.glyph != Icon::None)
                    DrawIconCentred(dl, part.glyph, centre, h * 0.62f, ink, 1.2f);
                else
                    Centered(dl, part.text, centre, h * 0.46f, ink);
                break;
            }
            }
        }

        float Gap(float h)
        {
            return std::round(h * 0.16f);
        }

        ImFont* LabelFont(float size)
        {
            return render::Fonts::At(size, render::Weight::Medium, render::Face::Body);
        }

        // One of the free camera's controls: the buttons that do it and what it does.
        struct CameraKey
        {
            std::vector<Part> parts;
            const char* label;
        };

        // What xt::input::camera reads, so a change there has to change here too.
        std::vector<CameraKey> CameraKeys(Device device)
        {
            const auto shaped = [](Shape shape, const char* text) {
                Part part;
                part.shape = shape;
                part.text = text;
                return part;
            };
            const auto key = [&](const char* text) { return shaped(Shape::Key, text); };
            if (device == Device::Keyboard)
                return {{{key("W"), key("A"), key("S"), key("D")}, "Move"}, {{key("Mouse")}, "Look"},
                    {{key("E"), key("Space")}, "Up"}, {{key("Q"), key("Ctrl")}, "Down"}, {{key("Shift")}, "Fast"},
                    {{key("Wheel")}, "Speed"}, {{key("T")}, "Teleport"}};
            const bool xbox = device == Device::Xbox;
            Part teleport = shaped(Shape::Face, xbox ? "Y" : "");
            teleport.symbol = xbox ? -1 : 3;
            return {{{shaped(Shape::Stick, "L")}, "Move"}, {{shaped(Shape::Stick, "R")}, "Look"},
                {{shaped(Shape::Bumper, xbox ? "RT" : "R2")}, "Up"}, {{shaped(Shape::Bumper, xbox ? "LT" : "L2")}, "Down"},
                {{teleport}, "Teleport"}};
        }

        float PartsWidth(const std::vector<Part>& parts, float h)
        {
            float width = 0;
            for (const Part& part : parts)
                width += PartWidth(part, h);
            return width + Gap(h) * static_cast<float>(parts.size() - 1);
        }
    }

    input::Device Device()
    {
        const input::Device last = input::LastDevice();
        if (last == input::Device::Keyboard)
            return last;
        static const auto pinned = dynamic_cast<const Choice*>(catalog::Find("settings.menu.prompts"));
        if (pinned && pinned->Index() == 1)
            return input::Device::Xbox;
        if (pinned && pinned->Index() == 2)
            return input::Device::PlayStation;
        return last;
    }

    float HintWidth(input::Device device, Hint hint, float height)
    {
        const auto parts = PartsOf(device, hint);
        float width = 0;
        for (const Part& part : parts)
            width += PartWidth(part, height);
        if (parts.size() > 1)
            width += Gap(height) * static_cast<float>(parts.size() - 1);
        return width;
    }

    float DrawHint(ImDrawList* dl, input::Device device, Hint hint, ImVec2 at, float height, float alpha)
    {
        float x = at.x;
        const float top = std::round(at.y - height * 0.5f);
        bool first = true;
        for (const Part& part : PartsOf(device, hint))
        {
            if (!first)
                x += Gap(height);
            first = false;
            DrawPart(dl, part, ImVec2(x, top), height, alpha);
            x += PartWidth(part, height);
        }
        return x - at.x;
    }

    float RowWidth(const std::vector<Prompt>& prompts, float height, float labelSize)
    {
        const input::Device device = prompts::Device();
        float width = 0;
        for (const Prompt& prompt : prompts)
        {
            const float hint = HintWidth(device, prompt.hint, height);
            if (hint <= 0)
                continue;
            if (width > 0)
                width += height * 0.9f;
            width += hint + height * 0.3f +
                     LabelFont(labelSize)->CalcTextSizeA(Em(labelSize, render::Face::Body), FLT_MAX, 0.0f, prompt.label.c_str()).x;
        }
        return width;
    }

    float DrawRow(ImDrawList* dl, const std::vector<Prompt>& prompts, ImVec2 at, float height, float labelSize,
        bool rightAligned, float alpha)
    {
        const input::Device device = prompts::Device();
        const float width = RowWidth(prompts, height, labelSize);
        float x = rightAligned ? at.x - width : at.x;
        bool first = true;
        for (const Prompt& prompt : prompts)
        {
            if (HintWidth(device, prompt.hint, height) <= 0)
                continue;
            if (!first)
                x += height * 0.9f;
            first = false;
            x += DrawHint(dl, device, prompt.hint, ImVec2(x, at.y), height, alpha);
            x += height * 0.3f;
            ImFont* font = LabelFont(labelSize);
            const float px = Em(labelSize, render::Face::Body);
            const ImVec2 extent = font->CalcTextSizeA(px, FLT_MAX, 0.0f, prompt.label.c_str());
            dl->AddText(font, px, ImVec2(x, std::round(at.y - extent.y * 0.5f)), Col::Alpha(T().color.inkMute, alpha),
                prompt.label.c_str());
            x += extent.x;
        }
        return width;
    }

    void DrawCameraPanel(ImDrawList* dl, const ImVec2& display, const char* title, const char* note, bool shown)
    {
        static float alpha = 0;
        const float step = ImGui::GetIO().DeltaTime * 8.0f;
        alpha = std::clamp(alpha + (shown ? step : -step), 0.0f, 1.0f);
        if (!dl || alpha <= 0.001f || display.x < 1 || display.y < 1)
            return;

        const Theme& t = T();
        // Scaled with the screen's height, so 4K doesn't shrink it.
        const float s = std::max(display.y / 1080.0f, 1.0f);
        const float keyHeight = std::round(22 * s), labelSize = 14 * s, titleSize = 16 * s;
        const float pad = std::round(18 * s), between = std::round(20 * s), afterKeys = std::round(7 * s);
        const auto keys = CameraKeys(prompts::Device());
        ImFont* labelFont = LabelFont(labelSize);
        const float labelPx = Em(labelSize, render::Face::Body);
        const auto labelWidth = [&](const char* text) { return labelFont->CalcTextSizeA(labelPx, FLT_MAX, 0.0f, text).x; };

        float keysWidth = between * static_cast<float>(keys.size() - 1);
        for (const CameraKey& key : keys)
            keysWidth += PartsWidth(key.parts, keyHeight) + afterKeys + labelWidth(key.label);
        const ImVec2 titleExtent = Measure(title, titleSize);
        const float noteWidth = labelFont->CalcTextSizeA(Em(titleSize, render::Face::Body), FLT_MAX, 0.0f, note).x;
        const float width = std::max(keysWidth, titleExtent.x + between + noteWidth) + pad * 2;
        const float height = pad + titleExtent.y + std::round(10 * s) + keyHeight + pad;
        // Top centre, clear of what games keep at the bottom and in the corners.
        const ImVec2 min(std::round((display.x - width) / 2), std::round(40 * s));
        const ImVec2 max(min.x + width, min.y + height);
        dl->AddRectFilled(min, max, Col::Alpha(t.color.surface, 0.92f * alpha), 12 * s);
        dl->AddRect(min, max, Col::Alpha(t.color.stroke, alpha), 12 * s, 0, s);

        float y = min.y + pad;
        dl->AddText(Font(titleSize), Em(titleSize), ImVec2(min.x + pad, y), Col::Alpha(t.color.accent, alpha), title);
        dl->AddText(labelFont, Em(titleSize, render::Face::Body), ImVec2(max.x - pad - noteWidth, y),
            Col::Alpha(t.color.inkMute, alpha), note);
        y += titleExtent.y + std::round(10 * s);

        float x = min.x + pad;
        for (const CameraKey& key : keys)
        {
            for (const Part& part : key.parts)
            {
                DrawPart(dl, part, ImVec2(x, y), keyHeight, alpha);
                x += PartWidth(part, keyHeight) + Gap(keyHeight);
            }
            x += afterKeys - Gap(keyHeight);
            dl->AddText(labelFont, labelPx, ImVec2(x, std::round(y + (keyHeight - labelPx) * 0.5f)),
                Col::Alpha(t.color.inkMute, alpha), key.label);
            x += labelWidth(key.label) + between;
        }
    }
}
