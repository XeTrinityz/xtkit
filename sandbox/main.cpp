#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <format>
#include <future>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>

#include "art.h"
#include "game.h"
#include "glyphs.h"
#include "gpu.h"
#include "pages.h"
#include "script.h"
#include "xt/core/log.h"
#include "xt/core/paths.h"
#include "xt/entry.h"
#include "xt/features/catalog.h"
#include "xt/features/ticker.h"
#include "xt/input/actions.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/novus/prompts.h"
#include "xt/render/render.h"

namespace
{
    using sandbox::Options;

    Options options;
    std::atomic<bool> started = false;

    void Usage()
    {
        std::printf(
            "xtsandbox [options]\n"
            "  --api d3d11|d3d12\n"
            "  --hdr off|pq|scrgb                            the colours the game's picture is in\n"
            "  --keys messages|raw|dinput|dinput-exclusive   how the game reads its keys\n"
            "  --key-snapshots                               DirectInput keys by GetDeviceState\n"
            "  --mouse messages|raw|raw-nolegacy|dinput      how the game reads its mouse\n"
            "  --mouse-snapshots                             DirectInput mouse by GetDeviceState\n"
            "  --recenter on|off                             mouse look that keeps the cursor in the middle\n"
            "  --pad none|xinput1_4|xinput1_3|xinput9_1_0|fake|fake-nested\n"
            "  --early                                       hook the kit in before the swap chain is made\n"
            "  --size WxH\n"
            "  --layout auto|keyboard|controller\n"
            "  --prompts auto|xbox|playstation              which pad's buttons the menu shows\n"
            "  --items N                                    how many entries the Spawn browser has, 240 by default\n"
            "  --contact-sheet                              every glyph with its name over the game\n"
            "  --camera-panel                               the free camera's controls over the game\n"
            "  --background                                 open behind everything and never take focus\n"
            "  --fresh                                       start from default settings\n"
            "  --welcomed                                    skip the welcome\n"
            "  --script FILE   play a test, then close. Its own --options lines count too.\n"
            "  --out DIR       where a script's shots go, runs/<script> beside the exe by default\n");
    }

    bool Parse(const std::vector<std::string>& args)
    {
        for (size_t i = 0; i < args.size(); ++i)
        {
            const std::string& arg = args[i];
            const auto value = [&]() -> std::string { return i + 1 < args.size() ? args[++i] : std::string(); };
            if (arg == "--api")
                options.api = value();
            else if (arg == "--hdr")
                options.hdr = value();
            else if (arg == "--keys")
                options.keys = value();
            else if (arg == "--key-snapshots")
                options.keySnapshots = true;
            else if (arg == "--mouse")
                options.mouse = value();
            else if (arg == "--mouse-snapshots")
                options.mouseSnapshots = true;
            else if (arg == "--recenter")
                options.recenter = value() != "off";
            else if (arg == "--pad")
                options.pad = value();
            else if (arg == "--early")
                options.early = true;
            else if (arg == "--size")
                sscanf_s(value().c_str(), "%dx%d", &options.width, &options.height);
            else if (arg == "--layout")
                options.layout = value();
            else if (arg == "--prompts")
                options.prompts = value();
            else if (arg == "--contact-sheet")
                options.contactSheet = true;
            else if (arg == "--camera-panel")
                options.cameraPanel = true;
            else if (arg == "--background")
                options.background = true;
            else if (arg == "--items")
                options.items = std::max(1, std::atoi(value().c_str()));
            else if (arg == "--fresh")
                options.fresh = true;
            else if (arg == "--welcomed")
                options.welcomed = true;
            else if (arg == "--script")
                options.script = value();
            else if (arg == "--out")
                options.out = value();
            else
            {
                std::printf("unknown option %s\n", arg.c_str());
                return false;
            }
        }
        return true;
    }

