#pragma once

#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// Plays a test on the sandbox with real input. Keys and the mouse go through SendInput, so they reach the game and the
// kit by every path a real keyboard and mouse would. The pad is the fake XInput. A script needs the window in front,
// and won't take it from a fullscreen window, so it never pulls focus out of a game that's being played.
namespace sandbox::script
{
    // The lines of a script that set options, like "--keys raw", in the order they come.
    std::vector<std::string> Options(const std::filesystem::path& file);

    // On its own thread. Waits for `ready`, plays the script, then closes the window. Returns how many checks failed,
    // or -1 when the script couldn't run.
    int Run(HWND window, const std::filesystem::path& file, const std::filesystem::path& out, std::function<bool()> ready);
}
