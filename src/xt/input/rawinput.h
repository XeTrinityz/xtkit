#pragma once

#include <windows.h>

// The mouse and keyboard as the game reads them through raw input. While the menu has the pointer, the game's raw mouse
// reads come back still, with only the release of a button the game holds left in, so nothing sticks. Every key goes to the shared keyboard
// state, and a key the menu has comes back to the game as no key at all.
namespace xt::input::rawinput
{
    // From input::Init. False when the reads couldn't be hooked.
    bool Init();
    // From the window procedure, for every WM_INPUT, so the menu sees keys the game is never handed while the menu has
    // the pointer. A game that reads the same event later gets the same answer. True when the game has to get it even
    // then, for a key or the release of a button it holds.
    bool Read(LPARAM handle);
}
