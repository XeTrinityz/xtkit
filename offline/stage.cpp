#include "stage.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "picture.h"
#include "xt/core/paths.h"
#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/novus/anim.h"
#include "xt/novus/chrome.h"
#include "xt/novus/color.h"
#include "xt/novus/notify.h"
#include "xt/novus/pad.h"
#include "xt/novus/shell.h"
#include "xt/novus/support.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"
#include "xt/ui/icons.h"
#include "xt/ui/markers.h"
#include "xt/ui/thumbs.h"

namespace offline::stage
{
    using namespace xt;

    bool desk = true;
    bool open = true;
    ImVec2 mouse = Nowhere;
    bool button = false;
    bool rightButton = false;
    float frameTime = 1.0f / 60.0f;
    float opacity = 1.0f;
    input::Device pad = input::Device::Xbox;
    std::function<void()> eachFrame;
    ImRect toasts;

    namespace
    {
        std::filesystem::path outDir;
        std::string backdropKind;
        Picture backdrop;
        float desktopScale = 0;
        int failures = 0;
        ImVec2 panelSize;
        std::function<void()> panel;

        // There's no graphics API to hand the textures to. They stay in memory, where the rasteriser reads them.
        void TakeTextures()
        {
            for (ImTextureData* texture : ImGui::GetPlatformIO().Textures)
            {
                if (texture->Status == ImTextureStatus_WantDestroy)
                    texture->SetStatus(ImTextureStatus_Destroyed);
                else if (texture->Status != ImTextureStatus_OK && texture->Status != ImTextureStatus_Destroyed)
                {
                    texture->SetTexID(1);
                    texture->SetStatus(ImTextureStatus_OK);
                }
            }
        }

        // The same frame as novus::menu::Frame. That one asks the window procedure which layout is up and for the DPI,
        // and it saves the settings, so it can't run with no window.
        void Step()
        {
            ui::icons::Upload();
            ui::thumbs::Upload();
            ImGuiIO& io = ImGui::GetIO();
            io.DeltaTime = frameTime;
            io.AddMousePosEvent(mouse.x, mouse.y);
            io.AddMouseButtonEvent(0, button);
            io.AddMouseButtonEvent(1, rightButton);
            ImGui::NewFrame();
            for (const auto& page : catalog::Pages())
                for (const auto& tab : page.tabs)
                    if (tab.browser)
                        tab.browser->Sync();
            if (eachFrame)
                eachFrame();
            novus::Anim::NewFrame(io.DeltaTime);
            static const auto scale = dynamic_cast<const Slider*>(catalog::Find("settings.menu.scale"));
            novus::ThemeStore::Resolve(io.DisplaySize.y, std::max({desktopScale, 1.0f, io.DisplaySize.y / 1080.0f}),
                scale ? scale->Value() / 100.0f : 1.0f);

            input::SetLastDevice(desk ? input::Device::Keyboard : pad);
            static bool wasDesk = desk;
            if (desk != wasDesk)
            {
                int page = 0;
                int tab = 0;
                if (wasDesk ? novus::Where(page, tab) : novus::pad::Where(page, tab))
                {
                    if (desk)
                        novus::Show(page, tab);
                    else if (tab >= 0)
                        novus::pad::Show(page, tab);
                }
                wasDesk = desk;
            }
            novus::Frame(open && desk && !panel);
            novus::pad::Frame(open && !desk && !panel);
            if (panel)
            {
                novus::PanelFlags flags;
                flags.closable = false;
                flags.resizable = false;
                bool keep = true;
                if (novus::PanelBegin("Widgets", &keep, flags, panelSize))
                {
                    const float margin = novus::T().space.lg;
                    novus::Spacer(margin);
                    ImGui::Indent(margin);
                    novus::PushColumnWidth(ImGui::GetContentRegionAvail().x - margin);
                    panel();
                    novus::PopColumnWidth();
                    ImGui::Unindent(margin);
                    novus::PanelEnd();
                }
            }

            const ImDrawList* front = ImGui::GetForegroundDrawList();
            // The controller's sheet is on the same list, so only what comes after it is toasts.
            const int before = front->VtxBuffer.Size;
            novus::Notify::Draw(desk);
            toasts = ImRect(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
            for (int i = before; i < front->VtxBuffer.Size; ++i)
                toasts.Add(front->VtxBuffer[i].pos);
            markers::Draw(ImGui::GetBackgroundDrawList(), io.DisplaySize);
            ImGui::Render();
            TakeTextures();
        }
    }

