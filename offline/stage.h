#pragma once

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
    extern float frameTime;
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
    void Drag(ImVec2 from, ImVec2 to);
    // A pad button, in the controller layout.
    void Press(xt::input::Action action);

    // Draws the kit's widgets in a panel of their own from now on, for a scene about one widget. Empty stops it.
    void Panel(ImVec2 size, std::function<void()> draw);
}
