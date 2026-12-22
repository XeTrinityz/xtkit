#pragma once

#include <string>
#include <string_view>

// Which game the mod is for. Every mod is "That <Game> Mod", and the kit draws that title, the mark and the About page
// the same way in every game.
namespace xt::mod
{
    // First thing at start, before the log opens. The game's name the way players write it, like "Pacific Drive".
    void Set(std::string_view game, std::string_view version);

    const std::string& Game();
    // "That Pacific Drive Mod".
    const std::string& Name();
    const std::string& Version();
    // The name with nothing but letters and digits, like "ThatPacificDriveMod". For the log, the data folder and
    // window messages.
    const std::string& Id();
    // The id in UTF-16, for Windows calls.
    std::wstring WideId();
}
