#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "picture.h"
#include "xt/input/actions.h"

// The menu with no window behind it. A scene sets where the pointer is and what's open, runs frames and takes shots.
// Frames are a 60th of a second to the menu however long they take, so a scene is over in a moment.
namespace offline::stage
{
    // The keyboard and mouse layout, or the controller one.
    extern bool desk;
    extern bool open;
    extern ImVec2 mouse;
    extern bool button;
    extern bool rightButton;
    extern float frameTime;
    // The Opacity setting, on what a shot shows. The kit puts it on as the frame goes to the screen.
    extern float opacity;
    // Whose buttons the controller layout shows.
    extern xt::input::Device pad;
    // Inside every frame, before the menu draws.
    extern std::function<void()> eachFrame;
    // Around the toasts the last frame drew. Empty when there were none.
    extern ImRect toasts;

    // Off the screen, for a layout with no pointer.
    inline constexpr ImVec2 Nowhere{-FLT_MAX, -FLT_MAX};

    void Start(std::filesystem::path out, std::string backdrop);
    void Stop();

    void Steps(int frames);
    // The next frame, as a picture.
    void Shot(const std::string& name);
    // A page's or a tab's name as part of a picture's.
    std::string FileName(std::string text);
    // The next frame with nothing behind it, see-through where the menu doesn't draw.
    Picture Cutout();
    void Check(bool ok, const std::string& what);
    int Failures();

    // The screen, and the desktop's scale when it's more than the height gives.
    void Size(int width, int height, float dpi = 0);
    // Menu Scale, in percent.
    void Scale(float percent);
    // Puts a layout on a page's tab, open or closed, and waits until it's still.
    void Menu(bool deskLayout, bool isOpen, int page = 0, int tab = 0);
    // Waits for the browser art on screen, which loads on a thread.
    void WaitForArt();

    void Click();
    void ClickAt(ImVec2 at);
    void RightClickAt(ImVec2 at);
    void Drag(ImVec2 from, ImVec2 to);
    // A pad button. The keyboard and mouse layout only takes one after InFront.
    void Press(xt::input::Action action);
    // Windows says a window of this process is in front from here on.
    void InFront();

    void* Exported(const wchar_t* module, const char* name);
    // Makes a function answer with another, in this process only.
    void Answer(void* function, uintptr_t with);
    template <class Fn>
    void Answer(void* function, Fn* with)
    {
        Answer(function, reinterpret_cast<uintptr_t>(with));
    }

    // Draws the kit's widgets in a panel of their own from now on, for a scene about one widget. Empty stops it.
    void Panel(ImVec2 size, std::function<void()> draw);
}
