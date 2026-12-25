// <Mod>Dev.asi, built by xtkit_hotload. Loads plugins\<Mod>\dev\<Mod>.asi and loads it again whenever a build replaces
// it, so a change is in the running game without a restart. Dev only. It is never shipped.

#include <windows.h>

#include <share.h>

#include <cstdio>
#include <filesystem>
#include <format>
#include <string>

#ifndef XT_HOTLOAD_ID
#error XT_HOTLOAD_ID must name the mod, like ThatDaysGoneMod
#endif

namespace fs = std::filesystem;

namespace
{
    constexpr DWORD PollMs = 500;
    constexpr const wchar_t* Id = L"" XT_HOTLOAD_ID;

    FILE* logFile = nullptr;

    template <class... Args>
    void Log(std::format_string<Args...> format, Args&&... args)
    {
        if (!logFile)
            return;
        SYSTEMTIME time;
        GetLocalTime(&time);
        const std::string text = std::format(format, std::forward<Args>(args)...);
        std::fprintf(logFile, "%02u:%02u:%02u.%03u %s\n", time.wHour, time.wMinute, time.wSecond, time.wMilliseconds,
            text.c_str());
        std::fflush(logFile);
    }

    fs::path ExeDir()
    {
        std::wstring buffer(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
            if (length < buffer.size())
            {
                buffer.resize(length);
                return fs::path(buffer).parent_path();
            }
            buffer.resize(buffer.size() * 2);
        }
    }

    // True when nothing has the file open for writing, so the copy into place is done.
    bool WriteFinished(const fs::path& file)
    {
        HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return false;
        CloseHandle(handle);
        return true;
    }

    // True when the copy let go of the game and was unloaded, so its file can go.
    bool Unload(HMODULE module)
    {
        using ShutdownFn = bool (*)();
        const auto shutdown = reinterpret_cast<ShutdownFn>(GetProcAddress(module, "xt_Shutdown"));
        if (!shutdown)
        {
            Log("the loaded copy has no xt_Shutdown export, it stays loaded");
            return false;
        }
        if (!shutdown())
        {
            Log("the loaded copy didn't come out cleanly, it stays loaded");
            return false;
        }
        FreeLibrary(module);
        return true;
    }

    DWORD WINAPI Watch(LPVOID)
    {
        const fs::path plugins = ExeDir() / L"plugins";
        const fs::path data = plugins / Id;
        const fs::path devDir = data / L"dev";
        const fs::path watched = devDir / (std::wstring(Id) + L".asi");
        // The loaded copies are .dll, so the ASI loader never picks them up.
        const fs::path liveDir = devDir / L"live";

        std::error_code ec;
        fs::create_directories(data / L"logs", ec);
        logFile = _wfsopen((data / L"logs" / (std::wstring(Id) + L"Dev.log")).c_str(), L"w", _SH_DENYWR);

        // Two copies in one game would hook everything twice.
        if (fs::exists(plugins / (std::wstring(Id) + L".asi"), ec))
        {
            Log("plugins\\{}.asi is installed too. Move it to plugins\\{}\\dev to hot load. The loader is off",
                fs::path(Id).string(), fs::path(Id).string());
            return 0;
        }

        fs::remove_all(liveDir, ec);
        fs::create_directories(liveDir, ec);
        Log("watching {}", watched.string());

        HMODULE module = nullptr;
        fs::path moduleFile;
        fs::file_time_type loadedTime{};
        int generation = 0;

        for (;; Sleep(PollMs))
        {
            const auto time = fs::last_write_time(watched, ec);
            if (ec || time == loadedTime)
                continue;
            // A copy still in progress shows a newer time on the next poll.
            Sleep(PollMs);
            if (fs::last_write_time(watched, ec) != time || ec || !WriteFinished(watched))
                continue;

            if (module)
            {
                if (Unload(module))
                {
                    Log("unloaded generation {}", generation);
                    fs::remove(moduleFile, ec);
                    module = nullptr;
                }
                else
                {
                    // Loading another over one that's still hooked would run both.
                    loadedTime = time;
                    continue;
                }
            }

            ++generation;
            moduleFile = liveDir / std::format(L"{}.{}.dll", Id, generation);
            loadedTime = time;
            if (!fs::copy_file(watched, moduleFile, fs::copy_options::overwrite_existing, ec))
            {
                Log("copy failed: {}", ec.message());
                continue;
            }
            module = LoadLibraryW(moduleFile.c_str());
            if (module)
                Log("loaded generation {}", generation);
            else
                Log("LoadLibrary failed, error {}", GetLastError());
        }
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(module);
        if (HANDLE thread = CreateThread(nullptr, 0, Watch, nullptr, 0, nullptr))
            CloseHandle(thread);
    }
    return TRUE;
}
