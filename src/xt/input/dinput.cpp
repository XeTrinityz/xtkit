#include "xt/input/dinput.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <windows.h>

#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>

#include <imgui.h>

#include "xt/core/hooks.h"
#include "xt/core/log.h"
#include "xt/input/actions.h"
#include "xt/input/buttons.h"
#include "xt/input/camera.h"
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

        // A keyboard and a mouse, each through the A and the W interface. dinput8 gives all four the same functions,
        // but the Steam overlay puts its own in, and they differ by device.
        constexpr size_t Variants = 4;
        std::array<GetStateFn, Variants> originalState{};
        std::array<GetDataFn, Variants> originalData{};

        // One hooked read can call another, like the overlay's calling dinput8's. Only the outer one is filtered.
        thread_local int depth = 0;
        struct Outer
        {
            const bool is = depth++ == 0;
            ~Outer() { --depth; }
        };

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
        // Whose each button is, in the events and in the snapshots. Under keyLock.
        Buttons eventButtons;
        Buttons stateButtons;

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
            if (keyDown[key] == down)
                return hidden[key];
            keyDown[key] = down;
            const bool menus = keyboard::OnKey(keyboard::Source::DirectInput, VirtualKey(key), down);
            // Its release is the menu's too, but after that the key is free again.
            hidden[key] = menus && down;
            return menus;
        }

        // Which devices are keyboards and which are mice. A game can let a device go and make another at the same
        // address, so an answer is only kept for a second.
        struct Known
        {
            void* device = nullptr;
            bool keyboard = false;
            bool mouse = false;
            ULONGLONG asked = 0;
        };
        std::array<Known, 16> known{};
        size_t knownCount = 0;
        constexpr ULONGLONG AskAgainMs = 1000;

        // With keyLock held.
        Known* Tracked(void* device)
        {
            const ULONGLONG now = GetTickCount64();
            Known* entry = nullptr;
            for (size_t i = 0; i < knownCount && !entry; ++i)
                if (known[i].device == device)
                    entry = &known[i];
            if (entry && now - entry->asked < AskAgainMs)
                return entry;
            const bool fresh = !entry;
            if (fresh)
            {
                // A full table gives up the row asked about longest ago, which a device that's gone leaves behind.
                entry = knownCount < known.size()
                            ? &known[knownCount++]
                            : &*std::min_element(known.begin(), known.end(),
                                  [](const Known& a, const Known& b) { return a.asked < b.asked; });
                *entry = {device};
            }
            // Slot 3, GetCapabilities, isn't hooked. DIDEVCAPS is the same for the A and W interfaces.
            using CapsFn = HRESULT(STDMETHODCALLTYPE*)(void*, DIDEVCAPS*);
            const auto capabilities = reinterpret_cast<CapsFn>((*reinterpret_cast<void***>(device))[3]);
            DIDEVCAPS caps{};
            caps.dwSize = sizeof(caps);
            const HRESULT read = capabilities(device, &caps);
            const bool keyboard = SUCCEEDED(read) && GET_DIDEVICE_TYPE(caps.dwDevType) == DI8DEVTYPE_KEYBOARD;
            const bool mouse = SUCCEEDED(read) && GET_DIDEVICE_TYPE(caps.dwDevType) == DI8DEVTYPE_MOUSE;
            if (fresh || keyboard != entry->keyboard || mouse != entry->mouse)
                log::Info("input DirectInput device {} is {}, type {:#x}, asked {:#x}", device,
                    keyboard ? "a keyboard" : mouse ? "a mouse" : "neither", caps.dwDevType, static_cast<unsigned long>(read));
            entry->keyboard = keyboard;
            entry->mouse = mouse;
            entry->asked = now;
            return entry;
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
                auto* state = static_cast<DIMOUSESTATE2*>(data);
                const int count = size == sizeof(DIMOUSESTATE2) ? 8 : 4;
                unsigned down = 0;
                for (int i = 0; plain && i < count; ++i)
                    if (state->rgbButtons[i] & 0x80)
                        down |= 1u << i;
                const unsigned games = stateButtons.Snapshot(down, CursorMode());
                if (!CursorMode())
                {
                    ReleasePointer();
                    if (!plain)
                        return result;
                    MouseUsed(std::abs(state->lX) + std::abs(state->lY));
                    // The camera has the mouse from the window, so the game sees it still.
                    if (camera::Captured())
                    {
                        std::memset(data, 0, size);
                        return result;
                    }
                    for (int i = 0; i < count; ++i)
                        if ((down & ~games) & (1u << i))
                            state->rgbButtons[i] = 0;
                    return result;
                }
                if (KeyboardLayout() && plain)
                {
                    std::array<int, 8> buttons{};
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
                if (hidden[key] || camera::Takes(VirtualKey(key)))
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
            if (device && device->mouse)
            {
                const bool menus = CursorMode();
                if (menus && KeyboardLayout() && !peek)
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
                DWORD kept = 0;
                for (DWORD i = 0; i < *count; ++i)
                {
                    auto* event = EventAt(data, size, i);
                    bool pass = !menus && !camera::Captured();
                    if (event->dwOfs >= DIMOFS_BUTTON0 && event->dwOfs <= DIMOFS_BUTTON7)
                    {
                        const unsigned button = 1u << (event->dwOfs - DIMOFS_BUTTON0);
                        const bool down = (event->dwData & 0x80) != 0;
                        pass = peek ? eventButtons.Peek(button, down, menus) : eventButtons.Pass(button, down, menus);
                        pass = pass && !(down && camera::Captured());
                    }
                    if (!pass)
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
                if (key < 256 && down && camera::Takes(VirtualKey(key)))
                    continue;
                if (kept != i)
                    std::memmove(EventAt(data, size, kept), event, size);
                ++kept;
            }
            *count = kept;
            return result;
        }

        template <size_t Variant>
        HRESULT STDMETHODCALLTYPE GetState(void* self, DWORD size, void* data)
        {
            hooks::Guard guard;
            const Outer outer;
            const HRESULT result = originalState[Variant](self, size, data);
            return outer.is ? Filter(result, self, size, data) : result;
        }

        template <size_t Variant>
        HRESULT STDMETHODCALLTYPE GetData(void* self, DWORD size, DIDEVICEOBJECTDATA* data, DWORD* count, DWORD flags)
        {
            hooks::Guard guard;
            const Outer outer;
            const HRESULT result = originalData[Variant](self, size, data, count, flags);
            return outer.is ? FilterData(result, self, size, data, count, flags) : result;
        }

        constexpr std::array<GetStateFn, Variants> stateDetours{&GetState<0>, &GetState<1>, &GetState<2>, &GetState<3>};
        constexpr std::array<GetDataFn, Variants> dataDetours{&GetData<0>, &GetData<1>, &GetData<2>, &GetData<3>};

        // A throwaway device shows where its functions live.
        void** DeviceTable(const IID& iid, const GUID& kind)
        {
            void* directInput = nullptr;
            if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, iid, &directInput, nullptr)))
                return nullptr;
            void** table = nullptr;
            auto* created = static_cast<IDirectInput8W*>(directInput);
            IDirectInputDevice8W* device = nullptr;
            if (SUCCEEDED(created->CreateDevice(kind, &device, nullptr)))
            {
                table = *reinterpret_cast<void***>(device);
                device->Release();
            }
            created->Release();
            return table;
        }

        // The name of the module a function is in, in lower case.
        std::string Owner(void* function)
        {
            HMODULE module = nullptr;
            char path[MAX_PATH] = "";
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    static_cast<LPCWSTR>(function), &module))
                GetModuleFileNameA(module, path, MAX_PATH);
            std::string name = path;
            name.erase(0, name.find_last_of("\\/") + 1);
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return name;
        }

        // Hooks a read once, however many of the devices share it.
        template <class Fn>
        bool Hook(const char* name, void* target, const std::array<Fn, Variants>& detours, std::array<Fn, Variants>& originals,
            std::array<void*, Variants>& hooked, size_t& count)
        {
            if (std::find(hooked.begin(), hooked.begin() + count, target) != hooked.begin() + count)
                return true;
            if (const std::string owner = Owner(target); owner != "dinput8.dll")
                log::Info("input {} goes through {}", name, owner.empty() ? "code outside a module" : owner);
            if (!hooks::Create(name, target, reinterpret_cast<void*>(detours[count]), reinterpret_cast<void**>(&originals[count])))
                return false;
            hooked[count++] = target;
            return true;
        }
    }

    bool DrivesPointer()
    {
        return drivesPointer;
    }

    bool Init()
    {
        void** wide = DeviceTable(IID_IDirectInput8W, GUID_SysKeyboard);
        void** ansi = DeviceTable(IID_IDirectInput8A, GUID_SysKeyboard);
        if (!wide || !ansi)
        {
            log::Warn("input DirectInput isn't available, a game that reads its keys there won't open the menu");
            return false;
        }
        std::array<void*, Variants> states{}, datas{};
        size_t stateCount = 0, dataCount = 0;
        bool ok = true;
        for (void** table : {wide, ansi, DeviceTable(IID_IDirectInput8W, GUID_SysMouse), DeviceTable(IID_IDirectInput8A, GUID_SysMouse)})
            if (table && ok)
                ok = Hook("DirectInput GetDeviceState", table[GetDeviceStateIndex], stateDetours, originalState, states, stateCount) &&
                     Hook("DirectInput GetDeviceData", table[GetDeviceDataIndex], dataDetours, originalData, datas, dataCount);
        if (!ok)
        {
            log::Warn("input DirectInput hooks failed, a game that reads its keys there won't open the menu");
            return false;
        }
        hooks::EnableAll();
        return true;
    }
}
