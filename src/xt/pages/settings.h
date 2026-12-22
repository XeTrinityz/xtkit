#pragma once

#include "xt/features/catalog.h"

// The Settings page every mod shares. Its General tab starts with the Menu section the kit reads its look from. A mod
// adds its own sections to that tab and its own tabs to the page, then ends the tab with AddReset.
namespace xt::pages
{
    // Its first tab is General.
    catalog::Page& AddSettings();

    // Turn Everything Off, as the last section of General. Its question names every page but this one, so it goes in
    // after the mod's other pages.
    void AddReset(catalog::Tab& general);
}
