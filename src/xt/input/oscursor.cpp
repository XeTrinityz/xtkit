#include "xt/input/oscursor.h"

#include <atomic>
#include <mutex>

#include "xt/core/hooks.h"
#include "xt/core/log.h"
#include "xt/input/actions.h"
#include "xt/input/wndproc.h"

namespace xt::input::oscursor
{
    namespace
    {
        using SetPosFn = BOOL(WINAPI*)(int, int);
        using GetPosFn = BOOL(WINAPI*)(POINT*);
        using ClipFn = BOOL(WINAPI*)(const RECT*);
        using SetCursorFn = HCURSOR(WINAPI*)(HCURSOR);

        SetPosFn originalSetPos = nullptr;
        GetPosFn originalGetPos = nullptr;
        ClipFn originalClip = nullptr;
        SetCursorFn originalSetCursor = nullptr;

        std::atomic<bool> holding = false;
        std::atomic<bool> drawn = false;
        // The game was in front when the menu took the cursor, so there's a place to put it back to.
        bool moved = false;
        thread_local int ours = 0;
        std::mutex lock;
        // What the game last asked for, put back when the menu lets go.
        POINT gamePosition{};
        RECT gameClip{};
        bool gameClipped = false;
        HCURSOR arrow = nullptr;

        bool Blocked()
        {
            return holding && !ours;
        }

        void Once(std::atomic<bool>& logged, const char* what)
        {
            if (!logged.exchange(true))
                log::Info("input the game tried to {} while the menu had the pointer", what);
        }

        BOOL RealSetPos(int x, int y)
        {
            return originalSetPos ? originalSetPos(x, y) : SetCursorPos(x, y);
        }

        BOOL RealClip(const RECT* area)
        {
            return originalClip ? originalClip(area) : ClipCursor(area);
        }

        BOOL WINAPI SetPosDetour(int x, int y)
        {
            hooks::Guard guard;
            if (!Blocked())
                return originalSetPos(x, y);
            static std::atomic<bool> logged = false;
            Once(logged, "move the cursor");
            std::scoped_lock held(lock);
            gamePosition = POINT{x, y};
            return TRUE;
        }

        BOOL WINAPI GetPosDetour(POINT* point)
        {
            hooks::Guard guard;
            if (!Blocked() || !point)
                return originalGetPos(point);
            std::scoped_lock held(lock);
            *point = gamePosition;
            return TRUE;
        }

        BOOL WINAPI ClipDetour(const RECT* area)
        {
            hooks::Guard guard;
            if (!Blocked())
                return originalClip(area);
            static std::atomic<bool> logged = false;
            if (area)
                Once(logged, "lock the cursor");
            std::scoped_lock held(lock);
            gameClipped = area != nullptr;
            if (area)
                gameClip = *area;
            return TRUE;
        }

        // The game sets an empty cursor every tick, so swap it at the source while the menu has the pointer.
        // Real cursors, like the Steam overlay's, are left alone.
        HCURSOR WINAPI SetCursorDetour(HCURSOR shape)
        {
            hooks::Guard guard;
            if (drawn)
                return originalSetCursor(nullptr);
            return originalSetCursor(holding && !shape ? arrow : shape);
        }
    }

    void Init()
    {
        arrow = LoadCursorW(nullptr, IDC_ARROW);
        const HMODULE user32 = GetModuleHandleW(L"user32.dll");
        const auto find = [user32](const char* name) {
            return user32 ? reinterpret_cast<void*>(GetProcAddress(user32, name)) : nullptr;
        };
        const auto hook = [&](const char* name, auto detour, auto* original) {
            void* target = find(name);
            return target && hooks::Create(name, target, detour, original);
        };
        // GetCursorPos only lies to the game once the other two can keep the cursor free.
        const bool moves = hook("SetCursorPos", &SetPosDetour, &originalSetPos) &&
                           hook("ClipCursor", &ClipDetour, &originalClip) &&
                           hook("GetCursorPos", &GetPosDetour, &originalGetPos);
        const bool shape = hook("SetCursor", &SetCursorDetour, &originalSetCursor);
        if (!moves || !shape)
            log::Warn("input cursor calls couldn't all be hooked, the game may pull the pointer away");
        hooks::EnableAll();
    }

    void Hold(bool held, HWND window)
    {
        if (held == holding)
            return;
        if (held)
        {
            {
                std::scoped_lock guard(lock);
                Position(gamePosition);
                RECT screen{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
                screen.right = screen.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
                screen.bottom = screen.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
                gameClipped = GetClipCursor(&gameClip) && !EqualRect(&gameClip, &screen);
            }
            const bool hidden = !Showing();
            holding = true;
            // Behind another window the cursor is that window's, so it isn't freed or moved.
            moved = Focused();
            if (!moved)
                return;
            RealClip(nullptr);
            // Nobody saw where the game left a hidden cursor, and that can be anywhere.
            RECT client{};
            if (hidden && GetClientRect(window, &client))
            {
                POINT middle{client.right / 2, client.bottom / 2};
                if (ClientToScreen(window, &middle))
                    RealSetPos(middle.x, middle.y);
            }
            Set(arrow);
            return;
        }
        holding = false;
        drawn = false;
        if (!moved || !Focused())
            return;
        std::scoped_lock guard(lock);
        RealSetPos(gamePosition.x, gamePosition.y);
        RealClip(gameClipped ? &gameClip : nullptr);
    }

    bool Position(POINT& point)
    {
        return (originalGetPos ? originalGetPos(&point) : GetCursorPos(&point)) != FALSE;
    }

    bool Showing()
    {
        CURSORINFO info{};
        info.cbSize = sizeof(info);
        return GetCursorInfo(&info) && (info.flags & CURSOR_SHOWING);
    }

    void Free()
    {
        RealClip(nullptr);
    }

    void Set(HCURSOR shape)
    {
        if (originalSetCursor)
            originalSetCursor(shape);
        else
            SetCursor(shape);
    }

    void SetDrawn(bool value)
    {
        drawn = value;
    }

    bool Drawn()
    {
        return drawn;
    }

    Ours::Ours()
    {
        ++ours;
    }

    Ours::~Ours()
    {
        --ours;
    }
}