    // What the game sees, over the game, under the menu.
    void Overlay(ImDrawList* draw, const ImVec2& screen)
    {
        if (options.contactSheet)
        {
            sandbox::glyphs::DrawSheet(draw, screen);
            return;
        }
        if (options.cameraPanel)
            xt::novus::prompts::DrawCameraPanel(draw, screen, "Free Camera", "Speed x1.0", true);
        const sandbox::Seen seen = sandbox::game::Read();
        const std::string lines[] = {
            std::format("sandbox  {}  keys {}  mouse {}{}  pad {}", options.api, options.keys, options.mouse,
                options.recenter ? " recentred" : "", options.pad),
            std::format("game holds: {}", sandbox::game::Held()),
            std::format("game mouse travel {}  clicks {}  pad presses 0x{:04X}", seen.mouseTravel, seen.clicks,
                seen.padPressed),
            std::format("menu {}  layout {}  pointer {}", xt::input::MenuOpen() ? "open" : "closed",
                xt::input::KeyboardLayout() ? "keyboard" : "controller", xt::input::CursorMode() ? "on" : "off"),
        };
        // Bottom right, out of the way of the controller menu on the left.
        float y = screen.y - 8 - 18 * static_cast<float>(std::size(lines));
        for (const std::string& line : lines)
        {
            const float x = screen.x - 8 - ImGui::CalcTextSize(line.c_str()).x;
            draw->AddText(ImVec2(x + 1, y + 1), IM_COL32(0, 0, 0, 200), line.c_str());
            draw->AddText(ImVec2(x, y), IM_COL32(255, 255, 255, 230), line.c_str());
            y += 18;
        }
    }

    void ApplyStartOptions()
    {
        if (options.welcomed)
            for (const char* seen : {"settings.menu.welcomed", "settings.menu.hotkeytold"})
                if (auto* row = xt::catalog::Find(seen))
                    row->Load(xt::Stored{true});
        if (!options.layout.empty())
            if (auto* layout = xt::catalog::Find("settings.menu.layout"))
            {
                const char* name = options.layout == "keyboard" ? "Keyboard & Mouse"
                                   : options.layout == "controller" ? "Controller"
                                                                    : "Auto";
                layout->Load(xt::Stored{std::string(name)});
            }
        if (!options.prompts.empty())
            if (auto* prompts = xt::catalog::Find("settings.menu.prompts"))
            {
                const char* name = options.prompts == "xbox"          ? "Xbox"
                                   : options.prompts == "playstation" ? "PlayStation"
                                                                      : "Auto";
                prompts->Load(xt::Stored{std::string(name)});
            }
    }

    // The sandbox starts through the kit's own entry point, the same one XT_MOD gives a mod.
    xt::Setup Setup()
    {
        xt::Setup setup;
        setup.game = "Sandbox";
        setup.version = "0.1.0";
        setup.early = [] {
            xt::log::Info("sandbox: api {}, keys {}{}, mouse {}{}, pad {}{}", options.api, options.keys,
                options.keySnapshots ? " snapshots" : "", options.mouse, options.recenter ? " recentred" : "",
                options.pad, options.early ? ", early hooks" : "");
            if (options.fresh)
            {
                std::error_code error;
                std::filesystem::remove(xt::paths::DataDir() / "settings.toml", error);
            }
        };
        setup.pages = [] { sandbox::pages::Add(options.items); };
        setup.loaded = &ApplyStartOptions;
        setup.art = &sandbox::art::Load;
        setup.overlay = &Overlay;
        setup.start = [] {
            xt::log::Info("sandbox: started");
            started = true;
        };
        return setup;
    }

