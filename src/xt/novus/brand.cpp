#include "xt/novus/brand.h"

#include <cmath>
#include <string>

#include "xt/mod.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"

namespace xt::novus::brand
{
    float DrawTitle(ImDrawList* dl, ImVec2 at, float size, float width)
    {
        const Theme& t = T();
        ImFont* font = render::Fonts::At(size, render::Weight::SemiBold, render::Face::Display);
        const float px = size * render::Fonts::EmScale(render::Face::Display);
        const auto measure = [&](const std::string& text) { return font->CalcTextSizeA(px, FLT_MAX, 0.0f, text.c_str()).x; };
        const std::string before = "That ";
        const std::string after = " Mod";
        // The game's name is what tells mods apart, so it's the part that's cut when the room runs out.
        std::string game = mod::Game();
        const float room = width - measure(before) - measure(after);
        if (measure(game) > room)
        {
            while (game.size() > 1 && measure(game + "...") > room)
                game.pop_back();
            game += "...";
        }
        const float height = font->CalcTextSizeA(px, FLT_MAX, 0.0f, "That").y;
        float x = std::round(at.x);
        const float y = std::round(at.y - height * 0.5f);
        dl->AddText(font, px, ImVec2(x, y), t.color.inkMute, before.c_str());
        x += measure(before);
        dl->AddText(font, px, ImVec2(x, y), t.color.ink, game.c_str());
        x += measure(game);
        dl->AddText(font, px, ImVec2(x, y), t.color.inkMute, after.c_str());
        return x + measure(after) - at.x;
    }
}
