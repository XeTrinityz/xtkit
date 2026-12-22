#include "xt/input/actions.h"

#include <atomic>
#include <mutex>

#include "xt/input/oscursor.h"
#include "xt/input/wndproc.h"

namespace xt::input
{
    namespace
    {
        constexpr ULONGLONG RepeatDelayMs = 400;
        constexpr ULONGLONG RepeatRateMs = 90;
        constexpr int MouseTravel = 32;
        constexpr ULONGLONG MouseWindowMs = 300;

        bool repeating = false;
        bool repeatPad = false;
        Action repeatAction = Action::Up;
        ULONGLONG repeatAt = 0;
        std::atomic<int> travelled = 0;
        std::atomic<ULONGLONG> travelAt = 0;

        std::mutex lock;
        std::vector<Press> actions;
        float wheel = 0;
        bool down = false;
        bool pressed = false;
        bool released = false;
        std::atomic<Device> lastDevice = Device::Keyboard;
        std::atomic<bool> typing = false;
        std::wstring text;
    }

    void SetTyping(bool value)
    {
        typing = value;
    }

    bool Typing()
    {
        return typing;
    }

    void PushText(wchar_t character)
    {
        std::scoped_lock guard(lock);
        text.push_back(character);
    }

    std::wstring TakeText()
    {
        std::scoped_lock guard(lock);
        std::wstring taken;
        taken.swap(text);
        return taken;
    }

    void SetLastDevice(Device device)
    {
        if (lastDevice.exchange(device) != device)
            DeviceChanged();
    }

    void MouseUsed(int travel)
    {
        if (lastDevice == Device::Keyboard)
            return;
        const ULONGLONG now = GetTickCount64();
        if (now - travelAt.exchange(now) > MouseWindowMs)
            travelled = 0;
        if ((travelled += travel) >= MouseTravel && Focused())
        {
            travelled = 0;
            SetLastDevice(Device::Keyboard);
        }
    }

    bool Focused()
    {
        DWORD process = 0;
        const HWND front = GetForegroundWindow();
        return front && GetWindowThreadProcessId(front, &process) && process == GetCurrentProcessId();
    }

    void Hold(Action direction, bool held, bool pad)
    {
        std::scoped_lock guard(lock);
        if (held)
        {
            repeating = true;
            repeatPad = pad;
            repeatAction = direction;
            repeatAt = GetTickCount64() + RepeatDelayMs;
        }
        else if (repeatAction == direction)
            repeating = false;
    }

    void Tick()
    {
        std::scoped_lock guard(lock);
        const ULONGLONG now = GetTickCount64();
        if (!repeating || now < repeatAt)
            return;
        actions.push_back(Press{repeatAction, true, repeatPad});
        repeatAt = now + RepeatRateMs;
    }

    Device LastDevice()
    {
        return lastDevice;
    }

    void Push(Action action, bool repeat, bool pad)
    {
        std::scoped_lock guard(lock);
        actions.push_back(Press{action, repeat, pad});
    }

    void PushWheel(float notches)
    {
        std::scoped_lock guard(lock);
        wheel += notches;
    }

    void PushButton(bool value)
    {
        std::scoped_lock guard(lock);
        if (value == down)
            return;
        down = value;
        // Kept as edges, so a click that starts and ends between two frames still counts.
        (value ? pressed : released) = true;
    }

    std::vector<Press> TakeActions()
    {
        std::scoped_lock guard(lock);
        std::vector<Press> taken;
        taken.swap(actions);
        return taken;
    }

    Pointer TakePointer(HWND window)
    {
        Pointer pointer;
        POINT cursor{};
        if (oscursor::Position(cursor) && ScreenToClient(window, &cursor))
            pointer.position = ImVec2(static_cast<float>(cursor.x), static_cast<float>(cursor.y));

        std::scoped_lock guard(lock);
        pointer.wheel = wheel;
        pointer.down = down;
        pointer.pressed = pressed;
        pointer.released = released;
        wheel = 0;
        pressed = false;
        released = false;
        return pointer;
    }

    void Clear()
    {
        std::scoped_lock guard(lock);
        actions.clear();
        repeating = false;
        text.clear();
        wheel = 0;
        released = down;
        down = false;
        pressed = false;
    }
}
