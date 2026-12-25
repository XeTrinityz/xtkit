#pragma once

namespace xt::render
{
    // One per graphics API, made by that API's driver for the surface the game presents to. Everything here runs with
    // the render lock held. Backends never keep the surface's buffers between frames, so the game is always free to
    // resize or replace it.
    struct Backend
    {
        virtual ~Backend() = default;
        virtual const char* Name() const = 0;
        // False skips this frame, for a backend that is still waiting on the game.
        virtual bool NewFrame() = 0;
        // False once the device is gone. The backend is then shut down and made again.
        virtual bool Render() = 0;
        // Our GPU work on the surface's buffers must be done before the game resizes them.
        virtual void BeforeResize() = 0;
        virtual void Shutdown() = 0;
    };
}
