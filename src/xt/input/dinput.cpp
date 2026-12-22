#include "xt/input/dinput.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <windows.h>

#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>

#include <imgui.h>

#include "xt/core/hooks.h"
#include "xt/core/log.h"
#include "xt/input/actions.h"
#include "xt/input/keyboard.h"
#include "xt/input/oscursor.h"
#include "xt/input/wndproc.h"
#include "xt/render/render.h"

namespace xt::input::dinput
{
    namespace
    {
        // IDirectInputDevice8 slots. The A and W interfaces share the layout.
        constexpr int GetDeviceStateIndex = 9;
        constexpr int GetDeviceDataIndex = 10;

        using GetStateFn = HRESULT(STDMETHODCALLTYPE*)(void* self, DWORD size, void* data);
        using GetDataFn = HRESULT(STDMETHODCALLTYPE*)(void* self, DWORD size, DIDEVICEOBJECTDATA* data, DWORD* count, DWORD flags);

        // One detour per interface, since A and W may or may not share the same functions.
        GetStateFn originalStateW = nullptr;
        GetStateFn originalStateA = nullptr;
        GetDataFn originalDataW = nullptr;
        GetDataFn originalDataA = nullptr;

        // DirectInput can be read from more than one thread.
        std::mutex keyLock;
        std::array<bool, 256> keyDown{};
        // Keys the menu has, by DirectInput code. The game reads them as up until they are let go.
        std::array<bool, 256> hidden{};
        // Once buffered events show up, snapshots are ignored, so a press never counts twice.
        std::atomic<bool> buffered = false;

        // A DirectInput code is the key's scan code with the extended bit moved to 0x80.
        UINT VirtualKey(DWORD key)
        {
            static const auto table = [] {
                std::array<UINT, 256> made{};
                for (UINT code = 0; code < 256; ++code)
                    made[code] = MapVirtualKeyW((code & 0x7F) | ((code & 0x80) ? 0xE000 : 0), MAPVK_VSC_TO_VK_EX);
                return made;
            }();
            return table[key];
        }

        // The keyboard and mouse menu's pointer. A game that holds the mouse exclusively gets no mouse messages and the
        // Windows cursor stays put, so the mouse's own counts move this one, which ImGui draws. Under keyLock.
        ImVec2 pointer;
        std::array<bool, 8> buttonsDown{};
        std::atomic<bool> drivesPointer = false;

        void LogMouse(const char* how)
        {
            static std::atomic<bool> logged = false;
            if (!logged.exchange(true))
                log::Info("input mouse read from DirectInput {}", how);
        }

        // With keyLock held. Hands ImGui what the mouse did while the keyboard and mouse menu is open. A button is -1
        // when it didn't change, else whether it's down.
        void FeedPointer(float dx, float dy, float wheel, const std::array<int, 8>& buttons)
        {
            std::scoped_lock held(render::InputLock());
            if (!ImGui::GetCurrentContext())
                return;
            ImGuiIO& io = ImGui::GetIO();
            if (!drivesPointer.exchange(true))
            {
                pointer = ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
                io.AddMousePosEvent(pointer.x, pointer.y);
                log::Info("input menu pointer follows the DirectInput mouse");
                oscursor::SetDrawn(true);
                RequestPointer();
            }
            if (dx != 0 || dy != 0)
            {
                pointer.x = std::clamp(pointer.x + dx, 0.0f, std::max(0.0f, io.DisplaySize.x - 1));
                pointer.y = std::clamp(pointer.y + dy, 0.0f, std::max(0.0f, io.DisplaySize.y - 1));
                io.AddMousePosEvent(pointer.x, pointer.y);
            }
            if (wheel != 0)
                io.AddMouseWheelEvent(0, wheel / WHEEL_DELTA);
            for (int i = 0; i < ImGuiMouseButton_COUNT; ++i)
                if (buttons[i] >= 0 && buttonsDown[i] != (buttons[i] != 0))
                {
                    buttonsDown[i] = buttons[i] != 0;
                    io.AddMouseButtonEvent(i, buttonsDown[i]);
                }
        }

        // With keyLock held. Once the menu closes, the pointer is the game's again.
        void ReleasePointer()
        {
            if (!drivesPointer.exchange(false))
                return;
            oscursor::SetDrawn(false);
            std::scoped_lock held(render::InputLock());
            if (!ImGui::GetCurrentContext())
                return;
            ImGuiIO& io = ImGui::GetIO();
            for (int i = 0; i < ImGuiMouseButton_COUNT; ++i)
                if (buttonsDown[i])
                    io.AddMouseButtonEvent(i, false);
            buttonsDown.fill(false);
        }

        // With keyLock held. True when the menu has the key, and the game mustn't see it go down or come back up.
        bool OnKey(DWORD key, bool down)
        {
            if (key >= keyDown.size())
                return false;
            if (keyDown[key] != down)
            {
                keyDown[key] = down;
                hidden[key] = keyboard::OnKey(keyboard::Source::DirectInput, VirtualKey(key), down);
            }
            return hidden[key];
        }

