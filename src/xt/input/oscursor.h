#pragma once

#include <windows.h>

// The Windows cursor while the menu has the pointer. A game that locks the cursor to its window, or puts it back in the
// middle every frame, would take it from the menu. So while the menu holds it, the game's own cursor calls do nothing
// and the game reads the cursor where it left it.
namespace xt::input::oscursor
{
    // From input::Init. Without the hooks the menu still frees the cursor every frame.
    void Init();

    // On the game thread. Taking it frees the cursor, and moves it to the middle of the window if the game had it hidden.
    // Giving it back puts the cursor and the game's lock where the game had them.
    void Hold(bool held, HWND window);

    // Where the cursor really is, on the screen.
    bool Position(POINT& point);
    // Whether Windows is drawing a cursor at all.
    bool Showing();
    // Lets go of whatever the cursor is locked to.
    void Free();
    void Set(HCURSOR shape);
    // While the menu draws its own pointer, the Windows cursor is kept blank, so a frozen arrow doesn't show beside it.
    void SetDrawn(bool drawn);
    bool Drawn();

    // The kit's own code on this thread reads the real cursor while one of these lives.
    struct Ours
    {
        Ours();
        ~Ours();
        Ours(const Ours&) = delete;
        Ours& operator=(const Ours&) = delete;
    };
}
