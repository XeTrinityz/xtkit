#include "xt/features/feature.h"
#include "xt/features/ticker.h"
#include "xt/toast.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cmath>
#include <format>

#include "xt/core/log.h"
#include "xt/features/settings.h"

namespace xt
{
    namespace
    {
        uint64_t Now()
        {
            using namespace std::chrono;
            return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
        }
    }

    namespace
    {
        bool SameText(std::string_view a, std::string_view b)
        {
            return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
                return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
            });
        }
    }

    Feature::Feature(std::string id, std::string label, std::string help)
        : id(std::move(id)), label(std::move(label)), help(std::move(help))
    {
        // Its settings.toml path. Mods made before the kit kept section.name.
        const bool valid = std::count(this->id.begin(), this->id.end(), '.') >= 1 && !this->id.starts_with('.') &&
                           !this->id.ends_with('.') && this->id.find("..") == std::string::npos;
        if (!valid)
            log::Error("feature id '{}' must look like page.tab.name", this->id);
        assert(valid);
    }

    const std::string& Feature::Id() const
    {
        return id;
    }

    const std::string& Feature::Label() const
    {
        return label;
    }

    const std::string& Feature::Help() const
    {
        return help;
    }

    std::string Feature::LabelCopy() const
    {
        std::scoped_lock guard(labelLock);
        return label;
    }

    void Feature::SetLabel(std::string text)
    {
        std::scoped_lock guard(labelLock);
        label = std::move(text);
    }

    std::string Feature::ValueText() const
    {
        return {};
    }

    void Feature::Step(int)
    {
    }

    void Feature::Press()
    {
    }

    bool Feature::IsDefault() const
    {
        return true;
    }

    void Feature::Reset()
    {
    }

    std::optional<Stored> Feature::Save() const
    {
        return std::nullopt;
    }

    bool Feature::Load(const Stored&)
    {
        return false;
    }

    std::string Feature::Stopped() const
    {
        if (ticker::Faulted(this))
            return "Turned off after an error. Restart the game to try again";
        return block ? block() : std::string();
    }

    std::string Feature::Blocked() const
    {
        std::string why = Stopped();
        if (why.empty() && wait)
            why = wait();
        return why;
    }

    void Feature::Touched()
    {
        if (changed)
            changed();
        if (saved)
            settings::Touched();
    }

    Toggle::Toggle(std::string id, std::string label, std::string help, bool on)
        : Feature(std::move(id), std::move(label), std::move(help)), on(on), initial(on)
    {
    }

    bool Toggle::On() const
    {
        return on;
    }

    std::string Toggle::ValueText() const
    {
        return on ? "On" : "Off";
    }

    void Toggle::Step(int direction)
    {
        Set(direction > 0);
    }

    void Toggle::Press()
    {
        Set(!on);
    }

    bool Toggle::IsDefault() const
    {
        return on == initial;
    }

    void Toggle::Reset()
    {
        Set(initial);
    }

    std::optional<Stored> Toggle::Save() const
    {
        return Stored(on.load());
    }

    bool Toggle::Load(const Stored& stored)
    {
        if (const auto value = std::get_if<bool>(&stored))
        {
            on = *value;
            return true;
        }
        return false;
    }

    void Toggle::Set(bool value)
    {
        if (value == on)
            return;
        on = value;
        Touched();
    }

    Slider::Slider(std::string id, std::string label, std::string help, float min, float max, float step, float value,
        std::string unit)
        : Feature(std::move(id), std::move(label), std::move(help)), min(min), max(max), step(step), unit(std::move(unit))
    {
        this->value = Snap(value);
        initial = this->value;
    }

    float Slider::Value() const
    {
        return value;
    }

    float Slider::Fraction() const
    {
        const float now = value;
        if (min < initial && initial < max)
        {
            if (now <= initial)
                return 0.5f * (now - min) / (initial - min);
            return 0.5f + 0.5f * (now - initial) / (max - initial);
        }
        return max > min ? (now - min) / (max - min) : 0.0f;
    }

    std::string Slider::ValueText() const
    {
        if (Live() && !known)
            return "--";
        return TextOf(value);
    }

    std::string Slider::TextOf(float shown) const
    {
        if (text)
            if (std::string named = text(shown); !named.empty())
                return named;
        return std::format("{:g}{}", shown, unit);
    }

    void Slider::Step(int direction)
    {
        Set(value + step * static_cast<float>(direction));
    }

    void Slider::SetValue(float next)
    {
        Set(std::clamp(next, min, max));
    }

    float Slider::Min() const
    {
        return min;
    }

    float Slider::Max() const
    {
        return max;
    }

    float Slider::Default() const
    {
        return initial;
    }

    const std::string& Slider::Unit() const
    {
        return unit;
    }

    void Slider::SetFraction(float fraction)
    {
        fraction = std::clamp(fraction, 0.0f, 1.0f);
        if (min < initial && initial < max)
        {
            if (fraction <= 0.5f)
                Set(min + fraction * 2 * (initial - min));
            else
                Set(initial + (fraction - 0.5f) * 2 * (max - initial));
        }
        else
            Set(min + fraction * (max - min));
    }

    bool Slider::IsDefault() const
    {
        // The game owns a live value, so it's never the player's change to put back.
        return Live() || std::fabs(value - initial) < 1e-5f;
    }

    void Slider::Reset()
    {
        if (!Live())
            Set(initial);
    }

    std::optional<Stored> Slider::Save() const
    {
        if (Live())
            return std::nullopt;
        return Stored(static_cast<double>(value.load()));
    }

    bool Slider::Load(const Stored& stored)
    {
        if (Live())
            return false;
        if (const auto number = std::get_if<double>(&stored); number && std::isfinite(*number))
        {
            value = Snap(static_cast<float>(*number));
            return true;
        }
        return false;
    }

    // Steps like 0.1 drift in float, so values live on the step grid. The clamp comes after, for a
    // range that isn't a whole number of steps.
    float Slider::StepSize() const
    {
        return step;
    }

    float Slider::Snapped(float next) const
    {
        return Snap(next);
    }

    float Slider::Snap(float next) const
    {
        if (step > 0)
            next = min + std::round((next - min) / step) * step;
        return std::clamp(next, min, max);
    }

    void Slider::Set(float next)
    {
        next = Snap(next);
        if (std::fabs(next - value) < 1e-5f)
            return;
        value = next;
        if (Live())
        {
            pending = true;
            changedAt = Now();
        }
        Touched();
    }

    bool Slider::Live() const
    {
        return static_cast<bool>(read);
    }

    bool Slider::Known() const
    {
        return known;
    }

    void Slider::Update(uint64_t now, bool menuOpen)
    {
        if (pending.exchange(false) && write)
            write(value);
        // A read right after the player moved it would pull the slider back before the game took the change.
        if (!menuOpen || !read || now - changedAt < 1000 || now - lastRead < 250)
            return;
        lastRead = now;
        if (const auto got = read())
        {
            value = Snap(*got);
            known = true;
        }
        else
            known = false;
    }

    Choice::Choice(std::string id, std::string label, std::string help, std::vector<std::string> options, int index)
        : Feature(std::move(id), std::move(label), std::move(help)), choices(std::move(options))
    {
        if (choices.empty())
            choices.push_back("-");
        this->index = std::clamp(index, 0, static_cast<int>(choices.size()) - 1);
        initial = this->index;
    }

    int Choice::Index() const
    {
        return index;
    }

    int Choice::Count() const
    {
        return static_cast<int>(choices.size());
    }

    const std::vector<std::string>& Choice::Options() const
    {
        return choices;
    }

    const std::string& Choice::Selected() const
    {
        return choices[index];
    }

    std::string Choice::ValueText() const
    {
        return Selected();
    }

    void Choice::Step(int direction)
    {
        // A choice that ran shows Done until it moves to another option.
        ClearPressed();
        const int count = static_cast<int>(choices.size());
        Set(((index + direction) % count + count) % count);
    }

    void Choice::Press()
    {
        if (run)
        {
            MarkPressed();
            run();
        }
        else
            Step(1);
    }

    bool Choice::IsDefault() const
    {
        return run || index == initial;
    }

    void Choice::Reset()
    {
        Set(initial);
    }

    std::optional<Stored> Choice::Save() const
    {
        return Stored(choices[index]);
    }

    void Choice::SetOptions(std::vector<std::string> list)
    {
        if (list.empty())
            list.push_back("-");
        if (list == choices)
            return;
        const auto kept = std::ranges::find(list, choices[index]);
        index = kept == list.end() ? 0 : static_cast<int>(kept - list.begin());
        choices = std::move(list);
        if (initial >= Count())
            initial = 0;
    }

    void Choice::Pick(int next)
    {
        if (next < 0 || next >= Count())
            return;
        ClearPressed();
        Set(next);
    }

    void Choice::Offer(std::vector<std::string> list)
    {
        std::scoped_lock guard(offerLock);
        offered = std::move(list);
    }

    void Choice::Sync()
    {
        std::optional<std::vector<std::string>> taken;
        {
            std::scoped_lock guard(offerLock);
            taken.swap(offered);
        }
        if (taken)
            SetOptions(std::move(*taken));
    }

    bool Choice::Load(const Stored& stored)
    {
        const auto name = std::get_if<std::string>(&stored);
        if (!name)
            return false;
        for (size_t i = 0; i < choices.size(); ++i)
            if (SameText(choices[i], *name))
            {
                index = static_cast<int>(i);
                return true;
            }
        return false;
    }

    void Choice::Set(int next)
    {
        if (next == index)
            return;
        index = next;
        Touched();
    }

    Button::Button(std::string id, std::string label, std::string help, std::function<void()> run)
        : Feature(std::move(id), std::move(label), std::move(help)), run(std::move(run))
    {
        saved = false;
    }

    void Button::Press()
    {
        if (Working())
            return;
        MarkPressed();
        stale = true;
        if (run)
            run();
        if (changed)
            changed();
    }

    std::string Button::ValueText() const
    {
        if (read)
        {
            std::scoped_lock guard(readLock);
            return readText;
        }
        return value ? value() : std::string{};
    }

    void Button::Remember(std::string text)
    {
        {
            std::scoped_lock guard(readLock);
            stored = std::move(text);
        }
        // Straight to the file, not through Touched, since this can come from the game thread and `changed` is the
        // menu's.
        if (saved)
            settings::Touched();
    }

    std::string Button::Remembered() const
    {
        std::scoped_lock guard(readLock);
        return stored;
    }

    std::optional<xt::Stored> Button::Save() const
    {
        std::scoped_lock guard(readLock);
        if (stored.empty())
            return std::nullopt;
        return xt::Stored(stored);
    }

    bool Button::Load(const xt::Stored& line)
    {
        const auto text = std::get_if<std::string>(&line);
        if (!text)
            return false;
        std::scoped_lock guard(readLock);
        stored = *text;
        return true;
    }

    void Button::Update(uint64_t now)
    {
        // A press reads again at once, so the row shows what the button just did.
        if (!stale.exchange(false) && now - lastRead < 250)
            return;
        lastRead = now;
        std::string text = read();
        std::scoped_lock guard(readLock);
        readText = std::move(text);
    }

    float Feature::SincePressed() const
    {
        const uint64_t at = pressedAt;
        return at ? static_cast<float>(Now() - at) / 1000.0f : INFINITY;
    }

    void Feature::MarkPressed()
    {
        {
            std::scoped_lock guard(flashLock);
            flashText.clear();
            flashFailed = false;
            flashed = false;
        }
        pressedAt = Now();
    }

    void Feature::Flash(std::string text, bool failed)
    {
        // Every result is a toast, in both layouts and with the menu closed. A row never shows it, since most don't fit.
        if (failed)
            toast::Warn(LabelCopy(), text.empty() ? std::string("Failed") : text);
        else
            toast::Success(LabelCopy(), text.empty() ? std::string("Done") : text);
        {
            std::scoped_lock guard(flashLock);
            flashText = std::move(text);
            flashFailed = failed;
            flashed = true;
        }
        pressedAt = Now();
        workingSince = 0;
    }

    void Feature::Work()
    {
        workingSince = std::max<uint64_t>(Now(), 1);
    }

    bool Feature::Working() const
    {
        constexpr uint64_t limitMs = 10000;
        const uint64_t since = workingSince;
        return since && Now() - since < limitMs;
    }

    std::string Feature::FlashText() const
    {
        std::scoped_lock guard(flashLock);
        return flashText;
    }

    bool Feature::FlashFailed() const
    {
        std::scoped_lock guard(flashLock);
        return flashFailed;
    }

    bool Feature::Flashed() const
    {
        std::scoped_lock guard(flashLock);
        return flashed;
    }

    void Feature::ClearPressed()
    {
        pressedAt = 0;
    }

    Group::Group(std::string id, std::string label, std::string help)
        : Feature(std::move(id), std::move(label), std::move(help))
    {
        block = [this]() -> std::string {
            std::string first;
            for (const Feature* option : options)
            {
                std::string why = option->Blocked();
                if (why.empty())
                    return {};
                if (first.empty())
                    first = std::move(why);
            }
            return first;
        };
    }

    std::string Group::ValueText() const
    {
        const auto on = std::ranges::count_if(options, [](const Feature* option) {
            const auto toggle = dynamic_cast<const Toggle*>(option);
            return toggle && toggle->On();
        });
        return on ? std::format("{} on", on) : std::string{};
    }

    Readout::Readout(std::string id, std::string label, std::string help, std::function<std::string()> read)
        : Feature(std::move(id), std::move(label), std::move(help)), read(std::move(read))
    {
        saved = false;
    }

    std::string Readout::ValueText() const
    {
        std::lock_guard lock(mutex);
        return text;
    }

    void Readout::Update(uint64_t now)
    {
        if (!read || now - lastRead < 1000)
            return;
        lastRead = now;
        Set(read());
    }

    void Readout::Set(std::string value)
    {
        std::lock_guard lock(mutex);
        text = std::move(value);
    }

    TextField::TextField(std::string id, std::string label, std::string help, std::function<std::string()> read,
        std::function<void(std::string)> write)
        : Feature(std::move(id), std::move(label), std::move(help)), read(std::move(read)), write(std::move(write))
    {
        saved = false;
    }

    std::string TextField::ValueText() const
    {
        return read ? read() : std::string{};
    }

    void TextField::Set(std::string text)
    {
        if (write)
            write(std::move(text));
        if (changed)
            changed();
    }
}
