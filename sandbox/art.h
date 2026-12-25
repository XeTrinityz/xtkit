#pragma once

#include "xt/ui/icons.h"

// Made-up game pictures, so the sandbox shows what a mod's own icons look like on a row.
namespace sandbox::art
{
    enum class Icon
    {
        Disc = xt::ui::icons::FirstFree,
        Ring,
        Diamond,
        // Twice as wide as it is tall.
        Wide,
        // In its own colours.
        Photo,
        Count
    };

    // The icon for a number, going round the list.
    xt::ui::icons::Icon At(int index);

    // The kit's art step. Draws each picture and packs them.
    void Load();
}
