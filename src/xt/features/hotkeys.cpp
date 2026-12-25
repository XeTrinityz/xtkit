#include "xt/features/hotkeys.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <mutex>
#include <utility>

#include "xt/core/log.h"
#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/features/settings.h"
#include "xt/input/actions.h"
#include "xt/input/wndproc.h"
#include "xt/novus/notify.h"
#include "xt/toast.h"

namespace xt::hotkeys
{
    namespace
    {
        // How long a button has to say what it did before the hotkey says it was pressed.
        constexpr ULONGLONG ResultMs = 400;

        struct Binding
        {
            std::string id;
            Combo combo;
            std::vector<std::string> keys;
            std::optional<float> value;
        };

        // Never held while calling into settings, the keyboard or a row, since those have locks of their own.
        std::mutex lock;
        std::vector<Binding> bindings;
        std::vector<std::string> pressed;

        // Render thread.
        struct Asked
        {
            const Feature* row = nullptr;
            ULONGLONG until = 0;
        };
        Asked asked;
        struct Waiting
        {
            const Feature* row = nullptr;
            ULONGLONG since = 0;
        };
        std::vector<Waiting> waiting;

        std::string Shown(UINT key)
        {
            const std::string name = input::NameOfKey(key);
            constexpr std::pair<std::string_view, const char*> Names[] = {
                {"INSERT", "Ins"}, {"DELETE", "Del"}, {"HOME", "Home"}, {"END", "End"}, {"PAGEUP", "PgUp"},
                {"PAGEDOWN", "PgDn"}, {"PAUSE", "Pause"}, {"SCROLLLOCK", "ScrLk"}, {"MOUSE3", "Middle Mouse"},
                {"MOUSE4", "Mouse 4"}, {"MOUSE5", "Mouse 5"}, {"NUMPADPLUS", "Num +"}, {"NUMPADMINUS", "Num -"},
                {"NUMPADMULTIPLY", "Num *"}, {"NUMPADDIVIDE", "Num /"}, {"NUMPADPERIOD", "Num ."},
            };
            for (const auto& [each, shown] : Names)
                if (name == each)
                    return shown;
            return name.starts_with("NUMPAD") ? "Num " + name.substr(6) : name;
        }

        std::vector<std::string> Keycaps(const Combo& combo)
        {
            std::vector<std::string> keys;
            if (combo.ctrl)
                keys.push_back("Ctrl");
            if (combo.shift)
                keys.push_back("Shift");
            keys.push_back(Shown(combo.key));
            return keys;
        }

        std::string Joined(const std::vector<std::string>& keys, std::string_view between)
        {
            std::string text;
            for (const auto& key : keys)
                text += (text.empty() ? std::string() : std::string(between)) + key;
            return text;
        }

        std::string Written(const Combo& combo)
        {
            return std::string(combo.ctrl ? "CTRL+" : "") + (combo.shift ? "SHIFT+" : "") + input::NameOfKey(combo.key);
        }

        std::string Upper(std::string_view text)
        {
            std::string upper;
            for (const char c : text)
                if (c != ' ')
                    upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return upper;
        }

        // The other way round from Written. Its key is 0 when it can't be read.
        Combo Read(std::string_view text)
        {
            Combo combo;
            std::string rest = Upper(text);
            for (size_t plus = rest.find('+'); plus != std::string::npos; plus = rest.find('+'))
            {
                const std::string held = rest.substr(0, plus);
                if (held == "CTRL")
                    combo.ctrl = true;
                else if (held == "SHIFT")
                    combo.shift = true;
                else
                    return {};
                rest.erase(0, plus + 1);
            }
            combo.key = input::KeyNamed(rest);
            return combo;
        }

        // With the lock held.
        Binding* Find(std::string_view id)
        {
            const auto it = std::ranges::find(bindings, id, &Binding::id);
            return it == bindings.end() ? nullptr : &*it;
        }

        std::string NameOf(const std::string& id)
        {
            const Feature* row = catalog::Find(id);
            return row ? row->Label() : id;
        }

        void KeepValue(const std::string& id, float value)
        {
            {
                std::scoped_lock guard(lock);
                Binding* binding = Find(id);
                if (!binding || binding->value == value)
                    return;
                binding->value = value;
            }
            settings::Touched();
        }