        // Which devices are keyboards and which are mice, asked once per device.
        struct Known
        {
            void* device = nullptr;
            bool keyboard = false;
            bool mouse = false;
        };
        std::array<Known, 16> known{};
        size_t knownCount = 0;

        // With keyLock held. Null once the table is full.
        Known* Tracked(void* device)
        {
            for (size_t i = 0; i < knownCount; ++i)
                if (known[i].device == device)
                    return &known[i];
            if (knownCount == known.size())
                return nullptr;
            // Slot 3, GetCapabilities, isn't hooked. DIDEVCAPS is the same for the A and W interfaces.
            using CapsFn = HRESULT(STDMETHODCALLTYPE*)(void*, DIDEVCAPS*);
            const auto capabilities = reinterpret_cast<CapsFn>((*reinterpret_cast<void***>(device))[3]);
            DIDEVCAPS caps{};
            caps.dwSize = sizeof(caps);
            Known& added = known[knownCount++];
            added.device = device;
            const bool read = SUCCEEDED(capabilities(device, &caps));
            added.keyboard = read && GET_DIDEVICE_TYPE(caps.dwDevType) == DI8DEVTYPE_KEYBOARD;
            added.mouse = read && GET_DIDEVICE_TYPE(caps.dwDevType) == DI8DEVTYPE_MOUSE;
            return &added;
        }

        HRESULT Filter(HRESULT result, void* self, DWORD size, void* data)
        {
            if (FAILED(result) || !data)
                return result;
            // In cursor mode the mouse is the menu's, so the game sees it still, with every button let go. Picked by the
            // device and not the size, since a game can read the mouse in a layout of its own.
            if (size != 256)
            {
                std::scoped_lock guard(keyLock);
                const Known* device = Tracked(self);
                if (!device || !device->mouse)
                    return result;
                LogMouse(size == sizeof(DIMOUSESTATE) || size == sizeof(DIMOUSESTATE2) ? "snapshots" : "snapshots in its own layout");
                const bool plain = size == sizeof(DIMOUSESTATE) || size == sizeof(DIMOUSESTATE2);
                if (!CursorMode())
                {
                    ReleasePointer();
                    if (plain)
                        MouseUsed(std::abs(static_cast<const DIMOUSESTATE*>(data)->lX) +
                                  std::abs(static_cast<const DIMOUSESTATE*>(data)->lY));
                    return result;
                }
                if (KeyboardLayout() && plain)
                {
                    const auto* state = static_cast<const DIMOUSESTATE2*>(data);
                    std::array<int, 8> buttons{};
                    const int count = size == sizeof(DIMOUSESTATE2) ? 8 : 4;
                    for (int i = 0; i < 8; ++i)
                        buttons[i] = i < count ? ((state->rgbButtons[i] & 0x80) ? 1 : 0) : -1;
                    FeedPointer(static_cast<float>(state->lX), static_cast<float>(state->lY), static_cast<float>(state->lZ),
                        buttons);
                }
                std::memset(data, 0, size);
                return result;
            }
            // What's left is a 256-byte state, the keyboard.
            auto* keys = static_cast<BYTE*>(data);
            std::scoped_lock guard(keyLock);
            if (!buffered)
            {
                static std::atomic<bool> logged = false;
                if (!logged.exchange(true))
                    log::Info("input keyboard read from DirectInput snapshots");
                for (DWORD key = 0; key < 256; ++key)
                    OnKey(key, (keys[key] & 0x80) != 0);
            }
            for (DWORD key = 0; key < 256; ++key)
                if (hidden[key])
                    keys[key] = 0;
            return result;
        }

        DIDEVICEOBJECTDATA* EventAt(DIDEVICEOBJECTDATA* data, DWORD size, DWORD index)
        {
            return reinterpret_cast<DIDEVICEOBJECTDATA*>(reinterpret_cast<BYTE*>(data) + static_cast<size_t>(index) * size);
        }

