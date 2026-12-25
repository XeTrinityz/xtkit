#pragma once

#include <vector>

#include "xt/novus/prompts.h"

// What the mouse or the keys can do, faint in the title bar's spare room. It comes and goes without moving anything.
namespace xt::novus::legend
{
    // What the control under the pointer takes right now, every frame the pointer is on it. The last one to say so in a
    // frame is shown. `first` goes before the ring's keys too.
    void Say(std::vector<prompts::Prompt> hints, bool first = false);
    // Once a frame, after everything that says something. It ends at `right`, takes `room` at most, and isn't there at
    // all when it needs more.
    void Draw(ImDrawList* dl, float right, float cy, float room);
    // What it says, for checks. Empty while it doesn't show.
    const std::vector<prompts::Prompt>& Shown();
}
