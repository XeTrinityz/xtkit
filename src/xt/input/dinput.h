#pragma once

// Keys and the mouse as the game reads them through DirectInput. Some games read nothing else, and in fullscreen their
// window gets no key messages at all. Every key read here goes to the shared keyboard state, and a key the menu has is
// taken out of what the game reads. While the menu has the pointer, the mouse moves it and the game gets none of it.
// Pads pass untouched.
namespace xt::input::dinput
{
    // From input::Init. The hooks cost nothing in a game that never reads DirectInput. False when they couldn't go in.
    bool Init();

    // True while the mouse's DirectInput counts move the keyboard and mouse menu's pointer, for a game that holds the
    // mouse so Windows sends no mouse messages.
    bool DrivesPointer();
}
