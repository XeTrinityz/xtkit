#include "xt/input/pad.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include <Xinput.h>

#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>

#include "xt/core/hooks.h"
#include "xt/core/log.h"
#include "xt/core/paths.h"
#include "xt/input/actions.h"
#include "xt/input/camera.h"
#include "xt/input/wndproc.h"

namespace xt::input::pad
{
    namespace
    {
        // The XInput wButtons layout. PlayStation buttons are mapped onto it.
        enum Button : uint16_t
        {
            DPadUp = 0x0001,
            DPadDown = 0x0002,
            DPadLeft = 0x0004,
            DPadRight = 0x0008,
            Start = 0x0010,
            Back = 0x0020,
            LeftStick = 0x0040,
            RightStick = 0x0080,
            LB = 0x0100,
            RB = 0x0200,
            A = 0x1000,
            B = 0x2000,
            X = 0x4000,
            Y = 0x8000,
        };

        constexpr uint16_t Known = DPadUp | DPadDown | DPadLeft | DPadRight | Start | Back | LeftStick | RightStick |
                                   LB | RB | A | B | X | Y;

        // ScePadData starts with the buttons. Bits as in Sony's pad library.
        enum SonyButton : uint32_t
        {
            SonyL3 = 0x0002,
            SonyR3 = 0x0004,
            SonyOptions = 0x0008,
            SonyUp = 0x0010,
            SonyRight = 0x0020,
            SonyDown = 0x0040,
            SonyLeft = 0x0080,
            SonyL1 = 0x0400,
            SonyR1 = 0x0800,
            SonyTriangle = 0x1000,
            SonyCircle = 0x2000,
            SonyCross = 0x4000,
            SonySquare = 0x8000,
            SonyTouchPad = 0x100000,
        };

        constexpr std::pair<uint32_t, uint16_t> SonyMap[] = {
            {SonyUp, DPadUp},
            {SonyDown, DPadDown},
            {SonyLeft, DPadLeft},
            {SonyRight, DPadRight},
            {SonyOptions, Start},
            {SonyTouchPad, Back},
            {SonyL3, LeftStick},
            {SonyR3, RightStick},
            {SonyL1, LB},
            {SonyR1, RB},
            {SonyCross, A},
            {SonyCircle, B},
            {SonySquare, X},
            {SonyTriangle, Y},
        };

        uint16_t FromSony(uint32_t buttons)
        {
            uint16_t result = 0;
            for (const auto& [sony, button] : SonyMap)
                if (buttons & sony)
                    result |= button;
            return result;
        }

        uint32_t ToSony(uint16_t buttons)
        {
            uint32_t result = 0;
            for (const auto& [sony, button] : SonyMap)
                if (buttons & button)
                    result |= sony;
            return result;
        }

        constexpr uint16_t Sticks = LeftStick | RightStick;
        constexpr uint16_t Directions = DPadUp | DPadDown | DPadLeft | DPadRight;
        // The buttons the game loses while the pad drives the menu.
        constexpr uint16_t MenuButtons = Directions | A | B | X | Y | LB | RB;

        constexpr std::pair<uint16_t, input::Action> Presses[] = {
            {DPadUp, input::Action::Up},
            {DPadDown, input::Action::Down},
            {DPadLeft, input::Action::Left},
            {DPadRight, input::Action::Right},
            {A, input::Action::Select},
            {B, input::Action::Back},
            {Y, input::Action::Reset},
            {X, input::Action::Options},
            {LB, input::Action::PrevTab},
            {RB, input::Action::NextTab},
        };

        using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
        using ScePadReadStateFn = int (*)(int32_t, void*);

