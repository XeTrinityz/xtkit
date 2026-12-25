#pragma once

#include "xt/features/catalog.h"
#include "xt/novus/icons.h"
#include "xt/novus/theme.h"

// How catalog pages and sections look, the same in both layouts.
namespace xt::novus::look
{
    // The glyph for a name, or a plain dash for one the kit doesn't know, so a typo shows.
    Icon Glyph(std::string_view name);
    IconRef IconOf(const catalog::Page& page);
    IconRef IconOf(const catalog::Section& section);
    // A row's own game picture, like an item's. Empty for a row without one and until the game's art is read, so a
    // layout draws nothing and keeps no room for it.
    IconRef IconOf(const Feature& row);
    // The hue the section named, or one picked from its heading that stays put.
    Tile ToneOf(const catalog::Section& section);
    // The hue `tone` names, or one picked from `name` that stays put.
    Tile ToneNamed(std::string_view tone, std::string_view name);
    // The hue of a page's tile. It's the first card's unless another page has that one, so no two look the same until
    // the hues run out.
    Tile ToneOf(const catalog::Page& page);
    // Once at start. Logs every icon or hue name in the catalog that the kit doesn't know.
    void CheckNames();

    // Whether a row counts as on, for the marks and counts that show what's changed. A toggle does while it's on. A
    // slider or choice only does when it changes the game itself, so a pick another row reads, like an amount, never
    // does.
    bool IsOn(const Feature* row);

    // Whether a row has options to open right now. An option that's hidden, like Rename on an empty saved spot, doesn't
    // count.
    bool HasOptions(const Feature* row);
}
