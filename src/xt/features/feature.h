#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "xt/ui/icons.h"

namespace xt
{
    // What a feature puts in settings.toml.
    using Stored = std::variant<bool, double, std::string>;

    // The most characters a feature's help may have. It shows as one line beside the row's control, so a longer one is
    // cut short in the menu.
    inline constexpr std::size_t HelpLimit = 40;

    // One option, declared once. The menu row, settings.toml and ALL OFF all come from it.
    // The menu changes values on the render thread and ticks read them on the game thread, so the
    // values themselves are atomics.
    class Feature
    {
    public:
        // The id looks like page.tab.name, and is where settings.toml keeps the value.
        Feature(std::string id, std::string label, std::string help);
        virtual ~Feature() = default;

        const std::string& Id() const;
        const std::string& Label() const;
        const std::string& Help() const;
        // For rows the player names, like a saved spot. Render thread.
        void SetLabel(std::string text);
        // The label from any thread, for a row the player can rename.
        std::string LabelCopy() const;

        virtual std::string ValueText() const;
        virtual void Step(int direction);
        virtual void Press();

        virtual bool IsDefault() const;
        // Back to default the way the player would, for ALL OFF.
        virtual void Reset();

        virtual std::optional<Stored> Save() const;
        // From settings.toml at start. Doesn't count as the player changing it. False when the value
        // doesn't fit this feature.
        virtual bool Load(const Stored& value);

        // Why the row can't be used right now, or empty when it can.
        std::string Blocked() const;
        // Why the feature can't run at all, or empty when it can. Blocked without `wait`.
        std::string Stopped() const;

        // Seconds since the row last ran something, so the menu can show that it happened. Infinite for rows that don't
        // run anything.
        float SincePressed() const;

        // Any thread. What a button's job found when it finished, as a toast under the row's name. Empty text says Done.
        // `failed` is for a job that couldn't act, like "No marker set", and shows as a warning.
        void Flash(std::string text, bool failed = false);
        // What the row says in place of Done, or empty for Done itself.
        std::string FlashText() const;
        bool FlashFailed() const;
        // Whether the last press has said what it did yet.
        bool Flashed() const;

        // Any thread. Marks the row as busy with a job that ends later, like one that waits on the game. A button isn't
        // pressed again while it's busy. Flash ends it, and so do ten seconds, so a job that never reports back can't
        // lock its row for good.
        void Work();
        bool Working() const;

        // Render thread, every frame the row is listed, so a row can take up what another thread handed it.
        virtual void Sync()
        {
        }

        // Asked every frame the row is on screen, and by the ticker at 20 Hz before it ticks the feature, so it must be
        // cheap and safe on the render thread and the game thread. While it gives a reason the feature counts as off.
        std::function<std::string()> block;
        // A reason that locks the row without turning the feature off, like no save loaded. The menu shows it the way it
        // shows block's, which wins when both give one. A feature that's on keeps ticking through it, so its tick has
        // to cope, and what it holds isn't put back, like a setting that must stay through a loading screen. Asked like
        // block.
        std::function<std::string()> wait;
        // True while the row has nothing to act on, like a place that isn't in this map. The row and a heading with
        // nothing left under it aren't shown. Asked every frame, so it must be cheap. Render thread.
        std::function<bool()> hidden;
        // Runs after the player changes the value. Render thread.
        std::function<void()> changed;
        // Runs at 20 Hz on the game thread while the feature isn't at its default.
        std::function<void()> tick;
        // Runs once on the game thread when the feature goes back to default.
        std::function<void()> restore;
        // Runs every frame the row has focus or its options are open, like to mark what the row is about. Render
        // thread.
        std::function<void()> onFocus;

        // The row's own settings and actions, like Rename or Delete on a saved spot. The options key opens them over the
        // row, even while it's locked. A Button or a TextField runs and closes them. Anything else, like a Toggle, shows
        // its value and changes in place. Each is kept for as long as the row is.
        std::vector<Feature*> options;

        // The game icon beside the row, for themes that show one.
        ui::icons::Icon icon{};
        // A look-and-feel choice. ALL OFF leaves it alone.
        bool preference = false;
        // Unsaved features are back to default every time the game starts.
        bool saved = true;

