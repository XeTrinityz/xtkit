#pragma once

#include <string_view>

// Drives the menu from outside the game, for testing a dev build. Only compiled in by xtkit_remote in CMake, which
// xtkit_hotload calls, so a release has none of it. dev/remote.py is the client.
//
// The pipe is \\.\pipe\xtkit.<mod id>. Only the user who runs the game can open it, and never from another PC. One line
// of JSON in, one line out.
namespace xt::remote
{
    // Once the menu is up. Starts the pipe's thread.
    void Start();
    // Before the features are put back. Nothing the pipe asked for runs after it.
    void Stop();
    // Render thread, every frame. Runs what the pipe asked for where the menu's own rows run theirs.
    void Frame();
    // Any thread. Every toast, so a command can give back the ones it caused.
    void Toasted(std::string_view kind, std::string_view title, std::string_view text);
}
