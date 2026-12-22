#include "script.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#include <wincodec.h>

#include <imgui.h>

#include "game.h"
#include "xt/core/paths.h"
#include "xt/features/catalog.h"
#include "xt/input/actions.h"
#include "xt/input/dinput.h"
#include "xt/render/render.h"
#include "xt/input/wndproc.h"
#include "xt/mod.h"
#include "xt/novus/menu.h"

namespace sandbox::script
{
    namespace
    {
        HWND window = nullptr;
        std::filesystem::path outDir;
        int failures = 0;
        int lineNumber = 0;
        std::uintmax_t logMark = 0;
        XINPUT_GAMEPAD pad{};

        void Sleep(int ms)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        }

        std::string Upper(std::string text)
        {
            for (char& c : text)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return text;
        }

        UINT KeyCode(const std::string& given)
        {
            const std::string name = Upper(given);
            if (name.size() == 1 && std::isalnum(static_cast<unsigned char>(name[0])))
                return static_cast<UINT>(name[0]);
            if (name.size() >= 2 && name[0] == 'F' && std::isdigit(static_cast<unsigned char>(name[1])))
                return VK_F1 + static_cast<UINT>(std::stoi(name.substr(1)) - 1);
            static const std::pair<const char*, UINT> named[] = {{"ESC", VK_ESCAPE}, {"ENTER", VK_RETURN},
                {"SPACE", VK_SPACE}, {"TAB", VK_TAB}, {"BACKSPACE", VK_BACK}, {"UP", VK_UP}, {"DOWN", VK_DOWN},
                {"LEFT", VK_LEFT}, {"RIGHT", VK_RIGHT}, {"PGUP", VK_PRIOR}, {"PGDN", VK_NEXT}, {"DEL", VK_DELETE},
                {"INSERT", VK_INSERT}, {"HOME", VK_HOME}, {"END", VK_END}, {"SHIFT", VK_SHIFT}, {"CTRL", VK_CONTROL},
                {"ALT", VK_MENU}, {"MOUSE1", VK_LBUTTON}, {"MOUSE2", VK_RBUTTON}, {"MOUSE3", VK_MBUTTON},
                {"MOUSE4", VK_XBUTTON1}, {"MOUSE5", VK_XBUTTON2}};
            for (const auto& [text, code] : named)
                if (name == text)
                    return code;
            return 0;
        }

        bool Extended(UINT key)
        {
            switch (key)
            {
            case VK_UP:
            case VK_DOWN:
            case VK_LEFT:
            case VK_RIGHT:
            case VK_PRIOR:
            case VK_NEXT:
            case VK_DELETE:
            case VK_INSERT:
            case VK_HOME:
            case VK_END:
                return true;
            default:
                return false;
            }
        }

        void Send(INPUT input)
        {
            SendInput(1, &input, sizeof(INPUT));
        }

        void MouseButton(UINT key, bool down)
        {
            INPUT input{};
            input.type = INPUT_MOUSE;
            switch (key)
            {
            case VK_LBUTTON:
                input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
                break;
            case VK_RBUTTON:
                input.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
                break;
            case VK_MBUTTON:
                input.mi.dwFlags = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
                break;
            default:
                input.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
                input.mi.mouseData = key == VK_XBUTTON1 ? XBUTTON1 : XBUTTON2;
                break;
            }
            Send(input);
        }