    LRESULT CALLBACK Proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        LRESULT result = 0;
        if (sandbox::game::OnMessage(window, message, wParam, lParam, result))
            return result;
        switch (message)
        {
        case WM_SIZE:
            sandbox::gpu::Resized();
            return 0;
        case WM_GETMINMAXINFO:
            // Lets a script make the window bigger than the screen, for 4K shots on a smaller monitor.
            reinterpret_cast<MINMAXINFO*>(lParam)->ptMaxTrackSize = POINT{8192, 8192};
            return 0;
        case WM_CLOSE:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wParam, lParam);
        }
    }

    HWND MakeWindow()
    {
        WNDCLASSEXW type{};
        type.cbSize = sizeof(type);
        type.lpfnWndProc = &Proc;
        type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = L"xtsandbox";
        RegisterClassExW(&type);
        RECT rect{0, 0, options.width, options.height};
        const DWORD style = WS_OVERLAPPEDWINDOW;
        AdjustWindowRect(&rect, style, FALSE);
        const std::wstring title = L"xtkit sandbox";
        return CreateWindowExW(0, type.lpszClassName, title.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT,
            rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, type.hInstance, nullptr);
    }
}

int main(int argc, char** argv)
{
    std::vector<std::string> args(argv + 1, argv + argc);
    if (!args.empty() && (args[0] == "-h" || args[0] == "--help"))
    {
        Usage();
        return 0;
    }
    // A script's own options first, so the command line can override them.
    for (size_t i = 0; i + 1 < args.size(); ++i)
        if (args[i] == "--script")
        {
            auto fromScript = sandbox::script::Options(args[i + 1]);
            args.insert(args.begin(), fromScript.begin(), fromScript.end());
            break;
        }
    if (!Parse(args))
    {
        Usage();
        return 2;
    }
    // A script starts the same every time unless it asks otherwise.
    if (!options.script.empty())
        options.fresh = true;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const HWND window = MakeWindow();
    if (!window)
        return 1;
    if (options.background)
        SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    else
        ShowWindow(window, SW_SHOWNORMAL);
    if (!sandbox::game::Start(window, options))
        std::printf("the game's input didn't all start, see the log\n");

    xt::Start(Setup());
    if (options.early)
    {
        // Gives up after a while, so a failed start shows in the log rather than as a hang.
        for (int i = 0; i < 500 && !xt::Hooked(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!sandbox::gpu::Start(window, options.api, options.hdr))
    {
        std::printf("%s didn't start\n", options.api.c_str());
        return 1;
    }

    std::future<int> played;
    if (!options.script.empty())
    {
        const std::filesystem::path script = options.script;
        const std::filesystem::path out =
            options.out.empty() ? xt::paths::ExeDir() / "runs" / script.stem() : std::filesystem::path(options.out);
        played = std::async(std::launch::async, [window, script, out] {
            return sandbox::script::Run(window, script, out,
                [] { return started && xt::render::Drawing(); });
        });
    }

    MSG message{};
    bool running = true;
    while (running)
    {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            if (message.message == WM_QUIT)
                running = false;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (!running)
            break;
        if (IsIconic(window))
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        sandbox::game::Frame();
        xt::ticker::Tick();
        const float turn = sandbox::game::Yaw() * 0.0174533f;
        const float tilt = sandbox::game::Pitch() / 80.0f;
        sandbox::gpu::Draw(0.15f + 0.1f * std::sin(turn), 0.18f + 0.1f * std::cos(turn), 0.25f + 0.1f * tilt);
    }

    if (!xt::Stop())
        std::printf("the kit didn't come out cleanly, see the log\n");
    sandbox::gpu::Stop();
    sandbox::game::Stop();
    DestroyWindow(window);
    const int result = played.valid() ? played.get() : 0;
    if (!options.script.empty() && result >= 0)
    {
        const std::filesystem::path out = options.out.empty()
                                              ? xt::paths::ExeDir() / "runs" / std::filesystem::path(options.script).stem()
                                              : std::filesystem::path(options.out);
        std::error_code error;
        std::filesystem::copy_file(xt::paths::DataDir() / "logs" / (xt::mod::Id() + ".log"), out / "Sandbox.log",
            std::filesystem::copy_options::overwrite_existing, error);
    }
    return result < 0 ? 3 : std::min(result, 100);
}