    protected:
        void Touched();
        // For a row that runs something, as it runs, and to stop showing that once it moves on.
        void MarkPressed();
        void ClearPressed();

    private:
        std::string id;
        std::string label;
        // Held while SetLabel writes the label and while Flash copies it from another thread. The menu reads it on the
        // render thread, where SetLabel runs, so it needs none.
        mutable std::mutex labelLock;
        std::string help;
        std::atomic<uint64_t> pressedAt = 0;
        std::atomic<uint64_t> workingSince = 0;
        mutable std::mutex flashLock;
        std::string flashText;
        bool flashFailed = false;
        bool flashed = false;
    };

    class Toggle final : public Feature
    {
    public:
        Toggle(std::string id, std::string label, std::string help, bool on = false);

        bool On() const;
        std::string ValueText() const override;
        // Right switches it on and left switches it off, so held keys can't flicker it.
        void Step(int direction) override;
        void Press() override;
        bool IsDefault() const override;
        void Reset() override;
        std::optional<xt::Stored> Save() const override;
        bool Load(const Stored& value) override;

    private:
        void Set(bool value);
        std::atomic<bool> on;
        bool initial;
    };

    class Slider final : public Feature
    {
    public:
        Slider(std::string id, std::string label, std::string help, float min, float max, float step, float value,
            std::string unit);

        float Value() const;
        // A default inside the range sits in the middle, so 100% lines up on sliders with different ends.
        float Fraction() const;
        std::string ValueText() const override;
        // A value the way ValueText shows it.
        std::string TextOf(float value) const;
        void Step(int direction) override;
        // For dragging. Snaps to the step.
        void SetFraction(float fraction);
        // For a control that edits the number itself, like a slider that's dragged. Snaps to the step.
        void SetValue(float value);
        // What a value would become, snapped to the step and kept in range.
        float Snapped(float value) const;
        float Min() const;
        float Max() const;
        float Default() const;
        float StepSize() const;
        const std::string& Unit() const;

        // For a value the game owns, like the time of day. `read` runs on the game thread four times a second while the
        // menu is open and the slider follows it, apart from the second after the player moves it. A change the player
        // makes goes to `write` on the game thread, once. A slider with a read isn't saved, has no default to go back
        // to, and shows -- until a read finds the value.
        std::function<std::optional<float>()> read;
        std::function<void(float)> write;
        bool Live() const;
        // False until a read found the value, and while it can't.
        bool Known() const;
        // Game thread, from the ticker. Writes a change, and reads while the menu is open.
        void Update(uint64_t now, bool menuOpen);
        // Names a value in place of the number and its unit, like Game at the lowest field of view. Empty shows the
        // number. Asked every frame the row is on screen, so it must be cheap. Render thread.
        std::function<std::string(float)> text;
        // Reads a value typed the way `text` shows it, like 14:30, or nothing when it can't. Without it a typed value
        // is a plain number. Render thread.
        std::function<std::optional<float>(std::string_view)> parse;
        // A drag only takes hold when the slider is let go. For a value that moves the layout the slider sits in,
        // like the menu's scale, which would otherwise slide out from under the pointer.
        bool onRelease = false;
        bool IsDefault() const override;
        void Reset() override;
        std::optional<xt::Stored> Save() const override;
        bool Load(const Stored& value) override;

    private:
        float Snap(float value) const;
        void Set(float value);
        float min;
        float max;
        float step;
        std::atomic<float> value;
        float initial;
        std::string unit;
        std::atomic<bool> known = false;
        std::atomic<bool> pending = false;
        std::atomic<uint64_t> changedAt = 0;
        uint64_t lastRead = 0;
    };

    class Choice final : public Feature
    {
    public:
        Choice(std::string id, std::string label, std::string help, std::vector<std::string> options, int index = 0);

        int Index() const;
        // For a control that picks an option outright, like a dropdown.
        void Pick(int index);
        // How many options there are, so the menu can stop a held key at either end.
        int Count() const;
        const std::string& Selected() const;
        const std::vector<std::string>& Options() const;
        std::string ValueText() const override;
        // Wraps around at both ends.
        void Step(int direction) override;
        void Press() override;
        bool IsDefault() const override;
        void Reset() override;
        // Saved by name, so adding or reordering options doesn't break old files.
        std::optional<xt::Stored> Save() const override;
        bool Load(const Stored& value) override;
        // For a list that follows the game, like the parts fitted now. Keeps the option shown when it's still there.
        // Render thread, so only for a choice no tick reads.
        void SetOptions(std::vector<std::string> list);
        // Any thread. The list SetOptions takes the next time the row is listed, like one a game-thread job found.
        void Offer(std::vector<std::string> list);
        void Sync() override;