        // Between its default and the value the player last gave it.
        void Swap(Slider& slider)
        {
            std::optional<float> value;
            {
                std::scoped_lock guard(lock);
                if (const Binding* binding = Find(slider.Id()))
                    value = binding->value;
            }
            if (!slider.IsDefault())
            {
                KeepValue(slider.Id(), slider.Value());
                slider.Reset();
            }
            else if (value)
                slider.SetValue(*value);
            else
            {
                toast::Info(slider.Label(), "Set a value in the menu first");
                return;
            }
            toast::Info(slider.Label(), slider.ValueText());
        }

        void PressAndWatch(Feature& row)
        {
            row.Press();
            std::erase_if(waiting, [&row](const Waiting& each) { return each.row == &row; });
            waiting.push_back({&row, GetTickCount64()});
        }

        void PressButton(Button& button)
        {
            if (button.Working())
                return;
            const ULONGLONG now = GetTickCount64();
            const bool answered = asked.row == &button && now < asked.until;
            asked = {};
            if (!answered)
            {
                if (button.ask)
                    button.confirm = button.ask();
                if (!button.confirm.empty())
                {
                    const std::string stop = button.confirm.ends_with('.') ? "" : ".";
                    const std::string text = button.confirm + stop + " Press " + Joined(KeysOf(button), " + ") + " again to do it";
                    // For as long as the toast is there to answer.
                    asked = {&button, now + static_cast<ULONGLONG>(novus::Notify::Stay(novus::ToastKind::Warning, button.Label(), text) * 1000)};
                    toast::Warn(button.Label(), text);
                    return;
                }
            }
            PressAndWatch(button);
        }

        void Run(Feature& row)
        {
            row.Sync();
            if (row.hidden && row.hidden())
            {
                toast::Warn(row.Label(), "Not available right now");
                return;
            }
            if (const std::string why = row.Blocked(); !why.empty())
            {
                toast::Warn(row.Label(), why);
                return;
            }
            if (const auto toggle = dynamic_cast<Toggle*>(&row))
            {
                toggle->Press();
                if (toggle->On())
                    toast::Success(toggle->Label(), "On");
                else
                    toast::Info(toggle->Label(), "Off");
            }
            else if (const auto slider = dynamic_cast<Slider*>(&row))
                Swap(*slider);
            else if (const auto choice = dynamic_cast<Choice*>(&row))
            {
                if (choice->run)
                {
                    PressAndWatch(*choice);
                    return;
                }
                choice->Step(1);
                toast::Info(choice->Label(), choice->ValueText());
            }
            else if (const auto button = dynamic_cast<Button*>(&row))
                PressButton(*button);
        }

