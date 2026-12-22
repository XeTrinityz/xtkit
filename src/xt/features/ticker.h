#pragma once

#include <functional>

namespace xt
{
    class Feature;
}

// Runs features on the game thread. Each feature that isn't at its default ticks at 20 Hz, so it
// takes hold again on its own after a load. When it goes back to default its restore runs once and
// the mod's Stopped hook puts back what else it changed. A feature that's blocked counts as off until the block
// lifts, so it puts the game back and then takes hold again, and its saved value stays. A tick that faults turns its
// feature off until the game restarts, and the row says so.
namespace xt::ticker
{
    // What the mod's game side does around the ticks. Any of them can be empty.
    struct Hooks
    {
        // Once per frame, before the 50 ms throttle, for things that follow every frame like a free camera.
        std::function<void()> frame;
        // Each tick, before the features run. `wanted` is true while the menu is open or a feature that ticks is on,
        // so the mod can skip finding the game's objects when nothing needs them.
        std::function<void(bool wanted)> refresh;
        // After a feature's own restore, for what the mod tracked on its behalf.
        std::function<void(const Feature* feature)> stopped;
        // About once a second, to forget what the mod tracked for objects that are gone.
        std::function<void()> second;
    };

    // Once at start, before the first Tick.
    void SetHooks(Hooks hooks);

    // From the mod's game thread hook, as often as it likes, like from every ProcessEvent. It does its work once per
    // frame the game presents, and never inside itself, so a job that calls back into the hook is safe. Features tick
    // at 20 Hz.
    void Tick();

    // True once the feature's tick or restore faulted. Any thread.
    bool Faulted(const Feature* feature);

    // Puts back everything every running feature changed. Game thread, for unloading.
    void RestoreAll();

    // Before the first frame. Runs `work` with the ticks while the menu is open, for rows that follow the world.
    void WhileMenuOpen(std::function<void()> work);
}