        // Games link different XInput versions, and some load more than one, so every one that's loaded is read.
        constexpr const wchar_t* XInputDlls[] = {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"};
        std::array<XInputGetStateFn, std::size(XInputDlls)> originalXInput{};
        ScePadReadStateFn originalSony = nullptr;

        HWND window = nullptr;
        std::mutex lock;
        // What one reader last saw on one pad. Every reader has its own, since two XInput libraries can number
        // different pads the same, like the game's own library and the one Steam Input answers through. A reader that
        // stops asking, like a game that doesn't read its pad while paused, counts as letting go.
        struct Slot
        {
            uint16_t held = 0;
            ULONGLONG at = 0;
        };
        constexpr ULONGLONG StaleMs = 250;
        Slot xbox[std::size(XInputDlls)][XUSER_MAX_COUNT]{};
        bool xboxConnected[std::size(XInputDlls)][XUSER_MAX_COUNT]{};
        // By scePad handle, and below zero for a pad the kit reads itself. Only ones that read fine are kept.
        std::map<int32_t, Slot> sony;
        uint16_t merged = 0;
        // Buttons the menu acted on, hidden from the game until they are let go.
        uint16_t swallowed = 0;
        // Whether the last read found the pad driving the menu. The left stick is the menu's then.
        bool driving = false;

        // The left stick as D-pad presses, the stronger axis only, so a diagonal doesn't move two ways. A direction
        // already held lets go later than it took hold, so the edge doesn't chatter.
        uint16_t StickButtons(float x, float y, uint16_t before)
        {
            constexpr float On = 0.6f;
            constexpr float Off = 0.4f;
            const bool sideways = std::abs(x) > std::abs(y);
            const float value = sideways ? x : y;
            const uint16_t positive = sideways ? DPadRight : DPadUp;
            const uint16_t negative = sideways ? DPadLeft : DPadDown;
            if (value > ((before & positive) ? Off : On))
                return positive;
            if (-value > ((before & negative) ? Off : On))
                return negative;
            return 0;
        }

        // Runs with the lock held on every read, after the reader put its own buttons in. A press seen by more than one
        // reader is one change in the merged mask, so it acts once and belongs to the reader that saw it first.
        // Returns the buttons to hide from the game.
        uint16_t Update(input::Device device)
        {
            const uint16_t held = [] {
                const ULONGLONG now = GetTickCount64();
                uint16_t result = 0;
                for (const auto& reader : xbox)
                    for (const Slot& slot : reader)
                        if (now - slot.at <= StaleMs)
                            result |= slot.held;
                for (const auto& [handle, slot] : sony)
                    if (now - slot.at <= StaleMs)
                        result |= slot.held;
                return result;
            }();
            const uint16_t pressed = held & ~merged;
            const uint16_t released = merged & ~held;
            merged = held;

            // A pad is read whatever window is in front, so it only counts with the game there.
            const bool focused = input::Focused();
            // Before anything acts, so the press that brings the controller layout up also counts in it.
            if (pressed && focused)
                input::SetLastDevice(device);

            if ((held & Sticks) == Sticks && (pressed & Sticks) && focused)
            {
                input::RequestToggle();
                swallowed |= Sticks;
            }

            const bool open = input::MenuOpen();
            // The keyboard and mouse layout has no use for a pad, so the game keeps it there.
            driving = open && focused && !input::KeyboardLayout();
            for (const auto& [button, action] : Presses)
            {
                const bool direction = (button & Directions) != 0;
                if (driving && (pressed & button))
                {
                    input::Push(action);
                    if (direction)
                        input::Hold(action, true);
                }
                if (direction && (released & button))
                    input::Hold(action, false);
            }
            if (!open && (pressed & Y) && input::camera::Captured())
            {
                input::camera::PressTeleport();
                swallowed |= Y;
            }

            swallowed &= held;
            if (driving)
                swallowed |= held & MenuButtons;
            return (driving ? MenuButtons : 0) | swallowed;
        }

        // -1 to 1 past the dead zone, which is given as a fraction of the full range.
        float Scale(float value, float dead)
        {
            const float size = std::abs(value);
            if (size <= dead)
                return 0;
            return std::copysign(std::min((size - dead) / (1.0f - dead), 1.0f), value);
        }

        // While the free camera is on, it takes the sticks and triggers and the game sees them at rest.
        void TakeXboxAxes(XINPUT_GAMEPAD& pad)
        {
            input::camera::OnPad(input::camera::PadReader::Xbox,
                Scale(pad.sThumbLX / 32767.0f, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE / 32767.0f),
                Scale(pad.sThumbLY / 32767.0f, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE / 32767.0f),
                Scale(pad.sThumbRX / 32767.0f, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE / 32767.0f),
                Scale(pad.sThumbRY / 32767.0f, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE / 32767.0f),
                Scale(pad.bLeftTrigger / 255.0f, XINPUT_GAMEPAD_TRIGGER_THRESHOLD / 255.0f),
                Scale(pad.bRightTrigger / 255.0f, XINPUT_GAMEPAD_TRIGGER_THRESHOLD / 255.0f));
            pad.sThumbLX = pad.sThumbLY = pad.sThumbRX = pad.sThumbRY = 0;
            pad.bLeftTrigger = pad.bRightTrigger = 0;
        }

        // ScePadData has the left stick, the right stick and then L2 and R2 right after the buttons. Sticks are 0
        // to 255 with 128 at rest and up at 0.
        void TakeSonyAxes(uint8_t* axes)
        {
            constexpr float Dead = 0.12f;
            const auto stick = [](uint8_t value) { return (static_cast<float>(value) - 128.0f) / 127.0f; };
            input::camera::OnPad(input::camera::PadReader::PlayStation, Scale(stick(axes[0]), Dead),
                Scale(-stick(axes[1]), Dead), Scale(stick(axes[2]), Dead), Scale(-stick(axes[3]), Dead),
                Scale(axes[4] / 255.0f, Dead), Scale(axes[5] / 255.0f, Dead));
            axes[0] = axes[1] = axes[2] = axes[3] = 128;
            axes[4] = axes[5] = 0;
        }

        DWORD ReadXbox(size_t dll, DWORD user, XINPUT_STATE* state, DWORD result)
        {
            if (user >= XUSER_MAX_COUNT)
                return result;

            const bool connected = result == ERROR_SUCCESS && state;

            std::scoped_lock hold(lock);
            if (connected != xboxConnected[dll][user])
            {
                xboxConnected[dll][user] = connected;
                log::Info("Xbox pad {} {} in {}", user, connected ? "connected" : "disconnected", paths::Text(XInputDlls[dll]));
            }
            Slot& slot = xbox[dll][user];
            slot.held = !connected ? uint16_t{0}
                                   : static_cast<uint16_t>((state->Gamepad.wButtons & Known) |
                                         StickButtons(state->Gamepad.sThumbLX / 32767.0f,
                                             state->Gamepad.sThumbLY / 32767.0f, slot.held));
            slot.at = GetTickCount64();
            const uint16_t hidden = Update(input::Device::Xbox);
            if (connected)
            {
                state->Gamepad.wButtons &= static_cast<WORD>(~hidden);
                if (input::camera::Captured())
                    TakeXboxAxes(state->Gamepad);
                else if (driving)
                    state->Gamepad.sThumbLX = state->Gamepad.sThumbLY = 0;
            }
            return result;
        }

        // One XInput library can call another, like 9.1.0 calling 1.4, and both are hooked. Only the outer call is read.
        // Read twice, the buttons the inner one hid would look let go, and the next read would press them again.
        thread_local int reading = 0;

        template <size_t Dll>
        DWORD WINAPI XInputDetour(DWORD user, XINPUT_STATE* state)
        {
            hooks::Guard guard;
            ++reading;
            const DWORD result = originalXInput[Dll](user, state);
            return --reading ? result : ReadXbox(Dll, user, state, result);
        }

        template <size_t... Dll>
        bool HookXInputDlls(std::index_sequence<Dll...>)
        {
            bool any = false;
            std::vector<void*> hooked;
            const auto hook = [&](size_t index, void* detour, void** original) {
                const HMODULE module = GetModuleHandleW(XInputDlls[index]);
                void* target = module ? reinterpret_cast<void*>(GetProcAddress(module, "XInputGetState")) : nullptr;
                // One DLL can forward to another, so the same function is hooked once.
                if (!target || std::ranges::find(hooked, target) != hooked.end())
                    return;
                hooked.push_back(target);
                if (hooks::Create("XInputGetState", target, detour, original))
                    any = true;
            };
            (hook(Dll, reinterpret_cast<void*>(&XInputDetour<Dll>), reinterpret_cast<void**>(&originalXInput[Dll])), ...);
            return any;
        }

        int SonyDetour(int32_t handle, void* data)
        {
            hooks::Guard guard;
            const int result = originalSony(handle, data);
            const bool ok = result >= 0 && data;

            std::scoped_lock hold(lock);
            const auto found = sony.find(handle);
            if (!ok)
            {
                if (found != sony.end())
                {
                    sony.erase(found);
                    log::Info("PlayStation pad handle {} stopped reading, result {:#x}", handle,
                        static_cast<uint32_t>(result));
                    Update(input::Device::PlayStation);
                }
                return result;
            }

            auto* buttons = static_cast<uint32_t*>(data);
            // The sticks come right after the buttons, 0 to 255 with 128 at rest and up at 0.
            auto* axes = static_cast<uint8_t*>(data) + sizeof(uint32_t);
            const auto stick = [](uint8_t value) { return (static_cast<float>(value) - 128.0f) / 127.0f; };
            const uint16_t before = found == sony.end() ? uint16_t{0} : found->second.held;
            const auto held = static_cast<uint16_t>(FromSony(*buttons) | StickButtons(stick(axes[0]), -stick(axes[1]), before));
            if (found == sony.end())
                log::Info("PlayStation pad handle {} reading", handle);
            sony[handle] = {held, GetTickCount64()};
            *buttons &= ~ToSony(Update(input::Device::PlayStation));
            if (input::camera::Captured())
                TakeSonyAxes(axes);
            else if (driving)
                axes[0] = axes[1] = 128;
            return result;
        }

        bool HookXInput()
        {
            if (HookXInputDlls(std::make_index_sequence<std::size(XInputDlls)>()))
                return true;
            log::Warn("pad: XInputGetState not found, Xbox pads won't drive the menu");
            return false;
        }

        bool HookSony()
        {
            // The game delay-loads it, so it may not be in yet. Never freed, the game keeps it loaded.
            HMODULE module = GetModuleHandleW(L"libScePad.dll");
            if (!module)
                module = LoadLibraryW(L"libScePad.dll");
            void* target = module ? reinterpret_cast<void*>(GetProcAddress(module, "scePadReadState")) : nullptr;
            if (!target)
            {
                log::Info("pad: scePadReadState not found, PlayStation pads are read through DirectInput");
                return false;
            }
            return hooks::Create("scePadReadState", target, reinterpret_cast<void*>(&SonyDetour),
                reinterpret_cast<void**>(&originalSony));
        }

        // A PlayStation pad the kit reads itself, through DirectInput, for a game with no PlayStation support of its
        // own. Only the poll thread touches these.
        struct DirectPad
        {
            IDirectInputDevice8W* device = nullptr;
            GUID instance{};
            int32_t handle = 0;
            int misses = 0;
        };
        // About two seconds of failed reads.
        constexpr int MissesToDrop = 250;
        IDirectInput8W* direct = nullptr;
        std::vector<DirectPad> directPads;
        int32_t nextHandle = -1;
        std::atomic<bool> lookForPads = true;
        std::jthread poller;

        // DualShock 4 and DualSense number their buttons the same way.
        uint16_t FromDirect(const DIJOYSTATE& state, uint16_t before)
        {
            constexpr std::pair<int, uint16_t> Map[] = {{0, X}, {1, A}, {2, B}, {3, Y}, {4, LB}, {5, RB}, {9, Start},
                {10, LeftStick}, {11, RightStick}, {13, Back}};
            uint16_t result = 0;
            for (const auto& [index, button] : Map)
                if (state.rgbButtons[index] & 0x80)
                    result |= button;
            // The D-pad is a hat, in hundredths of a degree clockwise from up.
            const DWORD hat = state.rgdwPOV[0];
            if (LOWORD(hat) != 0xFFFF)
            {
                if (hat >= 31500 || hat <= 4500)
                    result |= DPadUp;
                if (hat >= 4500 && hat <= 13500)
                    result |= DPadRight;
                if (hat >= 13500 && hat <= 22500)
                    result |= DPadDown;
                if (hat >= 22500 && hat <= 31500)
                    result |= DPadLeft;
            }
            const auto axis = [](LONG value) { return (static_cast<float>(value) - 32767.5f) / 32767.5f; };
            return static_cast<uint16_t>(result | StickButtons(axis(state.lX), -axis(state.lY), before));
        }

        BOOL CALLBACK AddDirectPad(const DIDEVICEINSTANCEW* found, void*)
        {
            // Sony's vendor id. Xbox pads come through XInput.
            if (LOWORD(found->guidProduct.Data1) != 0x054C)
                return DIENUM_CONTINUE;
            for (const DirectPad& pad : directPads)
                if (IsEqualGUID(pad.instance, found->guidInstance))
                    return DIENUM_CONTINUE;
            IDirectInputDevice8W* device = nullptr;
            if (FAILED(direct->CreateDevice(found->guidInstance, &device, nullptr)))
                return DIENUM_CONTINUE;
            if (FAILED(device->SetDataFormat(&c_dfDIJoystick)) ||
                FAILED(device->SetCooperativeLevel(window, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE)))
            {
                device->Release();
                return DIENUM_CONTINUE;
            }
            directPads.push_back({device, found->guidInstance, nextHandle--});
            log::Info("PlayStation pad found, read through DirectInput");
            return DIENUM_CONTINUE;
        }

        void FindDirectPads()
        {
            if (!direct && FAILED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W,
                               reinterpret_cast<void**>(&direct), nullptr)))
            {
                direct = nullptr;
                return;
            }
            direct->EnumDevices(DI8DEVCLASS_GAMECTRL, &AddDirectPad, nullptr, DIEDFL_ATTACHEDONLY);
        }

