#include "xt/input/camera.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace xt::input::camera
{
    namespace
    {
        constexpr float MouseDegrees = 0.07f;
        constexpr float WheelStep = 1.25f;
        constexpr float FastFactor = 4.0f;

        std::atomic<bool> captured = false;

        enum Key
        {
            Forward,
            Back,
            Left,
            Right,
            Up,
            Down,
            Fast,
            Teleport,
            KeyCount,
        };
        bool held[KeyCount]{};
        float mouseX = 0;
        float mouseY = 0;
        int wheel = 0;
        bool pressedTeleport = false;

        struct Pad
        {
            float leftX = 0, leftY = 0, rightX = 0, rightY = 0, leftTrigger = 0, rightTrigger = 0;
        };
        // One per reader, since a pad seen through Steam Input reports to both and one of them may read it at rest.
        Pad pads[2];

        int KeyOf(WPARAM key)
        {
            switch (key)
            {
            case 'W':
                return Forward;
            case 'S':
                return Back;
            case 'A':
                return Left;
            case 'D':
                return Right;
            case 'E':
            case VK_SPACE:
                return Up;
            case 'Q':
            case VK_CONTROL:
                return Down;
            case VK_SHIFT:
                return Fast;
            case 'T':
                return Teleport;
            default:
                return -1;
            }
        }

        bool IsButtonDown(UINT message)
        {
            return message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN ||
                   message == WM_XBUTTONDOWN || message == WM_LBUTTONDBLCLK || message == WM_RBUTTONDBLCLK ||
                   message == WM_MBUTTONDBLCLK || message == WM_XBUTTONDBLCLK;
        }

        float Axis(bool positive, bool negative)
        {
            return static_cast<float>(positive) - static_cast<float>(negative);
        }

        // The bigger of the keys and the stick, so either can drive the camera.
        float Larger(float a, float b)
        {
            return std::abs(a) >= std::abs(b) ? a : b;
        }
    }

    void SetCaptured(bool on)
    {
        captured = on;
        mouseX = mouseY = 0;
        pads[0] = pads[1] = {};
        pressedTeleport = false;
    }

    bool Captured()
    {
        return captured;
    }

    Motion Take()
    {
        const Pad& a = pads[0];
        const Pad& b = pads[1];
        const Pad pad{Larger(a.leftX, b.leftX), Larger(a.leftY, b.leftY), Larger(a.rightX, b.rightX),
            Larger(a.rightY, b.rightY), std::max(a.leftTrigger, b.leftTrigger), std::max(a.rightTrigger, b.rightTrigger)};

        Motion motion;
        motion.forward = Larger(Axis(held[Forward], held[Back]), pad.leftY);
        motion.right = Larger(Axis(held[Right], held[Left]), pad.leftX);
        motion.up = Larger(Axis(held[Up], held[Down]), pad.rightTrigger - pad.leftTrigger);
        motion.yaw = mouseX * MouseDegrees;
        motion.pitch = -mouseY * MouseDegrees;
        motion.yawRate = pad.rightX;
        motion.pitchRate = pad.rightY;
        motion.speed = std::pow(WheelStep, static_cast<float>(wheel)) * (held[Fast] ? FastFactor : 1.0f);
        mouseX = mouseY = 0;
        return motion;
    }

    bool TakeTeleport()
    {
        return std::exchange(pressedTeleport, false);
    }

    void PressTeleport()
    {
        if (captured)
            pressedTeleport = true;
    }

    bool OnMessage(UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_KILLFOCUS)
        {
            std::fill(std::begin(held), std::end(held), false);
            return false;
        }
        if (message == WM_KEYUP || message == WM_SYSKEYUP)
        {
            if (const int key = KeyOf(wParam); key >= 0)
                held[key] = false;
            return false;
        }
        if (!captured)
            return false;

        if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN)
        {
            const int key = KeyOf(wParam);
            if (key < 0)
                return false;
            // Goes by the key's own held state, since repeats don't all carry the repeat bit.
            if (key == Teleport && !held[key])
                pressedTeleport = true;
            held[key] = true;
            return true;
        }
        if (message == WM_INPUT)
        {
            RAWINPUT raw{};
            UINT size = sizeof(raw);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) ==
                    static_cast<UINT>(-1) ||
                raw.header.dwType != RIM_TYPEMOUSE)
                return false;
            if (!(raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
            {
                mouseX += static_cast<float>(raw.data.mouse.lLastX);
                mouseY += static_cast<float>(raw.data.mouse.lLastY);
            }
            return true;
        }
        if (message == WM_MOUSEWHEEL)
        {
            wheel = std::clamp(wheel + (GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? 1 : -1), -10, 10);
            return true;
        }
        return message == WM_MOUSEMOVE || IsButtonDown(message);
    }

    void OnPad(PadReader reader, float leftX, float leftY, float rightX, float rightY, float leftTrigger,
        float rightTrigger)
    {
        pads[static_cast<int>(reader)] = {leftX, leftY, rightX, rightY, leftTrigger, rightTrigger};
    }
}
