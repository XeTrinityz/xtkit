#pragma once

#include <span>

// To add a scene, write a function that works the stage and give it a line in the table at the end of its file.
// dev/offline.ps1 runs every scene there is, each in a process of its own, so none sees what another left.
namespace offline
{
    struct Scene
    {
        // Picks it on the command line, and names its folder of pictures.
        const char* name;
        // Fills the catalog before the first frame. Settings goes on after it.
        void (*pages)();
        void (*play)();
    };

    std::span<const Scene> BrowserScenes();
    std::span<const Scene> HdrScenes();
    std::span<const Scene> HotkeyScenes();
    std::span<const Scene> IconScenes();
    std::span<const Scene> InputScenes();
    std::span<const Scene> MarkerScenes();
    std::span<const Scene> MenuScenes();
    std::span<const Scene> PadScenes();
    std::span<const Scene> ToastScenes();

    // Not a scene. Times frames and prints them, for xtoffline --bench.
    void Bench();
}