        HRESULT FilterData(HRESULT result, void* self, DWORD size, DIDEVICEOBJECTDATA* data, DWORD* count, DWORD flags)
        {
            if (FAILED(result) || !data || !count || size < sizeof(DIDEVICEOBJECTDATA_DX3))
                return result;
            std::scoped_lock guard(keyLock);
            Known* device = Tracked(self);
            const bool peek = (flags & DIGDD_PEEK) != 0;
            if (device && device->mouse && *count > 0)
                LogMouse("events");
            if (device && device->mouse && !CursorMode())
            {
                ReleasePointer();
                int travel = 0;
                for (DWORD i = 0; i < *count && !peek; ++i)
                    if (const auto* event = EventAt(data, size, i); event->dwOfs == DIMOFS_X || event->dwOfs == DIMOFS_Y)
                        travel += std::abs(static_cast<LONG>(event->dwData));
                MouseUsed(travel);
            }
            if (device && device->mouse && CursorMode())
            {
                if (KeyboardLayout() && !peek)
                {
                    float dx = 0, dy = 0, wheel = 0;
                    std::array<int, 8> buttons;
                    buttons.fill(-1);
                    for (DWORD i = 0; i < *count; ++i)
                    {
                        const auto* event = EventAt(data, size, i);
                        const auto delta = static_cast<float>(static_cast<LONG>(event->dwData));
                        if (event->dwOfs == DIMOFS_X)
                            dx += delta;
                        else if (event->dwOfs == DIMOFS_Y)
                            dy += delta;
                        else if (event->dwOfs == DIMOFS_Z)
                            wheel += delta;
                        else if (event->dwOfs >= DIMOFS_BUTTON0 && event->dwOfs <= DIMOFS_BUTTON7)
                            buttons[event->dwOfs - DIMOFS_BUTTON0] = (event->dwData & 0x80) ? 1 : 0;
                    }
                    FeedPointer(dx, dy, wheel, buttons);
                }
                // Releases still reach the game, so a button held when cursor mode started doesn't stick.
                DWORD kept = 0;
                for (DWORD i = 0; i < *count; ++i)
                {
                    auto* event = EventAt(data, size, i);
                    const bool release = event->dwOfs >= DIMOFS_BUTTON0 && event->dwOfs <= DIMOFS_BUTTON7 &&
                                         !(event->dwData & 0x80);
                    if (!release)
                        continue;
                    if (kept != i)
                        std::memmove(EventAt(data, size, kept), event, size);
                    ++kept;
                }
                *count = kept;
                return result;
            }
            if (!device || !device->keyboard)
                return result;
            if (*count > 0 && !buffered.exchange(true))
                log::Info("input keyboard read from buffered DirectInput events");

            DWORD kept = 0;
            for (DWORD i = 0; i < *count; ++i)
            {
                auto* event = EventAt(data, size, i);
                const DWORD key = event->dwOfs;
                const bool down = (event->dwData & 0x80) != 0;
                // A peek leaves the event in the buffer, so it's only acted on when it is really read.
                if (key < 256 && (peek ? hidden[key] : OnKey(key, down)))
                    continue;
                if (kept != i)
                    std::memmove(EventAt(data, size, kept), event, size);
                ++kept;
            }
            *count = kept;
            return result;
        }

        HRESULT STDMETHODCALLTYPE GetStateW(void* self, DWORD size, void* data)
        {
            hooks::Guard guard;
            return Filter(originalStateW(self, size, data), self, size, data);
        }

        HRESULT STDMETHODCALLTYPE GetStateA(void* self, DWORD size, void* data)
        {
            hooks::Guard guard;
            return Filter(originalStateA(self, size, data), self, size, data);
        }

        HRESULT STDMETHODCALLTYPE GetDataW(void* self, DWORD size, DIDEVICEOBJECTDATA* data, DWORD* count, DWORD flags)
        {
            hooks::Guard guard;
            return FilterData(originalDataW(self, size, data, count, flags), self, size, data, count, flags);
        }

        HRESULT STDMETHODCALLTYPE GetDataA(void* self, DWORD size, DIDEVICEOBJECTDATA* data, DWORD* count, DWORD flags)
        {
            hooks::Guard guard;
            return FilterData(originalDataA(self, size, data, count, flags), self, size, data, count, flags);
        }

        // A throwaway keyboard device shows where the device functions live in dinput8.dll.
        void** DeviceTable(const IID& iid)
        {
            void* directInput = nullptr;
            if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, iid, &directInput, nullptr)))
                return nullptr;
            void** table = nullptr;
            auto* created = static_cast<IDirectInput8W*>(directInput);
            IDirectInputDevice8W* device = nullptr;
            if (SUCCEEDED(created->CreateDevice(GUID_SysKeyboard, &device, nullptr)))
            {
                table = *reinterpret_cast<void***>(device);
                device->Release();
            }
            created->Release();
            return table;
        }

        template <class Fn>
        bool Hook(const char* name, void* target, Fn detour, Fn* original)
        {
            return hooks::Create(name, target, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(original));
        }
    }

    bool DrivesPointer()
    {
        return drivesPointer;
    }

    bool Init()
    {
        void** wide = DeviceTable(IID_IDirectInput8W);
        void** ansi = DeviceTable(IID_IDirectInput8A);
        if (!wide || !ansi)
        {
            log::Warn("input DirectInput isn't available, a game that reads its keys there won't open the menu");
            return false;
        }
        bool ok = Hook("DirectInput GetDeviceState", wide[GetDeviceStateIndex], &GetStateW, &originalStateW) &&
                  Hook("DirectInput GetDeviceData", wide[GetDeviceDataIndex], &GetDataW, &originalDataW);
        if (ok && ansi[GetDeviceStateIndex] != wide[GetDeviceStateIndex])
            ok = Hook("DirectInput GetDeviceState A", ansi[GetDeviceStateIndex], &GetStateA, &originalStateA);
        if (ok && ansi[GetDeviceDataIndex] != wide[GetDeviceDataIndex])
            ok = Hook("DirectInput GetDeviceData A", ansi[GetDeviceDataIndex], &GetDataA, &originalDataA);
        if (!ok)
        {
            log::Warn("input DirectInput hooks failed, a game that reads its keys there won't open the menu");
            return false;
        }
        hooks::EnableAll();
        return true;
    }
}
