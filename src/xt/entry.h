#pragma once

#include <functional>
#include <string_view>

#include "xt/features/catalog.h"
#include "xt/features/ticker.h"
#include "xt/render/render.h"

// How a mod starts and stops. The kit does everything in the right order. The mod hands it its game's name and the
// parts only it knows.
namespace xt
{
    struct Setup
    {
        // The game's name the way players write it, like "Pacific Drive". The mod is "That Pacific Drive Mod".
        std::string_view game;
        std::string_view version;
        // Where players get the mod, like "https://www.nexusmods.com/pacificdrive/mods/1". Optional. With it the mod looks
        // for a newer release in its GitHub repo when the game starts, and this is the page the player is sent to. The
        // repo is named after the mod, like XeTrinityz/ThatPacificDriveMod, and its release tags look like v1.3.0.
        std::string_view download;
        // Inside Start, on the thread that loads the mod, before Start returns. Hooks that must be in before the game
        // makes its window or swap chain go here, and they go on as soon as it returns. The log is open and the data folder is
        // known, but settings.toml isn't read yet. From XT_MOD this runs under the loader lock, so it mustn't load a
        // library or wait on another thread.
        std::function<void()> early;
        // The mod's pages. The kit adds Settings and Reset after them.
        std::function<void()> pages;
        // The mod's own cards on the Settings page, like one for the game's window. They go on its General tab after
        // Menu and Controller and before Reset. A row there that Turn Everything Off should leave alone sets
        // `preference`.
        std::function<void(catalog::Page& settings)> settings;
        // After the settings file is read, before the menu draws. For anything that depends on a saved setting.
        std::function<void()> loaded;
        // Once the game's window is known. Reads game art into the icon atlas, then calls icons::Finish.
        std::function<void()> art;
        // Last, with the menu up. Scans and the game-thread hook that calls ticker::Tick.
        std::function<void()> start;
        // At shutdown, after every feature is put back. Undoes what start did.
        std::function<void()> stop;
        ticker::Hooks ticks;
        render::Overlay overlay = nullptr;
    };

    // Starts the mod on a thread of its own and returns at once. Safe from DllMain.
    void Start(Setup setup);

    // Puts back every feature, saves, and takes the kit out of the game. From the game thread it restores at once,
    // from anywhere else it waits up to a second for the game thread to do it. False when a hook was still busy, and
    // then the module must stay loaded.
    bool Stop();

    // True once the render hooks are in, for a test that needs them before the game makes its swap chain.
    bool Hooked();
}

// The whole DllMain of a mod, plus an exported xt_Shutdown for loaders that unload mods. One per mod, in its main file.
//
//     XT_MOD({.game = "Pacific Drive", .version = "1.3.0", .pages = &pages::Add, .start = &game::Start});
#ifdef XTKIT_SHOTS
// The shot program has no game to start in, so it only takes the mod's parts. See xtkit_shots.
#define XT_MOD(...)                                                                                                     \
    ::xt::Setup xt_ShotSetup()                                                                                          \
    {                                                                                                                   \
        return ::xt::Setup __VA_ARGS__;                                                                                 \
    }
#else
#define XT_MOD(...)                                                                                                     \
    BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID)                                                         \
    {                                                                                                                   \
        if (reason == DLL_PROCESS_ATTACH)                                                                               \
        {                                                                                                               \
            DisableThreadLibraryCalls(module);                                                                          \
            ::xt::Start(::xt::Setup __VA_ARGS__);                                                                       \
        }                                                                                                               \
        return TRUE;                                                                                                    \
    }                                                                                                                   \
    extern "C" __declspec(dllexport) bool xt_Shutdown()                                                                 \
    {                                                                                                                   \
        return ::xt::Stop();                                                                                            \
    }
#endif
