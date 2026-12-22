#pragma once

#include "xt/features/catalog.h"

// A made-up item list for the browser, with art drawn in code, so the browser can be tried without a game.
namespace sandbox::items
{
    // `count` entries, 240 by default. More repeats the names with a number on.
    void Add(xt::catalog::Page& page, int count);
}
