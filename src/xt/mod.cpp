#include "xt/mod.h"

#include <cctype>

#include <windows.h>

namespace xt::mod
{
    namespace
    {
        std::string game = "Game";
        std::string name = "That Game Mod";
        std::string version = "0.0.0";
        std::string id = "ThatGameMod";
    }

    void Set(std::string_view gameName, std::string_view modVersion)
    {
        game = gameName;
        name = "That " + game + " Mod";
        version = modVersion;
        id.clear();
        for (const char c : name)
            if (std::isalnum(static_cast<unsigned char>(c)))
                id += c;
    }

    const std::string& Game()
    {
        return game;
    }

    const std::string& Name()
    {
        return name;
    }

    const std::string& Version()
    {
        return version;
    }

    const std::string& Id()
    {
        return id;
    }

    std::wstring WideId()
    {
        const int length = MultiByteToWideChar(CP_UTF8, 0, id.data(), static_cast<int>(id.size()), nullptr, 0);
        std::wstring wide(static_cast<size_t>(length), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, id.data(), static_cast<int>(id.size()), wide.data(), length);
        return wide;
    }
}