    void Start(std::filesystem::path out, std::string backdropName)
    {
        outDir = std::move(out);
        backdropKind = std::move(backdropName);
        std::filesystem::create_directories(outDir);
        // These show by the layout the window procedure has, which is always the controller's here.
        for (const char* id : {"settings.menu.side", "settings.menu.prompts"})
            catalog::Find(id)->hidden = [] { return desk; };
        Size(1920, 1080);
        Steps(5);
    }

    void Stop()
    {
        ui::thumbs::Shutdown();
    }

    void Steps(int frames)
    {
        while (frames-- > 0)
            Step();
    }

    std::string FileName(std::string text)
    {
        for (char& c : text)
            c = c == ' ' ? '-' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    }

    void Shot(const std::string& name)
    {
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        const int width = static_cast<int>(size.x);
        const int height = static_cast<int>(size.y);
        if (backdrop.width != width || backdrop.height != height)
            backdrop = Backdrop(backdropKind, width, height);
        Picture picture = backdrop;
        Step();
        if (opacity < 1.0f)
            for (ImDrawList* list : ImGui::GetDrawData()->CmdLists)
                for (ImDrawVert& vertex : list->VtxBuffer)
                    vertex.col = novus::Col::Alpha(vertex.col, opacity);
        Rasterise(ImGui::GetDrawData(), picture);
        const auto file = outDir / (name + ".png");
        if (Save(picture, file))
            std::printf("shot  %s\n", paths::Text(file).c_str());
        else
            Check(false, "couldn't write " + paths::Text(file));
    }

    Picture Cutout()
    {
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        Picture picture = Clear(static_cast<int>(size.x), static_cast<int>(size.y));
        Step();
        Rasterise(ImGui::GetDrawData(), picture);
        return picture;
    }

    void Check(bool ok, const std::string& what)
    {
        std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
        if (!ok)
            ++failures;
    }

    int Failures()
    {
        return failures;
    }

    void Size(int width, int height, float dpi)
    {
        ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
        desktopScale = dpi;
    }

    void Scale(float percent)
    {
        dynamic_cast<Slider&>(*catalog::Find("settings.menu.scale")).SetValue(percent);
    }

    void Menu(bool deskLayout, bool isOpen, int page, int tab)
    {
        desk = deskLayout;
        open = isOpen;
        Steps(1);
        novus::Show(page, tab);
        novus::pad::Show(page, tab);
        Steps(60);
    }

    void WaitForArt()
    {
        for (int still = 0, last = -1; still < 5;)
        {
            Steps(2);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            const int now = ui::thumbs::Loaded();
            still = now == last ? still + 1 : 0;
            last = now;
        }
    }

    void Click()
    {
        button = true;
        Steps(2);
        button = false;
        Steps(2);
    }

    void ClickAt(ImVec2 at)
    {
        mouse = at;
        Steps(3);
        Click();
    }

    void RightClickAt(ImVec2 at)
    {
        mouse = at;
        Steps(3);
        rightButton = true;
        Steps(2);
        rightButton = false;
        Steps(2);
    }

    void Drag(ImVec2 from, ImVec2 to)
    {
        mouse = from;
        Steps(3);
        button = true;
        Steps(3);
        for (int i = 1; i <= 10; ++i)
        {
            mouse = ImLerp(from, to, static_cast<float>(i) / 10.0f);
            Steps(1);
        }
        button = false;
        Steps(3);
    }

    void Press(input::Action action)
    {
        input::Push(action, false, true);
        Steps(30);
    }

    void InFront()
    {
        // It has no picture and nobody can see it. The kit only asks whose it is.
        static const HWND window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
        Answer(Exported(L"user32.dll", "GetForegroundWindow"), +[]() -> HWND { return window; });
    }

    void* Exported(const wchar_t* module, const char* name)
    {
        return reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(module), name));
    }

    void Answer(void* function, uintptr_t with)
    {
        // A jump at its start. The kit's own hooks go on top of it.
        BYTE jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};
        std::memcpy(jump + 2, &with, sizeof(with));
        DWORD was = 0;
        if (!function || !VirtualProtect(function, sizeof(jump), PAGE_EXECUTE_READWRITE, &was))
        {
            Check(false, "a stand-in for Windows didn't go in");
            std::exit(1);
        }
        std::memcpy(function, jump, sizeof(jump));
        VirtualProtect(function, sizeof(jump), was, &was);
        FlushInstructionCache(GetCurrentProcess(), function, sizeof(jump));
    }

    void Panel(ImVec2 size, std::function<void()> draw)
    {
        panelSize = size;
        panel = std::move(draw);
        Steps(30);
    }
}
