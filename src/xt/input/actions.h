#pragma once

#include <string>
#include <vector>
#include <windows.h>

#include <imgui.h>

// The window procedure runs on the game thread and the menu on the render thread. Input crosses
// over through these queues and nothing else.
namespace xt::input
{
    enum class Action
    {
        Up,
        Down,
        Left,
        Right,
        Select,
        Back,
        PrevTab,
        NextTab,
        // Puts the focused row back to its default.
        Reset,
        // Opens the focused row's own actions.
        Options,
        // Asks for a hotkey for the row that's pointed at. The keyboard and mouse layout only.
        Hotkey,
    };

    // What the menu was last driven with, for the key strip.
    enum class Device
    {
        Keyboard,
        Xbox,
        PlayStation,
    };

    struct Press
    {
        Action action;
        // A held key repeating. Some moves only happen on a fresh press.
        bool repeat = false;
        // From a pad. The keyboard and mouse layout takes these even with its pointer off.
        bool pad = false;
    };

    struct Pointer
    {
        ImVec2 position;
        float wheel = 0;
        bool down = false;
        bool pressed = false;
        bool released = false;
    };

    void Push(Action action, bool repeat = false, bool pad = false);
    // A direction went down or came back up. While it's held, Tick repeats it after 400 ms and then every 90 ms, the
    // same for a key, a D-pad and a stick.
    void Hold(Action direction, bool held, bool pad = false);
    // Once per frame on the render thread.
    void Tick();
    void SetLastDevice(Device device);
    Device LastDevice();
    // How far the mouse moved, in counts or pixels. Enough of it in a short time makes the keyboard and mouse the last
    // device, so a bump of the desk doesn't.
    void MouseUsed(int travel);
    // Whether the window in front is one of the game's. Input read outside the window, like a pad or a polled key,
    // only counts then.
    bool Focused();
    void PushWheel(float notches);
    void PushButton(bool down);

    // Each takes everything since the last call, once per frame on the render thread.
    std::vector<Press> TakeActions();
    Pointer TakePointer(HWND window);

    // Drops everything queued and lets go of the button.
    void Clear();

    // While the menu has a box open to type in, the keyboard types into it and the game gets none of it. Set from the
    // render thread, read by the window on the game thread.
    void SetTyping(bool value);
    bool Typing();
    // Characters as the window gets them, '\b' included for backspace.
    void PushText(wchar_t character);
    std::wstring TakeText();
}