        void KeyEvent(UINT key, bool down)
        {
            if (key == VK_LBUTTON || key == VK_RBUTTON || key == VK_MBUTTON || key == VK_XBUTTON1 || key == VK_XBUTTON2)
            {
                MouseButton(key, down);
                return;
            }
            INPUT input{};
            input.type = INPUT_KEYBOARD;
            input.ki.wVk = static_cast<WORD>(key);
            input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC));
            input.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) | (Extended(key) ? KEYEVENTF_EXTENDEDKEY : 0);
            Send(input);
        }

        void Tap(UINT key, int hold)
        {
            KeyEvent(key, true);
            Sleep(hold);
            KeyEvent(key, false);
        }

        void Move(int dx, int dy);

        // In fractions of the window's client area. A mouse held through DirectInput moves the menu's own pointer and
        // not the Windows cursor, so it's moved by the difference, the way a hand would.
        void MoveTo(float x, float y)
        {
            RECT client{};
            GetClientRect(window, &client);
            if (xt::input::dinput::DrivesPointer())
            {
                ImVec2 from;
                {
                    std::scoped_lock held(xt::render::InputLock());
                    from = ImGui::GetIO().MousePos;
                }
                Move(static_cast<int>(static_cast<float>(client.right) * x - from.x),
                    static_cast<int>(static_cast<float>(client.bottom) * y - from.y));
                return;
            }
            POINT at{static_cast<LONG>(static_cast<float>(client.right) * x), static_cast<LONG>(static_cast<float>(client.bottom) * y)};
            ClientToScreen(window, &at);
            const int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
            const int top = GetSystemMetrics(SM_YVIRTUALSCREEN);
            const int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
            const int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
            INPUT input{};
            input.type = INPUT_MOUSE;
            input.mi.dx = static_cast<LONG>((at.x - left) * 65535.0 / (width - 1));
            input.mi.dy = static_cast<LONG>((at.y - top) * 65535.0 / (height - 1));
            input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
            Send(input);
        }

        // Relative, in steps, the way a hand moves a mouse.
        void Move(int dx, int dy)
        {
            constexpr int Steps = 8;
            for (int i = 0; i < Steps; ++i)
            {
                INPUT input{};
                input.type = INPUT_MOUSE;
                input.mi.dx = dx * (i + 1) / Steps - dx * i / Steps;
                input.mi.dy = dy * (i + 1) / Steps - dy * i / Steps;
                input.mi.dwFlags = MOUSEEVENTF_MOVE;
                Send(input);
                Sleep(10);
            }
        }

        void Wheel(int notches)
        {
            INPUT input{};
            input.type = INPUT_MOUSE;
            input.mi.dwFlags = MOUSEEVENTF_WHEEL;
            input.mi.mouseData = static_cast<DWORD>(notches * WHEEL_DELTA);
            Send(input);
        }

        void Type(const std::string& text)
        {
            for (const char c : text)
            {
                const SHORT scan = VkKeyScanW(static_cast<wchar_t>(c));
                if (scan == -1)
                    continue;
                const bool shift = (scan & 0x100) != 0;
                if (shift)
                    KeyEvent(VK_SHIFT, true);
                Tap(LOBYTE(scan), 20);
                if (shift)
                    KeyEvent(VK_SHIFT, false);
                Sleep(30);
            }
        }

        WORD PadButtons(std::istringstream& words, int& hold)
        {
            static const std::pair<const char*, WORD> named[] = {{"UP", XINPUT_GAMEPAD_DPAD_UP},
                {"DOWN", XINPUT_GAMEPAD_DPAD_DOWN}, {"LEFT", XINPUT_GAMEPAD_DPAD_LEFT},
                {"RIGHT", XINPUT_GAMEPAD_DPAD_RIGHT}, {"START", XINPUT_GAMEPAD_START}, {"BACK", XINPUT_GAMEPAD_BACK},
                {"LS", XINPUT_GAMEPAD_LEFT_THUMB}, {"RS", XINPUT_GAMEPAD_RIGHT_THUMB}, {"LB", XINPUT_GAMEPAD_LEFT_SHOULDER},
                {"RB", XINPUT_GAMEPAD_RIGHT_SHOULDER}, {"A", XINPUT_GAMEPAD_A}, {"B", XINPUT_GAMEPAD_B},
                {"X", XINPUT_GAMEPAD_X}, {"Y", XINPUT_GAMEPAD_Y}};
            WORD buttons = 0;
            std::string word;
            while (words >> word)
            {
                if (std::isdigit(static_cast<unsigned char>(word[0])))
                {
                    hold = std::stoi(word);
                    continue;
                }
                for (const auto& [text, bit] : named)
                    if (Upper(word) == text)
                        buttons |= bit;
            }
            return buttons;
        }

        void SetPad()
        {
            if (!game::SetFakePad(pad))
                std::printf("line %d: the game isn't on a fake pad, add --pad fake\n", lineNumber);
        }

        std::filesystem::path LogFile()
        {
            return xt::paths::DataDir() / "logs" / (xt::mod::Id() + ".log");
        }

        std::string LogSinceMark()
        {
            std::ifstream file(LogFile(), std::ios::binary);
            file.seekg(static_cast<std::streamoff>(logMark));
            std::ostringstream text;
            text << file.rdbuf();
            return text.str();
        }

        void Mark()
        {
            game::Forget();
            std::error_code error;
            logMark = std::filesystem::file_size(LogFile(), error);
        }

        void Check(bool passed, const std::string& what)
        {
            if (!passed)
                ++failures;
            std::printf("%s line %d: %s\n", passed ? "PASS" : "FAIL", lineNumber, what.c_str());
        }

        bool SavePng(HBITMAP bitmap, int width, int height, const std::filesystem::path& file)
        {
            std::vector<BYTE> pixels(static_cast<size_t>(width) * height * 4);
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(info.bmiHeader);
            info.bmiHeader.biWidth = width;
            info.bmiHeader.biHeight = -height;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            HDC screen = GetDC(nullptr);
            GetDIBits(screen, bitmap, 0, static_cast<UINT>(height), pixels.data(), &info, DIB_RGB_COLORS);
            ReleaseDC(nullptr, screen);
            for (size_t i = 3; i < pixels.size(); i += 4)
                pixels[i] = 255;

            IWICImagingFactory* factory = nullptr;
            IWICStream* stream = nullptr;
            IWICBitmapEncoder* encoder = nullptr;
            IWICBitmapFrameEncode* frame = nullptr;
            bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                          IID_PPV_ARGS(&factory))) &&
                      SUCCEEDED(factory->CreateStream(&stream)) &&
                      SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
                      SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
                      SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
                      SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
                      SUCCEEDED(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height)));
            WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
            ok = ok && SUCCEEDED(frame->SetPixelFormat(&format)) &&
                 SUCCEEDED(frame->WritePixels(static_cast<UINT>(height), static_cast<UINT>(width) * 4,
                     static_cast<UINT>(pixels.size()), pixels.data())) &&
                 SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
            for (IUnknown* object : {static_cast<IUnknown*>(frame), static_cast<IUnknown*>(encoder),
                     static_cast<IUnknown*>(stream), static_cast<IUnknown*>(factory)})
                if (object)
                    object->Release();
            return ok;
        }

        // The window's client area as the compositor has it, so a window bigger than the screen still comes out whole.
        // What's on the screen when that fails, with the cursor drawn in when Windows shows one.
        void Shot(const std::string& name)
        {
            RECT client{};
            GetClientRect(window, &client);
            POINT corner{0, 0};
            ClientToScreen(window, &corner);
            const int width = client.right;
            const int height = client.bottom;
            HDC screen = GetDC(nullptr);
            HDC memory = CreateCompatibleDC(screen);
            HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
            HGDIOBJ old = SelectObject(memory, bitmap);
            if (!PrintWindow(window, memory, PW_CLIENTONLY | PW_RENDERFULLCONTENT))
                BitBlt(memory, 0, 0, width, height, screen, corner.x, corner.y, SRCCOPY | CAPTUREBLT);
            CURSORINFO cursor{};
            cursor.cbSize = sizeof(cursor);
            if (GetCursorInfo(&cursor) && (cursor.flags & CURSOR_SHOWING))
            {
                ICONINFO icon{};
                if (GetIconInfo(cursor.hCursor, &icon))
                {
                    DrawIconEx(memory, cursor.ptScreenPos.x - corner.x - static_cast<int>(icon.xHotspot),
                        cursor.ptScreenPos.y - corner.y - static_cast<int>(icon.yHotspot), cursor.hCursor, 0, 0, 0,
                        nullptr, DI_NORMAL);
                    if (icon.hbmColor)
                        DeleteObject(icon.hbmColor);
                    if (icon.hbmMask)
                        DeleteObject(icon.hbmMask);
                }
            }
            SelectObject(memory, old);
            const auto file = outDir / (name + ".png");
            const bool ok = SavePng(bitmap, width, height, file);
            DeleteObject(bitmap);
            DeleteDC(memory);
            ReleaseDC(nullptr, screen);
            std::printf("shot %s%s\n", xt::paths::Text(file).c_str(), ok ? "" : " FAILED");
        }

        bool CoversMonitor(HWND other)
        {
            RECT rect{};
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            return GetWindowRect(other, &rect) &&
                   GetMonitorInfoW(MonitorFromWindow(other, MONITOR_DEFAULTTONEAREST), &monitor) &&
                   rect.left <= monitor.rcMonitor.left && rect.top <= monitor.rcMonitor.top &&
                   rect.right >= monitor.rcMonitor.right && rect.bottom >= monitor.rcMonitor.bottom;
        }

        bool TakeFocus()
        {
            const HWND front = GetForegroundWindow();
            DWORD process = 0;
            const DWORD frontThread = front ? GetWindowThreadProcessId(front, &process) : 0;
            if (front && front != window && process != GetCurrentProcessId() && CoversMonitor(front))
            {
                std::printf("a fullscreen window is in front, so the script won't take focus\n");
                return false;
            }
            const DWORD ours = GetWindowThreadProcessId(window, nullptr);
            for (int attempt = 0; attempt < 20 && GetForegroundWindow() != window; ++attempt)
            {
                const bool attached = frontThread && frontThread != ours && AttachThreadInput(frontThread, ours, TRUE);
                ShowWindow(window, SW_RESTORE);
                // Windows lets a window come to the front while Alt is down. It's let go once the window is in front,
                // so the window that had focus never sees Alt on its own.
                if (attempt > 0)
                    KeyEvent(VK_MENU, true);
                SetForegroundWindow(window);
                BringWindowToTop(window);
                if (attempt > 0)
                    KeyEvent(VK_MENU, false);
                if (attached)
                    AttachThreadInput(frontThread, ours, FALSE);
                Sleep(50);
            }
            return GetForegroundWindow() == window;
        }

        std::string Rest(std::istringstream& words)
        {
            std::string rest;
            std::getline(words, rest);
            const auto first = rest.find_first_not_of(' ');
            return first == std::string::npos ? std::string() : rest.substr(first);
        }

        const char* DeviceName(xt::input::Device device)
        {
            switch (device)
            {
            case xt::input::Device::Xbox:
                return "xbox";
            case xt::input::Device::PlayStation:
                return "playstation";
            default:
                return "keyboard";
            }
        }

        void Expect(std::istringstream& words)
        {
            std::string what, value;
            words >> what;
            if (what == "menu")
            {
                words >> value;
                Check(xt::input::MenuOpen() == (value == "open"), "menu " + value);
            }
            else if (what == "value")
            {
                // A row's value as the menu shows it, like "expect value player.basics.speed 110%".
                std::string id;
                words >> id;
                const std::string wanted = Rest(words);
                const xt::Feature* row = xt::catalog::Find(id);
                const std::string actual = row ? row->ValueText() : std::string("(no row)");
                Check(actual == wanted, "value " + id + " is '" + actual + "', wanted '" + wanted + "'");
            }
            else if (what == "layout")
            {
                words >> value;
                Check(xt::input::KeyboardLayout() == (value == "keyboard"), "layout " + value);
            }
            else if (what == "pointer")
            {
                words >> value;
                Check(xt::input::CursorMode() == (value == "on"), "menu pointer " + value);
            }
            else if (what == "device")
            {
                words >> value;
                const char* now = DeviceName(xt::input::LastDevice());
                Check(value == now, "last device " + value + " (is " + now + ")");
            }
            else if (what == "cursor")
            {
                // Shown means exactly one pointer on screen: the Windows cursor or the one the menu draws.
                words >> value;
                CURSORINFO cursor{};
                cursor.cbSize = sizeof(cursor);
                const bool windows = GetCursorInfo(&cursor) && (cursor.flags & CURSOR_SHOWING) && cursor.hCursor;
                bool drawn = false;
                {
                    std::scoped_lock held(xt::render::InputLock());
                    drawn = ImGui::GetCurrentContext() && ImGui::GetIO().MouseDrawCursor;
                }
                const int count = (windows ? 1 : 0) + (drawn ? 1 : 0);
                Check(value == "shown" ? count == 1 : count == 0,
                    std::format("pointer {} (Windows {}, menu {})", value, windows ? "on" : "off", drawn ? "on" : "off"));
            }
            else if (what == "log" || what == "nolog")
            {
                value = Rest(words);
                const bool found = LogSinceMark().find(value) != std::string::npos;
                Check(found == (what == "log"), what + " '" + value + "'");
            }
            else if (what == "game")
            {
                const Seen seen = game::Read();
                words >> what;
                if (what == "key" || what == "nokey")
                {
                    words >> value;
                    const UINT key = KeyCode(value);
                    Check(key && seen.key[key] == (what == "key"), "game " + what + " " + value);
                }
                else if (what == "typed")
                {
                    value = Rest(words);
                    const std::wstring wide(value.begin(), value.end());
                    Check(seen.typed.find(wide) != std::wstring::npos, "game typed '" + value + "'");
                }
                else if (what == "notext")
                    Check(seen.typed.empty(), "game got no characters");
                else if (what == "mouse" || what == "nomouse")
                    Check((seen.mouseTravel > 0) == (what == "mouse"),
                        "game " + what + " (travel " + std::to_string(seen.mouseTravel) + ")");
                else if (what == "click" || what == "noclick")
                    Check((seen.clicks > 0) == (what == "click"), "game " + what);
                else if (what == "pad" || what == "nopad")
                {
                    int ignored = 0;
                    const WORD buttons = PadButtons(words, ignored);
                    const bool all = (seen.padPressed & buttons) == buttons;
                    const bool none = (seen.padPressed & buttons) == 0;
                    Check(what == "pad" ? all : none, "game " + what);
                }
                else
                    Check(false, "unknown game check " + what);
            }
            else
                Check(false, "unknown check " + what);
        }

        void Step(const std::string& line)
        {
            std::istringstream words(line);
            std::string command;
            words >> command;
            int a = 0, b = 0;
            std::string name;
            if (command == "wait")
            {
                words >> a;
                Sleep(a);
            }
            else if (command == "key")
            {
                words >> name;
                a = 60;
                words >> a;
                if (const UINT key = KeyCode(name))
                    Tap(key, a);
                else
                    Check(false, "unknown key " + name);
                Sleep(60);
            }
            else if (command == "down" || command == "up")
            {
                words >> name;
                KeyEvent(KeyCode(name), command == "down");
                Sleep(30);
            }
            else if (command == "type")
                Type(Rest(words));
            else if (command == "move")
            {
                words >> a >> b;
                Move(a, b);
            }
            else if (command == "at")
            {
                float x = 0.5f, y = 0.5f;
                words >> x >> y;
                MoveTo(x, y);
                Sleep(30);
            }
            else if (command == "click")
            {
                words >> name;
                const UINT key = name == "right" ? VK_RBUTTON : name == "middle" ? VK_MBUTTON : VK_LBUTTON;
                Tap(key, 50);
                Sleep(60);
            }
            else if (command == "wheel")
            {
                words >> a;
                Wheel(a);
                Sleep(60);
            }
            else if (command == "pad")
            {
                int hold = 80;
                const WORD buttons = PadButtons(words, hold);
                pad.wButtons |= buttons;
                SetPad();
                Sleep(hold);
                pad.wButtons &= static_cast<WORD>(~buttons);
                SetPad();
                Sleep(80);
            }
            else if (command == "padhold" || command == "padrelease")
            {
                int ignored = 0;
                const WORD buttons = PadButtons(words, ignored);
                if (command == "padhold")
                    pad.wButtons |= buttons;
                else
                    pad.wButtons &= static_cast<WORD>(~buttons);
                SetPad();
                Sleep(30);
            }
            else if (command == "stick")
            {
                float x = 0, y = 0;
                int hold = 150;
                words >> x >> y >> hold;
                pad.sThumbLX = static_cast<SHORT>(x * 32767);
                pad.sThumbLY = static_cast<SHORT>(y * 32767);
                SetPad();
                Sleep(hold);
                pad.sThumbLX = pad.sThumbLY = 0;
                SetPad();
                Sleep(80);
            }
            else if (command == "show")
            {
                // Like "show Items Spawn": a page, then its tab, which can have spaces.
                words >> name;
                const std::string tab = Rest(words);
                if (!xt::novus::menu::Show(name, tab))
                    Check(false, "no page " + name + " with a tab '" + tab + "'");
                Sleep(300);
            }
            else if (command == "shot")
            {
                words >> name;
                Shot(name);
            }
            else if (command == "resize")
            {
                words >> a >> b;
                RECT rect{0, 0, a, b};
                AdjustWindowRect(&rect, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)), FALSE);
                SetWindowPos(window, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
                    SWP_NOMOVE | SWP_NOZORDER);
                Sleep(300);
            }
            else if (command == "away")
            {
                // Like a tab out: the window loses focus for a while and comes back.
                words >> a;
                ShowWindow(window, SW_MINIMIZE);
                Sleep(a);
                if (!TakeFocus())
                    Check(false, "couldn't come back to the front");
                Sleep(300);
            }
            else if (command == "forget")
                Mark();
            else if (command == "where")
            {
                ImVec2 menu;
                {
                    std::scoped_lock held(xt::render::InputLock());
                    menu = ImGui::GetIO().MousePos;
                }
                POINT at{};
                GetCursorPos(&at);
                ScreenToClient(window, &at);
                std::printf("line %d: menu pointer %.0f,%.0f, Windows cursor %ld,%ld, DirectInput drives it: %s\n",
                    lineNumber, menu.x, menu.y, at.x, at.y, xt::input::dinput::DrivesPointer() ? "yes" : "no");
            }
            else if (command == "note")
                std::printf("note: %s\n", Rest(words).c_str());
            else if (command == "expect")
                Expect(words);
            else
                Check(false, "unknown command " + command);
        }
    }

    std::vector<std::string> Options(const std::filesystem::path& file)
    {
        std::vector<std::string> options;
        std::ifstream in(file);
        std::string line;
        while (std::getline(in, line))
        {
            std::istringstream words(line);
            std::string word;
            if (!(words >> word) || !word.starts_with("--"))
                continue;
            do
                options.push_back(word);
            while (words >> word);
        }
        return options;
    }

    int Run(HWND target, const std::filesystem::path& file, const std::filesystem::path& out, std::function<bool()> ready)
    {
        window = target;
        outDir = out;
        std::error_code error;
        std::filesystem::create_directories(outDir, error);
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        std::ifstream in(file);
        if (!in)
        {
            std::printf("can't read %s\n", xt::paths::Text(file).c_str());
            PostMessageW(window, WM_CLOSE, 0, 0);
            return -1;
        }
        for (int waited = 0; !ready(); waited += 50)
        {
            if (waited > 15000)
            {
                std::printf("the kit didn't start drawing in 15 seconds\n");
                PostMessageW(window, WM_CLOSE, 0, 0);
                return -1;
            }
            Sleep(50);
        }
        if (!TakeFocus())
        {
            std::printf("couldn't bring the sandbox to the front\n");
            PostMessageW(window, WM_CLOSE, 0, 0);
            return -1;
        }
        POINT before{};
        GetCursorPos(&before);
        Sleep(300);
        Mark();

        std::string line;
        while (std::getline(in, line))
        {
            ++lineNumber;
            const auto first = line.find_first_not_of(" \t");
            if (first == std::string::npos || line[first] == '#' || line.compare(first, 2, "--") == 0)
                continue;
            if (GetForegroundWindow() != window)
            {
                std::printf("line %d: the sandbox lost focus, stopping\n", lineNumber);
                ++failures;
                break;
            }
            Step(line.substr(first));
        }

        pad = {};
        game::SetFakePad(pad);
        std::printf("%d check%s failed\n", failures, failures == 1 ? "" : "s");
        PostMessageW(window, WM_CLOSE, 0, 0);
        Sleep(200);
        SetCursorPos(before.x, before.y);
        CoUninitialize();
        return failures;
    }
}
