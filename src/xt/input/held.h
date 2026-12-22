#pragma once

#include <windows.h>

// Controls a feature reads while they're held, like a free camera's climb. Reading one never keeps it from the game.
namespace xt::input::held
{
    // A key by virtual key code, like 'E'. Any thread. False while another window is in front.
    bool Key(UINT key);

    enum class Trigger
    {
        Left,
        Right,
    };

    // An Xbox or PlayStation pad's trigger pulled past half way. Any thread. False while another window is in front.
    bool Pulled(Trigger trigger);
}
