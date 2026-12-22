#pragma once

#include <windows.h>

// The one place every keyboard source reports to. A game may hand its keys to the window, to raw input, to DirectInput or
// to more than one, so
// a press counts once, whichever source saw it first. The menu decides on the way down whether a press is its own, and
// a press it took stays its own until the key comes back up, so the game never sees half of one.
namespace xt::input::keyboard
{
    enum class Source
    {
        Window,
        DirectInput,
        RawInput,
    };

    // A key went down or came up, as a virtual key. True when the menu has this press and the source must keep it from
    // the game. Repeat is a held key's own repeat, which only the window sends.
    bool OnKey(Source source, UINT key, bool down, bool repeat = false);
    // Whether a held key is the menu's, for a source that hands the game the whole keyboard at once.
    bool Taken(UINT key);
    // The game lost the keyboard, so the releases aren't coming.
    void Clear();

    // For a "press a key" prompt. While it's on, the next key that goes down is the menu's and is handed to
    // TakeCaptured in place of doing anything.
    void Capture(bool on);
    bool Capturing();
    // The key that was caught, once. Zero until there is one.
    UINT TakeCaptured();

    // From the render thread each frame: whether the menu has a box being typed in. It takes every key then.
    void SetWantsText(bool text);
    bool WantsText();
}
