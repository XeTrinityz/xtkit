#include "xt/novus/prompts.h"

#include <algorithm>
#include <cmath>

#include "xt/features/catalog.h"
#include "xt/input/wndproc.h"
#include "xt/novus/color.h"
#include "xt/novus/icons.h"
#include "xt/novus/stroke.h"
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
            Mouse,
        };

        // One button's look: its shape, the letter or name on it, and for a PlayStation face button which symbol. A
        // D-pad with a symbol is PlayStation's, in four pieces.
        struct Part
        {
            Shape shape = Shape::Key;
            const char* text = "";
            int symbol = -1;
            // For the D-pad, which arms are lit: up, right, down, left.
            bool arms[4] = {};
            Icon glyph = Icon::None;
            // For the mouse, what's done with it.
            Hint use = Hint::LeftClick;
        };

        constexpr float FaceText = 0.6f;
        constexpr float QuarterTurn = 1.57079633f;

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
            const auto dpad = [&](bool up, bool right, bool down, bool left) {
                Part part;
                part.shape = Shape::DPad;
                part.symbol = xbox ? -1 : 0;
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
                case Hint::Hotkey: return {key("B")};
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
                case Hint::LeftClick:
                case Hint::RightClick:
                case Hint::MiddleClick:
                case Hint::DoubleClick:
                case Hint::Wheel: {
                    Part mouse;
                    mouse.shape = Shape::Mouse;
                    mouse.text = hint == Hint::DoubleClick ? "x2" : "";
                    mouse.use = hint;
                    return {mouse};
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
            case Hint::Cursor:
            case Hint::Hotkey:
            case Hint::LeftClick:
            case Hint::RightClick:
            case Hint::MiddleClick:
            case Hint::DoubleClick:
            case Hint::Wheel: return {};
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

        float MouseWidth(float h)
        {
            return std::round(h * 0.64f);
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
            case Shape::Mouse:
                if (part.use == Hint::DoubleClick)
                    return MouseWidth(h) + std::round(h * 0.16f) + Measure(part.text, h * 0.56f).x;
                return MouseWidth(h) + (part.use == Hint::Wheel ? std::round(h * 0.46f) : 0.0f);
            }
            return h;
        }

        void Centered(ImDrawList* dl, const char* text, ImVec2 centre, float size, ImU32 colour)
        {
            const ImVec2 extent = Measure(text, size);
            dl->AddText(Font(size), Em(size), ImVec2(std::round(centre.x - extent.x * 0.5f), std::round(centre.y - extent.y * 0.5f)),
                colour, text);
        }

        void DrawMouse(ImDrawList* dl, const Part& part, ImVec2 min, float h, float alpha)
        {
            const ImU32 ink = Col::Alpha(T().color.ink, alpha);
            const ImU32 edge = Col::Alpha(T().color.ink, 0.5f * alpha);
            const float line = std::max(1.0f, h * 0.07f);
            const float w = MouseWidth(h), r = w * 0.5f;
            const float top = min.y + std::round(h * 0.03f), bottom = min.y + h - std::round(h * 0.03f);
            const ImVec2 middle(min.x + r, top + r);
            const float split = top + std::round(h * 0.42f);
            const auto arc = [&](float y, float radius, int quarter, bool right) {
                // Quarters clockwise from the left side, or mirrored for the right button.
                const int steps = stroke::Steps(radius, QuarterTurn);
                for (int i = 0; i <= steps; ++i)
                {
                    const float a = QuarterTurn * (static_cast<float>(quarter) + static_cast<float>(i) / static_cast<float>(steps));
                    const float x = std::cos(a) * radius;
                    dl->PathLineTo(ImVec2(middle.x + (right ? x : -x), y - std::sin(a) * radius));
                }
            };
            const auto body = [&](float inset, bool right) {
                arc(middle.y, r - inset, 1, right);
                arc(bottom - r, r - inset, 2, right);
                arc(bottom - r, r - inset, 3, right);
            };

            dl->AddRectFilled(ImVec2(min.x, top), ImVec2(min.x + w, bottom), Col::White(0.1f * alpha), r);
            dl->PathClear();
            if (part.use == Hint::MiddleClick || part.use == Hint::Wheel)
            {
                arc(middle.y, r - line * 0.5f, 0, false);
                body(line * 0.5f, false);
                stroke::Line(dl, edge, line, true);
                const float wide = std::max(1.5f, h * 0.1f);
                dl->AddRectFilled(ImVec2(middle.x - wide, top + h * 0.2f), ImVec2(middle.x + wide, top + h * 0.54f), ink, wide);
            }
            else
            {
                // The outline leaves out the lit button, which is solid right to the edge.
                const bool right = part.use == Hint::RightClick;
                body(line * 0.5f, right);
                dl->PathLineTo(ImVec2(right ? min.x + w - line * 0.5f : min.x + line * 0.5f, split));
                stroke::Line(dl, edge, line, false, stroke::Cap::Cut, stroke::Cap::Cut);
                arc(middle.y, r, 0, right);
                dl->PathLineTo(ImVec2(middle.x, split));
                dl->PathLineTo(ImVec2(right ? min.x + w : min.x, split));
                stroke::Fill(dl, ink);
            }

            const float after = min.x + w;
            if (part.use == Hint::DoubleClick)
            {
                const float width = Measure(part.text, h * 0.56f).x;
                Centered(dl, part.text, ImVec2(after + std::round(h * 0.16f) + width * 0.5f, min.y + h * 0.45f), h * 0.56f, ink);
            }
            if (part.use == Hint::Wheel)
            {
                const float x = after + std::round(h * 0.46f) - h * 0.17f, y = min.y + h * 0.5f, arm = h * 0.13f;
                for (const float way : {-1.0f, 1.0f})
                {
                    dl->PathLineTo(ImVec2(x - arm, y + way * h * 0.17f));
                    dl->PathLineTo(ImVec2(x, y + way * (h * 0.17f + arm)));
                    dl->PathLineTo(ImVec2(x + arm, y + way * h * 0.17f));
                    stroke::Line(dl, ink, std::max(1.2f, h * 0.08f));
                }
            }
        }

        void DrawPart(ImDrawList* dl, const Part& part, ImVec2 min, float h, float alpha, bool strong = false)
        {
            const Theme& t = T();
            const ImU32 fill = Col::White(0.12f * alpha);
            const ImU32 edge = strong ? Col::Alpha(t.color.ink, 0.62f * alpha) : Col::White(0.22f * alpha);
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
                const float thick = std::max(1.0f, h * 0.085f);
                const auto to = [&](float x, float y) { dl->PathLineTo(ImVec2(centre.x + x * s, centre.y + y * s)); };
                switch (part.symbol)
                {
                case 0:
                    // The second bar in two, so the middle isn't drawn twice.
                    to(-1, -1);
                    to(1, 1);
                    stroke::Line(dl, ink, thick);
                    for (const float side : {-1.0f, 1.0f})
                    {
                        to(side, -side);
                        to(0, 0);
                        stroke::Line(dl, ink, thick, false, stroke::Cap::Round, stroke::Cap::Join);
                    }
                    break;
                case 1: dl->AddCircle(centre, s * 1.1f, ink, 0, thick); break;
                case 2:
                    to(-0.95f, -0.95f);
                    to(0.95f, -0.95f);
                    to(0.95f, 0.95f);
                    to(-0.95f, 0.95f);
                    stroke::Line(dl, ink, thick, true);
                    break;
                case 3:
                    to(0, -1.2f);
                    to(1.15f, 0.8f);
                    to(-1.15f, 0.8f);
                    stroke::Line(dl, ink, thick, true);
                    break;
                default: Centered(dl, part.text, centre, h * FaceText, ink); break;
                }
                break;
            }
            case Shape::Stick:
            {
                // The rim of the stick's well, then its cap with a hollow top and the side it's on.
                dl->AddCircle(centre, h * 0.5f - line * 0.5f, edge, 0, line);
                dl->AddCircleFilled(centre, h * 0.4f, Col::White(0.16f * alpha), 0);
                dl->AddCircle(centre, h * 0.4f - line * 0.5f, edge, 0, line);
                Centered(dl, part.text, centre, h * 0.36f, ink);
                break;
            }
            case Shape::Bumper:
            {
                // Rounder on the pad's outer side. A trigger is taller, with a round top and a square foot.
                const bool left = part.text[0] == 'L';
                const bool trigger = part.text[1] == 'T' || part.text[1] == '2';
                const float top = min.y + h * (trigger ? 0.02f : 0.14f);
                const float bottom = max.y - h * (trigger ? 0.06f : 0.14f);
                const float outer = h * (trigger ? 0.48f : 0.36f);
                const float inner = h * (trigger ? 0.3f : 0.16f);
                const float foot = h * (trigger ? 0.12f : 0.2f);
                const auto outline = [&](float inset) {
                    dl->PathClear();
                    const auto corner = [&](float x, float y, float r, int quarter) {
                        r -= inset;
                        const ImVec2 at(x + (quarter == 0 || quarter == 3 ? r + inset : -r - inset),
                            y + (quarter < 2 ? r + inset : -r - inset));
                        const float from = QuarterTurn * static_cast<float>(2 + quarter);
                        dl->PathArcTo(at, r, from, from + QuarterTurn, stroke::Steps(r, QuarterTurn));
                    };
                    corner(min.x, top, left ? outer : inner, 0);
                    corner(max.x, top, left ? inner : outer, 1);
                    corner(max.x, bottom, foot, 2);
                    corner(min.x, bottom, foot, 3);
                };
                outline(0);
                dl->PathFillConvex(fill);
                outline(line * 0.5f);
                stroke::Line(dl, edge, line, true);
                Centered(dl, part.text, centre, h * 0.5f, ink);
                break;
            }
            case Shape::DPad:
            {
                // Dim all over, with the arms in use lit. Xbox has one cross and PlayStation four keys that point at the
                // middle.
                const float half = h * 0.19f;
                const float r = h * 0.07f;
                const ImU32 body = Col::White(0.16f * alpha);
                const bool cross = part.symbol < 0;
                // Along the arm from the middle and across it, for the arms clockwise from the top.
                const auto to = [&](int arm, float along, float across) {
                    const ImVec2 at[4] = {{across, -along}, {along, across}, {-across, along}, {-along, -across}};
                    dl->PathLineTo(ImVec2(centre.x + at[arm].x, centre.y + at[arm].y));
                };
                const auto tip = [&](int arm, float end, float wide) {
                    to(arm, end - r, -wide);
                    to(arm, end - r * 0.3f, -wide + r * 0.3f);
                    to(arm, end, -wide + r);
                    to(arm, end, wide - r);
                    to(arm, end - r * 0.3f, wide - r * 0.3f);
                    to(arm, end - r, wide);
                };
                if (cross)
                {
                    const auto plus = [&](float inset) {
                        dl->PathClear();
                        for (int arm = 0; arm < 4; ++arm)
                        {
                            tip(arm, h * 0.5f - inset, half - inset);
                            to(arm, half - inset, half - inset);
                        }
                    };
                    plus(0);
                    stroke::Fill(dl, body);
                    plus(line * 0.5f);
                    stroke::Line(dl, edge, line, true);
                }
                for (int arm = 0; arm < 4; ++arm)
                {
                    if (cross && !part.arms[arm])
                        continue;
                    dl->PathClear();
                    const float inset = cross ? line + h * 0.03f : 0.0f;
                    tip(arm, h * 0.5f - inset, half - inset);
                    if (cross)
                    {
                        to(arm, half, half - inset);
                        to(arm, half, inset - half);
                    }
                    else
                    {
                        to(arm, h * 0.23f, half);
                        to(arm, h * 0.07f, 0);
                        to(arm, h * 0.23f, -half);
                    }
                    stroke::Fill(dl, part.arms[arm] ? ink : Col::White(0.26f * alpha));
                }
                break;
            }
            case Shape::Key:
            {
                dl->AddRectFilled(min, max, fill, h * 0.22f);
                // A keycap's face stands over its bottom lip, so it reads as a key and not a tag.
                dl->AddRectFilled(ImVec2(min.x + line, min.y + line), ImVec2(max.x - line, max.y - line - std::round(h * 0.09f)),
                    Col::White(0.08f * alpha), h * 0.16f);
                dl->AddRect(min, max, edge, h * 0.22f, 0, line);
                if (part.glyph != Icon::None)
                    DrawIconCentred(dl, part.glyph, centre, h * 0.62f, ink, 1.2f);
                else
                    Centered(dl, part.text, centre, h * 0.46f, ink);
                break;
            }
            case Shape::Mouse: DrawMouse(dl, part, min, h, alpha); break;
            }
        }

        float Gap(float h)
        {
            return std::round(h * 0.16f);
        }

        ImFont* LabelFont(float size, bool strong = false)
        {
            return render::Fonts::At(size, strong ? render::Weight::SemiBold : render::Weight::Medium, render::Face::Body);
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

        float DrawParts(ImDrawList* dl, const std::vector<Part>& parts, ImVec2 at, float height, float alpha, bool strong)
        {
            float x = at.x;
            const float top = std::round(at.y - height * 0.5f);
            bool first = true;
            for (const Part& part : parts)
            {
                if (!first)
                    x += Gap(height);
                first = false;
                DrawPart(dl, part, ImVec2(x, top), height, alpha, strong);
                x += PartWidth(part, height);
            }
            return x - at.x;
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
        return DrawParts(dl, PartsOf(device, hint), at, height, alpha, false);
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
                     LabelFont(labelSize, prompt.strong)->CalcTextSizeA(Em(labelSize, render::Face::Body), FLT_MAX, 0.0f, prompt.label.c_str()).x;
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
            x += DrawParts(dl, PartsOf(device, prompt.hint), ImVec2(x, at.y), height, alpha, prompt.strong);
            x += height * 0.3f;
            ImFont* font = LabelFont(labelSize, prompt.strong);
            const float px = Em(labelSize, render::Face::Body);
            const ImVec2 extent = font->CalcTextSizeA(px, FLT_MAX, 0.0f, prompt.label.c_str());
            dl->AddText(font, px, ImVec2(x, std::round(at.y - extent.y * 0.5f)),
                Col::Alpha(prompt.strong ? T().color.ink : T().color.inkMute, alpha),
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
