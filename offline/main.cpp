// Draws the kit's real menu and toasts to pictures and checks how they act, with no window and no graphics API, so it
// can run while a game does.
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include <imgui.h>

#include "scene.h"
#include "stage.h"
#include "xt/core/paths.h"
#include "xt/dev/remote.h"
#include "xt/features/catalog.h"
#include "xt/features/ticker.h"
#include "xt/mod.h"
#include "xt/novus/look.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"
#include "xt/pages/settings.h"

// Last, since it makes `small` a macro and the theme has a token called that.
#include <objbase.h>
#include <timeapi.h>

namespace
{
    std::vector<offline::Scene> Scenes()
    {
        std::vector<offline::Scene> scenes;
        for (const auto& table : {offline::MenuScenes(), offline::BrowserScenes(), offline::HdrScenes(), offline::HotkeyScenes(),
                 offline::IconScenes(), offline::InputScenes(), offline::MarkerScenes(), offline::PadScenes(), offline::ToastScenes()})
            scenes.insert(scenes.end(), table.begin(), table.end());
        return scenes;
    }

    int Usage()
    {
        std::printf("xtoffline SCENE [options]\n"
                    "  --list                 every scene's name\n"
                    "  --serve                the sandbox's pages on the pipe, for dev/remote.py, until it's stopped\n"
                    "  --bench                what a frame costs in each layout, with the sandbox's pages\n"
                    "  --out DIR              where the pictures go, runs/<scene> beside the exe by default\n"
                    "  --backdrop day|night   what's behind the menu, plain grey by default\n");
        return 2;
    }

    // The pages with their ticks running and the pipe open, so a client can drive the rows with no game and no window.
    void Serve()
    {
        offline::stage::Menu(true, true);
        offline::stage::eachFrame = &xt::remote::Frame;
        xt::remote::Start();
        // Without it a short sleep lasts a whole 15 ms, and every command waits for a frame.
        timeBeginPeriod(1);
        for (;;)
        {
            xt::ticker::Tick();
            offline::stage::Steps(1);
            Sleep(1);
        }
    }

    // One that shows. DirectInput keeps a hidden one of its own.
    bool HasWindow()
    {
        bool found = false;
        EnumWindows(
            [](HWND window, LPARAM result) -> BOOL {
                DWORD process = 0;
                GetWindowThreadProcessId(window, &process);
                if (process == GetCurrentProcessId() && IsWindowVisible(window))
                    *reinterpret_cast<bool*>(result) = true;
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&found));
        return found;
    }

    void Play(const offline::Scene& scene, const std::filesystem::path& out, const std::string& backdrop)
    {
        using namespace xt;
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
        mod::Set("Sandbox", "0.1.0");
        novus::render::Fonts::Load();
        novus::ThemeStore::Load("custom");
        scene.pages();
        pages::AddReset(pages::AddSettings().tabs.front());
        catalog::Find("settings.menu.welcomed")->Load(Stored{true});
        catalog::Find("settings.menu.hotkeytold")->Load(Stored{true});
        novus::look::CheckNames();

        offline::stage::Start(out, backdrop);
        scene.play();
        offline::stage::Check(!HasWindow(), "no window opened");
        offline::stage::Stop();
        ImGui::DestroyContext();
    }
}

int main(int argc, char** argv)
{
    if (argc == 2 && std::string(argv[1]) == "--serve")
    {
        SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const auto scenes = offline::MenuScenes();
        Play({"serve", scenes.front().pages, &Serve}, xt::paths::ExeDir() / "runs" / "serve", {});
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "--bench")
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        Play({"bench", +[] {
                  offline::stage::open = false;
                  offline::MarkerScenes().front().pages();
                  offline::MenuScenes().front().pages();
              },
                 &offline::Bench},
            xt::paths::ExeDir() / "runs" / "bench", {});
        return 0;
    }
    std::string name;
    std::string backdrop;
    std::filesystem::path out;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--list")
        {
            for (const auto& scene : Scenes())
                std::printf("%s\n", scene.name);
            return 0;
        }
        if (arg == "--out" && i + 1 < argc)
            out = argv[++i];
        else if (arg == "--backdrop" && i + 1 < argc)
            backdrop = argv[++i];
        else if (name.empty() && !arg.starts_with("-"))
            name = arg;
        else
            return Usage();
    }
    if (!backdrop.empty() && backdrop != "day" && backdrop != "night")
        return Usage();
    const auto scenes = Scenes();
    const auto scene = std::ranges::find_if(scenes, [&](const auto& each) { return each.name == name; });
    if (scene == scenes.end())
        return Usage();
    if (out.empty())
        out = xt::paths::ExeDir() / "runs" / name;

    // A game that's running comes first.
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Play(*scene, out, backdrop);
    CoUninitialize();
    std::printf("%d failed\n", offline::stage::Failures());
    return std::min(offline::stage::Failures(), 100);
}
