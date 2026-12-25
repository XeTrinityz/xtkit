#pragma once

#include <windows.h>

// Xbox and PlayStation pads. They are read from the game's own calls to XInputGetState and scePadReadState, where the
// buttons the menu uses are taken out, and from a thread of the kit's own, so the menu works in a game that reads its
// pads some other way. A PlayStation pad the game has no support for is read through DirectInput.
// Every reader lands in one set of held buttons, so a pad seen twice still counts once.
namespace xt::input::pad
{
    // A reader that can't be hooked is logged and stays off. False only when both failed.
    bool Init(HWND window);
    // Stops the kit's own reads. The hooks come out with the rest.
    void Shutdown();
    // A device was plugged in or pulled out.
    void Rescan();
    // Whether both sticks pressed in open the menu. A Settings row turns it off.
    bool OpensMenu();
}
