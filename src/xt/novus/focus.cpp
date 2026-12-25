#define IMGUI_DEFINE_MATH_OPERATORS
#include "xt/novus/focus.h"

#include <algorithm>
#include <cfloat>
#include <climits>
#include <cmath>
#include <utility>

#include <imgui_internal.h>

#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus::focus
{
    namespace
    {
        using input::Action;

        struct Stop
        {
            ImGuiID id = 0;
            ImRect bb;
            ImRect clip;
            // What the panel it's in has room for, wherever that one is scrolled to itself.
            ImRect view;
            ImGuiWindow* window = nullptr;
            Kind kind = Kind::Body;
            // How many popups deep it was drawn. Only the deepest takes the keys.
            int scope = 0;
            bool preferred = false;
        };

        // Keys move between last frame's stops, since this frame's haven't been drawn yet.
        std::vector<Stop> last;
        std::vector<Stop> now;
        bool recording = false;
        int begun = -1;
        ImGuiID focused = 0;
        bool shown = false;
        ImGuiID pressed = 0;
        int step = 0;
        bool back = false;
        bool reset = false;
        bool options = false;
        bool hotkey = false;
        int top = 0;
        // What had the focus under each open popup, given back when it shuts.
        std::vector<ImGuiID> saved;
        ImGuiID scrolledTo = 0;
        ImGuiID ringId = 0;
        ImVec2 ringMin;
        ImVec2 ringMax;
        ImVec2 offMin;
        ImVec2 offMax;

        float Motion(float seconds)
        {
            static const auto motion = dynamic_cast<const xt::Toggle*>(catalog::Find("settings.menu.motion"));
            return motion && !motion->On() ? 0.0f : seconds;
        }

        const Stop* Find(ImGuiID id)
        {
            for (const Stop& stop : last)
                if (stop.id == id && stop.scope == top)
                    return &stop;
            return nullptr;
        }

        ImGuiID First()
        {
            const Stop* any = nullptr;
            const Stop* body = nullptr;
            for (const Stop& stop : last)
            {
                if (stop.scope != top)
                    continue;
                if (stop.preferred)
                    return stop.id;
                if (!body && stop.kind >= Kind::Body)
                    body = &stop;
                if (!any)
                    any = &stop;
            }
            return body ? body->id : any ? any->id : 0;
        }

        // What's picked in the list this window holds, or null when it holds none.
        const Stop* PickedIn(const ImGuiWindow* window)
        {
            for (const Stop& stop : last)
                if (stop.scope == top && stop.window == window && stop.preferred)
                    return &stop;
            return nullptr;
        }

        // Whether two stops are in panels next to each other, like a list and its pane, with neither inside the other.
        bool Beside(const Stop& a, const Stop& b)
        {
            return !ImGui::IsWindowChildOf(a.window, b.window, false) && !ImGui::IsWindowChildOf(b.window, a.window, false);
        }

        // One that's scrolled out of its panel can only be reached from inside it, or the keys would jump there from the
        // tabs or the pane.
        bool Reachable(const Stop& from, const Stop& stop)
        {
            return stop.scope == top && stop.id != from.id &&
                   (stop.view.Overlaps(stop.bb) || ImGui::IsWindowChildOf(from.window, stop.window, false));
        }

        // What's level with this stop goes first, then the nearest on that side in a panel beside its own, since a short
        // list has nothing level with the buttons at the bottom of its pane. The rail comes after the page.
        ImGuiID Across(const Stop& from, float sign)
        {
            const ImVec2 centre = from.bb.GetCenter();
            const bool listed = PickedIn(from.window) != nullptr;
            const Stop* best = nullptr;
            auto bestScore = std::pair(INT_MAX, FLT_MAX);
            for (const Stop& stop : last)
            {
                if (!Reachable(from, stop))
                    continue;
                const bool beside = Beside(from, stop);
                const ImVec2 at = stop.bb.GetCenter();
                const float gap = sign > 0.0f ? stop.bb.Min.x - from.bb.Max.x : from.bb.Min.x - stop.bb.Max.x;
                const bool level = (at.x - centre.x) * sign > 0.0f && stop.bb.Min.y < from.bb.Max.y && stop.bb.Max.y > from.bb.Min.y;
                if (!level && (!beside || gap < 0.0f))
                    continue;
                // Left and Right step a value and never leave it, so from a list it's the last place to go.
                const int rank = listed && beside && stop.kind == Kind::Value ? 3 : stop.kind == Kind::Rail ? 2 : level ? 0 : 1;
                const auto score = std::pair(rank, std::max(gap, 0.0f) + std::fabs(at.y - centre.y) * (level ? 0.25f : 1.0f));
                if (score < bestScore)
                {
                    bestScore = score;
                    best = &stop;
                }
            }
            if (!best)
                return from.id;
            const Stop* picked = best->window != from.window ? PickedIn(best->window) : nullptr;
            return picked ? picked->id : best->id;
        }

        ImGuiID Along(const Stop& from, float sign)
        {
            const ImVec2 centre = from.bb.GetCenter();
            const Stop* best = nullptr;
            float bestScore = FLT_MAX;
            for (const Stop& stop : last)
            {
                if (!Reachable(from, stop))
                    continue;
                const ImVec2 at = stop.bb.GetCenter();
                if ((at.y - centre.y) * sign <= 0.0f || stop.bb.Min.x >= from.bb.Max.x || stop.bb.Max.x <= from.bb.Min.x)
                    continue;
                const float gap = sign > 0.0f ? stop.bb.Min.y - from.bb.Max.y : from.bb.Min.y - stop.bb.Max.y;
                const float score = std::max(gap, 0.0f) + std::fabs(at.x - centre.x) * 0.25f;
                if (score < bestScore)
                {
                    bestScore = score;
                    best = &stop;
                }
            }
            if (best)
                return best->id;
            // Nothing straight ahead, so the next stop drawn. That crosses to the other column of cards.
            const auto at = static_cast<size_t>(&from - last.data());
            if (sign > 0.0f)
            {
                for (size_t i = at + 1; i < last.size(); ++i)
                    if (last[i].scope == top)
                        return last[i].id;
            }
            else
            {
                for (size_t i = at; i-- > 0;)
                    if (last[i].scope == top)
                        return last[i].id;
            }
            return from.id;
        }

        ImGuiID Move(const Stop& from, Action action)
        {
            const float sign = action == Action::Down || action == Action::Right ? 1.0f : -1.0f;
            return action == Action::Left || action == Action::Right ? Across(from, sign) : Along(from, sign);
        }
    }

    void Begin(const std::vector<input::Press>& actions)
    {
        const ImGuiContext& g = *ImGui::GetCurrentContext();
        // A gap means the menu was shut, and it opens with the ring hidden. The windows it had may be gone too.
        if (begun != g.FrameCount - 1)
        {
            shown = false;
            now.clear();
        }
        begun = g.FrameCount;
        last.swap(now);
        now.clear();
        recording = true;
        pressed = 0;
        step = 0;
        back = false;
        reset = false;
        options = false;
        hotkey = false;

        bool clicked = false;
        for (const bool click : g.IO.MouseClicked)
            clicked = clicked || click;
        if (clicked || g.IO.MouseDelta.x != 0.0f || g.IO.MouseDelta.y != 0.0f)
            shown = false;

        int deepest = 0;
        for (const Stop& stop : last)
            deepest = std::max(deepest, stop.scope);
        if (deepest > top)
        {
            saved.resize(static_cast<size_t>(deepest), focused);
            top = deepest;
            if (!Find(focused))
                focused = First();
        }
        else if (deepest < top)
        {
            top = deepest;
            if (static_cast<size_t>(top) < saved.size())
                focused = saved[static_cast<size_t>(top)];
            saved.resize(static_cast<size_t>(top));
        }
        // The row it was on went away, like on another tab.
        if (shown && !Find(focused))
            focused = First();

        for (const input::Press& press : actions)
        {
            const Action action = press.action;
            if (action == Action::Back)
            {
                back = true;
                continue;
            }
            if (action == Action::Hotkey)
            {
                hotkey = true;
                continue;
            }
            if (action == Action::Reset || action == Action::Options)
            {
                if (shown && Find(focused))
                    (action == Action::Reset ? reset : options) = true;
                continue;
            }
            const bool vertical = action == Action::Up || action == Action::Down;
            const bool across = action == Action::Left || action == Action::Right;
            if (!vertical && !across && action != Action::Select)
                continue;
            const Stop* from = Find(focused);
            // Enter presses what was last clicked or moved to. A first arrow only brings the ring up.
            if (action == Action::Select && from)
                pressed = focused;
            else if (!from)
                focused = First();
            else if (shown && across && from->kind == Kind::Value)
                step += action == Action::Right ? 1 : -1;
            else if (shown)
                focused = Move(*from, action);
            shown = true;
        }
    }

    bool Item(ImGuiID id, ImVec2 min, ImVec2 max, Kind kind, bool preferred)
    {
        if (!recording)
            return false;
        const ImGuiContext& g = *ImGui::GetCurrentContext();
        ImGuiWindow* window = g.CurrentWindow;
        const ImRect bb(min, max);
        now.push_back(Stop{id, bb, window->ClipRect, window->InnerRect, window, kind, g.BeginPopupStack.Size, preferred});
        // A click moves the focus quietly, so the keys carry on from there.
        const ImVec2 click = g.IO.MouseClickedPos[0];
        if (g.IO.MouseClicked[0] && g.HoveredWindow == window && bb.Contains(click) && window->ClipRect.Contains(click))
            focused = id;
        return shown && focused == id;
    }

    bool Pressed(ImGuiID id)
    {
        return id && id == pressed;
    }

    bool ResetPressed()
    {
        return reset;
    }

    bool OptionsPressed()
    {
        return options;
    }

    bool HotkeyPressed()
    {
        return hotkey;
    }

    bool Shown()
    {
        return shown;
    }

    int Step()
    {
        const int taken = step;
        step = 0;
        return taken;
    }

    bool TakeBack()
    {
        if (!back || ImGui::GetCurrentContext()->BeginPopupStack.Size != top)
            return false;
        back = false;
        return true;
    }

    void Draw()
    {
        ImGuiContext& g = *ImGui::GetCurrentContext();
        recording = false;
        if (back)
        {
            back = false;
            // A list or menu shuts first. A dialog answers Back with its own Cancel.
            const ImGuiWindow* popup = g.OpenPopupStack.empty() ? nullptr : g.OpenPopupStack.back().Window;
            if (popup && !(popup->Flags & ImGuiWindowFlags_Modal))
                ImGui::ClosePopupToLevel(g.OpenPopupStack.Size - 1, true);
            else if (g.IO.WantTextInput)
                ImGui::ClearActiveID();
            else
                shown = false;
        }

        const Stop* at = nullptr;
        for (const Stop& stop : now)
            if (stop.id == focused)
                at = &stop;
        if (!shown || !at)
        {
            scrolledTo = 0;
            ringId = 0;
            return;
        }
        if (scrolledTo != focused)
        {
            ImGui::ScrollToRectEx(at->window, at->bb);
            scrolledTo = focused;
        }

        // The ring eases from where it was by an offset that dies away, so it still sits on a row that scrolls.
        if (ringId != focused)
        {
            offMin = ringId ? ringMin - at->bb.Min : ImVec2();
            offMax = ringId ? ringMax - at->bb.Max : ImVec2();
            ringId = focused;
        }
        const float time = Motion(T().motion.fast);
        const float keep = time > 0.0f ? std::exp(-g.IO.DeltaTime / time) : 0.0f;
        offMin *= keep;
        offMax *= keep;
        ringMin = at->bb.Min + offMin;
        ringMax = at->bb.Max + offMax;

        const ImVec2 glow(Px(4.0f), Px(4.0f));
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        dl->PushClipRect(at->clip.Min - glow, at->clip.Max + glow);
        FocusRing(dl, ringMin, ringMax, T().radius.md, Px(2.0f));
        dl->PopClipRect();
    }
}
