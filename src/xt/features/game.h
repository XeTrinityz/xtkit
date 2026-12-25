#pragma once

#include <functional>

// Work for the game thread. The menu runs on the render thread, and most game calls are only safe on the game's own.
namespace xt::game
{
    // Any thread. Runs `job` on the game thread at the mod's next tick, in the order posted.
    void Post(std::function<void()> job);

    // From ticker::Tick, on the game thread. Runs everything posted so far.
    void Pump();

    // True on the thread that last ran Pump.
    bool OnGameThread();
}
