#pragma once

// Who a held mouse button belongs to. Whoever had the mouse when it went down gets its release too, so a click in the
// menu never ends in the game and a button the game holds never sticks. Each source keeps its own, as a game can read
// the same mouse from more than one. Not thread safe.
namespace xt::input
{
    class Buttons
    {
    public:
        // A button, as one bit, went down or came up. `menus` is whether the menu has the mouse now. True when the game
        // gets to see it.
        bool Pass(unsigned button, bool down, bool menus)
        {
            const bool pass = Peek(button, down, menus);
            game &= ~button;
            menu &= ~button;
            if (down)
                (menus ? menu : game) |= button;
            return pass;
        }

        // The same answer with nothing remembered, for an event that will be read again.
        bool Peek(unsigned button, bool down, bool menus) const
        {
            if (down)
                return !menus;
            // One that was down before anyone looked is the game's, unless the menu has the mouse.
            return (game & button) || (!(menu & button) && !menus);
        }

        // Every button that's down at once, for a source that reads states. Returns the ones the game may see.
        unsigned Snapshot(unsigned down, bool menus)
        {
            const unsigned fresh = down & ~(game | menu);
            game &= down;
            menu &= down;
            (menus ? menu : game) |= fresh;
            return menus ? 0 : game;
        }

    private:
        unsigned game = 0;
        unsigned menu = 0;
    };
}
