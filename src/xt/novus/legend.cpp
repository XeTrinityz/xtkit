#include "xt/novus/legend.h"

#include <algorithm>
#include <utility>

#include <imgui.h>

#include "xt/input/wndproc.h"
#include "xt/novus/anim.h"
#include "xt/novus/focus.h"
#include "xt/novus/theme.h"

namespace xt::novus::legend
{
    namespace
    {
        using prompts::Hint;
        using prompts::Prompt;

        // How long the last control's hints stay once the pointer is off it, so the gap between two rows doesn't show.
        constexpr double Hold = 0.15;

        std::vector<Prompt> said;
        // What was said last, for as long as it holds.
        std::vector<Prompt> held;
        std::vector<Prompt> shown;
        double saidAt = -1.0;
        bool visible = false;

        std::vector<Prompt> Rest()
        {
            const bool wheel = input::CursorKeyName() == "MOUSE3";
            return {{Hint::Open, "Menu"}, {wheel ? Hint::MiddleClick : Hint::Cursor, "Look around"}};
        }

        // The same buttons, whatever the words. Those only swap their words in place.
        bool SameKind(const std::vector<Prompt>& a, const std::vector<Prompt>& b)
        {
            return std::ranges::equal(a, b, {}, &Prompt::hint, &Prompt::hint);
        }
    }

    void Say(std::vector<Prompt> hints)
    {
        said = std::move(hints);
    }

    void Draw(ImDrawList* dl, float right, float cy, float room)
    {
        static const std::vector<Prompt> keys = {{Hint::Move, "Move"}, {Hint::Select, "Select"}, {Hint::Tabs, "Tabs"},
            {Hint::Reset, "Reset"}, {Hint::Options, "Options"}};
        const double now = ImGui::GetTime();
        std::vector<Prompt> next = std::exchange(said, {});
        if (focus::Shown())
            next = keys;
        else if (!next.empty())
        {
            held = next;
            saidAt = now;
        }
        // A drag stays the slider's wherever the pointer goes.
        else if (now - saidAt < Hold || ImGui::IsMouseDown(ImGuiMouseButton_Left))
            next = held;
        if (next.empty())
            next = Rest();

        const bool same = SameKind(shown, next);
        const float shownT = Anim::Ramp(ImGui::GetID("##legend"), same ? 1.0f : 0.0f, T().motion.fast);
        if (same || shownT <= 0.0f)
            shown = std::move(next);

        const float height = Px(18.0f);
        const float labelSize = T().type.micro;
        visible = prompts::RowWidth(shown, height, labelSize) <= room;
        if (visible)
            prompts::DrawRow(dl, shown, ImVec2(right, cy), height, labelSize, true, 0.6f * shownT);
    }

    const std::vector<Prompt>& Shown()
    {
        static const std::vector<Prompt> none;
        return visible ? shown : none;
    }
}