        // The extra mouse buttons don't come through the keyboard. The game still gets them.
        void PollMouse()
        {
            constexpr std::array<UINT, 3> Buttons = {VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
            static std::array<bool, 3> down{};
            for (size_t i = 0; i < Buttons.size(); ++i)
            {
                const bool now = (GetAsyncKeyState(static_cast<int>(Buttons[i])) & 0x8000) != 0;
                const bool fresh = now && !down[i];
                down[i] = now;
                if (fresh && input::Focused() && !input::keyboard::Capturing())
                    Press({Buttons[i], (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0, (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0},
                        input::MenuOpen() && Buttons[i] == input::CursorKey());
            }
        }
    }

    bool Allowed(const Feature& row)
    {
        // Going through the open keys with a key would leave the player guessing which one opens the menu.
        if (row.Id() == "settings.menu.openkey")
            return false;
        if (const auto button = dynamic_cast<const Button*>(&row))
            return button->link.empty();
        if (const auto slider = dynamic_cast<const Slider*>(&row))
            return !slider->Live();
        return dynamic_cast<const Toggle*>(&row) || dynamic_cast<const Choice*>(&row);
    }

    std::vector<std::string> KeysOf(const Feature& row)
    {
        std::scoped_lock guard(lock);
        const Binding* binding = Find(row.Id());
        return binding ? binding->keys : std::vector<std::string>();
    }

    bool Matches(const Feature& row, std::string_view query)
    {
        const std::vector<std::string> keys = KeysOf(row);
        if (keys.empty())
            return false;
        const std::string wanted = Upper(query);
        return wanted == "HOTKEY" || wanted == "HOTKEYS" || wanted == Upper(keys.back()) || wanted == Upper(Joined(keys, "+"));
    }

    bool Bind(const Feature& row, const Combo& combo)
    {
        const bool alone = !combo.ctrl && !combo.shift;
        if (!input::KeyNamed(input::NameOfKey(combo.key)) || (alone && combo.key == input::ToggleKey()))
            return false;
        const std::vector<std::string> keys = Keycaps(combo);
        std::string from;
        std::optional<float> value;
        {
            std::scoped_lock guard(lock);
            std::erase_if(bindings, [&](const Binding& each) {
                if (each.combo != combo || each.id == row.Id())
                    return false;
                from = each.id;
                return true;
            });
            Binding* binding = Find(row.Id());
            if (!binding)
                binding = &bindings.emplace_back(Binding{row.Id()});
            binding->combo = combo;
            binding->keys = keys;
            value = binding->value;
        }
        settings::Touched();
        const std::string text = Joined(keys, " + ");
        log::Info("hotkeys: {} is on {}", text, row.Id());
        if (!from.empty())
            toast::Info(row.Label(), text + " was on " + NameOf(from));
        else if (const auto slider = dynamic_cast<const Slider*>(&row))
        {
            if (!slider->IsDefault())
                value = slider->Value();
            const std::string normal = slider->TextOf(slider->Default());
            toast::Info(row.Label(), value ? text + " switches between " + normal + " and " + slider->TextOf(*value)
                                           : "Move the slider first, then " + text + " switches between that and " + normal);
        }
        else if (alone && ((combo.key >= 'A' && combo.key <= 'Z') || (combo.key >= '0' && combo.key <= '9')))
            toast::Warn(row.Label(), "The game won't get " + text + " while it's a hotkey");
        return true;
    }

    void Clear(const Feature& row)
    {
        {
            std::scoped_lock guard(lock);
            if (!std::erase_if(bindings, [&row](const Binding& each) { return each.id == row.Id(); }))
                return;
        }
        log::Info("hotkeys: {} has none now", row.Id());
        settings::Touched();
    }

    void Release(UINT key)
    {
        std::string from;
        {
            std::scoped_lock guard(lock);
            std::erase_if(bindings, [&](const Binding& each) {
                if (each.combo != Combo{key})
                    return false;
                from = each.id;
                return true;
            });
        }
        if (from.empty())
            return;
        settings::Touched();
        toast::Info(NameOf(from), Shown(key) + " opens the menu now, so its hotkey is gone");
    }

    bool Press(const Combo& combo, bool menus)
    {
        std::scoped_lock guard(lock);
        const Binding* best = nullptr;
        const auto held = [](const Combo& each) { return int{each.ctrl} + int{each.shift}; };
        for (const Binding& each : bindings)
            if (each.combo.key == combo.key && (!each.combo.ctrl || combo.ctrl) && (!each.combo.shift || combo.shift) &&
                (!best || held(each.combo) > held(best->combo)))
                best = &each;
        if (!best || (menus && held(best->combo) == 0))
            return false;
        pressed.push_back(best->id);
        return true;
    }

    void Frame()
    {
        PollMouse();
        std::vector<std::string> ran;
        std::vector<std::string> ids;
        {
            std::scoped_lock guard(lock);
            ran.swap(pressed);
            for (const Binding& each : bindings)
                ids.push_back(each.id);
        }
        for (const std::string& id : ran)
            if (Feature* row = catalog::Find(id); row && Allowed(*row))
                Run(*row);
        for (const std::string& id : ids)
            if (const auto slider = dynamic_cast<const Slider*>(catalog::Find(id)); slider && !slider->IsDefault())
                KeepValue(id, slider->Value());

        const ULONGLONG now = GetTickCount64();
        std::erase_if(waiting, [now](const Waiting& each) {
            if (each.row->Flashed())
                return true;
            if (each.row->Working() || now - each.since < ResultMs)
                return false;
            toast::Info(each.row->LabelCopy(), "Pressed");
            return true;
        });
    }

    void Restore(std::vector<Saved> saved)
    {
        std::vector<Binding> read;
        for (Saved& each : saved)
        {
            const Combo combo = Read(each.combo);
            if (!combo.key)
            {
                log::Warn("settings: [hotkeys] '{}' isn't a key for {}", each.combo, each.id);
                continue;
            }
            read.push_back({std::move(each.id), combo, Keycaps(combo), each.value});
        }
        std::scoped_lock guard(lock);
        bindings = std::move(read);
    }

    std::vector<Saved> All()
    {
        std::scoped_lock guard(lock);
        std::vector<Saved> saved;
        for (const Binding& each : bindings)
            saved.push_back({each.id, Written(each.combo), each.value});
        return saved;
    }
}