        void DropDirectPad(DirectPad& pad)
        {
            {
                std::scoped_lock hold(lock);
                if (sony.erase(pad.handle))
                    Update(input::Device::PlayStation);
            }
            pad.device->Unacquire();
            pad.device->Release();
        }

        void ReadDirectPads()
        {
            for (auto pad = directPads.begin(); pad != directPads.end();)
            {
                DIJOYSTATE state{};
                HRESULT result = pad->device->Poll();
                if (SUCCEEDED(result))
                    result = pad->device->GetDeviceState(sizeof(state), &state);
                if (FAILED(result))
                {
                    pad->device->Acquire();
                    if (++pad->misses < MissesToDrop)
                    {
                        ++pad;
                        continue;
                    }
                    log::Info("PlayStation pad stopped reading through DirectInput");
                    DropDirectPad(*pad);
                    pad = directPads.erase(pad);
                    continue;
                }
                pad->misses = 0;
                std::scoped_lock hold(lock);
                Slot& slot = sony[pad->handle];
                slot = {FromDirect(state, slot.held), GetTickCount64()};
                Update(input::Device::PlayStation);
                ++pad;
            }
        }

        // The game's own reads are enough while it makes them, but a game can stop asking in a pause, or read its pads
        // some other way. So the kit asks too. A read goes through the hooked function and counts like one of the game's.
        void Poll(std::stop_token stop)
        {
            XInputGetStateFn read = nullptr;
            for (const wchar_t* name : XInputDlls)
                if (const HMODULE module = GetModuleHandleW(name); module && !read)
                    read = reinterpret_cast<XInputGetStateFn>(GetProcAddress(module, "XInputGetState"));

            bool present[XUSER_MAX_COUNT]{};
            ULONGLONG lookAt = 0;
            while (!stop.stop_requested())
            {
                // An empty slot is slow to ask, so those are only asked now and then.
                const ULONGLONG now = GetTickCount64();
                const bool look = now >= lookAt;
                if (look)
                    lookAt = now + 2000;
                for (DWORD user = 0; read && user < XUSER_MAX_COUNT; ++user)
                    if (present[user] || look)
                    {
                        XINPUT_STATE state{};
                        present[user] = read(user, &state) == ERROR_SUCCESS;
                    }
                if (lookForPads.exchange(false))
                    FindDirectPads();
                ReadDirectPads();
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
            }

            for (DirectPad& pad : directPads)
                DropDirectPad(pad);
            directPads.clear();
            if (direct)
                direct->Release();
            direct = nullptr;
        }
    }

    bool Init(HWND target)
    {
        window = target;
        // A game that reads its pads some other way never loads XInput, and the menu still needs it.
        if (std::ranges::none_of(XInputDlls, [](const wchar_t* name) { return GetModuleHandleW(name) != nullptr; }))
            LoadLibraryW(XInputDlls[0]);
        const bool xinput = HookXInput();
        const bool sce = HookSony();
        hooks::EnableAll();
        log::Info("pad readers: xinput {}, scepad {}", xinput ? "on" : "off", sce ? "on" : "off");
        lookForPads = true;
        poller = std::jthread(Poll);
        return xinput || sce;
    }

    void Shutdown()
    {
        if (!poller.joinable())
            return;
        poller.request_stop();
        poller.join();
    }

    void Rescan()
    {
        lookForPads = true;
    }
}