        // Makes the choice pick what to act on. Select runs this on the option shown instead of stepping, and the
        // choice never counts as on.
        std::function<void()> run;

    private:
        void Set(int index);
        std::vector<std::string> choices;
        std::atomic<int> index;
        int initial;
        std::mutex offerLock;
        std::optional<std::vector<std::string>> offered;
    };

    class Button final : public Feature
    {
    public:
        Button(std::string id, std::string label, std::string help, std::function<void()> run);

        void Press() override;
        std::string ValueText() const override;

        // What the menu says before running a button whose change stays in the save. Empty runs it straight away.
        std::string confirm;
        // For a confirm that depends on the game, like how many parts a swap replaces. It fills `confirm` each time
        // the button is chosen, so it must be cheap. Render thread.
        std::function<std::string()> ask;
        // Shown in place of Run, like how far the button takes you. Asked every frame, so it must be cheap. Render
        // thread.
        std::function<std::string()> value;
        // Reads what the button acts on from the game, like your health beside Heal. It runs on the game thread four
        // times a second while the menu is open and the row isn't blocked, and again right after the button is pressed.
        // Its text shows in place of Run. Set it or `value`, not both.
        std::function<std::string()> read;
        // Game thread, from the ticker.
        void Update(uint64_t now);

        // For a button that keeps a line of its own, like a saved place. Any thread. With `saved` set it's kept in
        // settings.toml under the button's id, and an empty line clears it.
        void Remember(std::string text);
        std::string Remembered() const;
        std::optional<xt::Stored> Save() const override;
        bool Load(const xt::Stored& value) override;
        // The main thing to do where it sits, like Done or Spawn. Drawn as a filled accent button.
        bool primary = false;
        // For one that opens something outside the menu, like a web page: the glyph it leads with, by name. The keyboard
        // and mouse layout gives it a wide button with its help on it.
        std::string link;
        // What it does can't be undone, like a reset. Its button and its question are red. Anything else that asks
        // first stays in the accent.
        bool danger = false;

    private:
        std::function<void()> run;
        mutable std::mutex readLock;
        std::string readText;
        std::string stored;
        uint64_t lastRead = 0;
        std::atomic<bool> stale = false;
    };

    // A row that only opens its options, like a set of jumps or builds. Its value says how many of its toggles are on.
    // It's locked while every option is, for the first one's reason. Nothing saved.
    class Group final : public Feature
    {
    public:
        Group(std::string id, std::string label, std::string help);

        std::string ValueText() const override;
    };

    // A row that only shows something from the game, like the time. Nothing to change or save.
    class Readout final : public Feature
    {
    public:
        // `read` runs on the game thread about once a second while the menu is open. Empty for a row that's handed its
        // text with Set.
        Readout(std::string id, std::string label, std::string help, std::function<std::string()> read);

        std::string ValueText() const override;
        // Game thread. Reads again when a second has passed.
        void Update(uint64_t now);
        // For a row something else reads for, like the inventory tab's rows. Any thread.
        void Set(std::string value);

    private:
        std::function<std::string()> read;
        uint64_t lastRead = 0;
        mutable std::mutex mutex;
        std::string text;
    };

    // A line of text the player types, like a saved spot's name. Selecting it opens a box to type in, and keeping
    // what's typed hands it to `write`. Nothing saved in settings.toml. Render thread.
    class TextField final : public Feature
    {
    public:
        // The most characters it takes.
        static constexpr size_t Limit = 32;

        TextField(std::string id, std::string label, std::string help, std::function<std::string()> read,
            std::function<void(std::string)> write);

        std::string ValueText() const override;
        void Set(std::string text);

        // Takes an empty line too, like a search that's cleared.
        bool blank = false;

    private:
        std::function<std::string()> read;
        std::function<void(std::string)> write;
    };
}
