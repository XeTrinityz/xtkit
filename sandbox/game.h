#pragma once

#include <windows.h>

#include <Xinput.h>

#include <string>
#include <vector>

// The stand-in game. It reads its input the way the chosen kind of game does and keeps a record of what reached it,
// so a test can tell what the menu let through.
namespace sandbox
{
    struct Options
    {
        // d3d11 or d3d12.
        std::string api = "d3d12";
        // off, pq or scrgb.
        std::string hdr = "off";
        // messages, raw, dinput or dinput-exclusive. Raw and exclusive DirectInput leave the window without key messages.
        std::string keys = "messages";
        // Snapshots with GetDeviceState instead of buffered events, for the DirectInput keys.
        bool keySnapshots = false;
        // messages, raw, raw-nolegacy or dinput. DirectInput holds the mouse exclusively.
        std::string mouse = "messages";
        // Snapshots for the DirectInput mouse too.
        bool mouseSnapshots = false;
        // Puts the cursor back in the middle every frame and keeps it in the window, like a game with mouse look.
        bool recenter = true;
        // none, xinput1_4, xinput1_3, xinput9_1_0, fake or fake-nested.
        std::string pad = "xinput1_4";
        // Hooks the kit in before the swap chain is made, like a mod loaded with the game.
        bool early = false;
        int width = 1280;
        int height = 720;
        // Settings and welcome for a run that should start the same every time.
        bool fresh = false;
        bool welcomed = false;
        // auto, keyboard or controller. Empty keeps the saved one.
        std::string layout;
        // auto, xbox or playstation. Empty keeps the saved one.
        std::string prompts;
        // How many entries the Spawn browser has.
        int items = 240;
        // Draws every glyph over the game, for the contact sheet.
        bool contactSheet = false;
        bool cameraPanel = false;
        // Opens behind every other window and never comes to the front, for driving it through the pipe.
        bool background = false;
        std::string script;
        std::string out;
    };

    // One thing the game was handed, in the way it reads its input.
    struct Event
    {
        enum class Kind
        {
            Key,
            Button,
            Wheel,
            Move,
            Character,
        };
        Kind kind;
        // The virtual key, the button from 1 to 5 or the character.
        UINT code = 0;
        bool down = false;
    };

    // What reached the game since the last Forget. Any thread.
    struct Seen
    {
        std::vector<Event> events;
        bool key[256]{};
        std::wstring typed;
        long mouseTravel = 0;
        int clicks = 0;
        WORD padPressed = 0;
    };

    namespace game
    {
        // On the window's thread, after the window is made and before the loop.
        bool Start(HWND window, const Options& options);
        void Stop();
        // Once a frame on the window's thread, before drawing.
        void Frame();
        // Handles what the game reads from its window. True when the message was the game's.
        bool OnMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result);

        // A raw event the game read by itself, out of a buffer.
        void OnRaw(const RAWINPUT& raw);

        Seen Read();
        // Every event so far on one line, "nothing" when there's none.
        std::string Describe(const std::vector<Event>& events);
        // Whether the game thinks a key or a mouse button is down. Not cleared by Forget.
        bool Holds(Event::Kind kind, UINT code);
        bool HoldsAnything();
        void Forget();
        // For the screen: how far the camera turned, which follows the mouse and the right stick.
        float Yaw();
        float Pitch();
        // What the game sees held right now, for the overlay.
        std::string Held();

        // The fake pad's state, for scripts. False when the game isn't on a fake pad.
        bool SetFakePad(const XINPUT_GAMEPAD& pad);
    }
}
