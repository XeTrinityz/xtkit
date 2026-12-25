#include <windows.h>

#include <Xinput.h>

#include <mutex>

// Pad 0 is always plugged in and holds whatever the script last set. The other slots are empty.
namespace
{
    std::mutex lock;
    XINPUT_GAMEPAD pad{};
    DWORD packet = 0;

#ifdef FAKEPAD_FORWARD
    using GetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

    // The library this one calls through, found beside it, like the real 9.1.0 loads 1.4.
    GetStateFn Inner()
    {
        static const GetStateFn inner = [] {
            HMODULE self = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&Inner), &self);
            wchar_t path[MAX_PATH]{};
            GetModuleFileNameW(self, path, MAX_PATH);
            wchar_t* slash = wcsrchr(path, L'\\');
            if (slash)
                wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - path), L"xinput1_3.dll");
            const HMODULE module = LoadLibraryW(path);
            return module ? reinterpret_cast<GetStateFn>(GetProcAddress(module, "XInputGetState")) : nullptr;
        }();
        return inner;
    }
#endif
}

extern "C"
{
    DWORD WINAPI FakeGetState(DWORD user, XINPUT_STATE* state)
    {
#ifdef FAKEPAD_FORWARD
        const GetStateFn inner = Inner();
        return inner ? inner(user, state) : ERROR_DEVICE_NOT_CONNECTED;
#else
        if (user != 0 || !state)
            return ERROR_DEVICE_NOT_CONNECTED;
        std::scoped_lock held(lock);
        state->dwPacketNumber = packet;
        state->Gamepad = pad;
        return ERROR_SUCCESS;
#endif
    }

    DWORD WINAPI FakeSetState(DWORD user, XINPUT_VIBRATION*)
    {
        return user == 0 ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
    }

    DWORD WINAPI FakeGetCapabilities(DWORD user, DWORD, XINPUT_CAPABILITIES* capabilities)
    {
        if (user != 0 || !capabilities)
            return ERROR_DEVICE_NOT_CONNECTED;
        *capabilities = {};
        capabilities->Type = XINPUT_DEVTYPE_GAMEPAD;
        capabilities->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
        return ERROR_SUCCESS;
    }

    void WINAPI FakeEnable(BOOL)
    {
    }

    // From the sandbox's script, on the 1.3 library. The 9.1.0 one reads through it.
    void FakePadSet(const XINPUT_GAMEPAD* state)
    {
        std::scoped_lock held(lock);
        pad = *state;
        ++packet;
    }
}
