#define IMGUI_DEFINE_MATH_OPERATORS
#include "xt/novus/focus.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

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

        ImGuiID First(bool preferred)
        {
            const Stop* any = nullptr;
            const Stop* body = nullptr;
            for (const Stop& stop : last)
            {
                if (stop.scope != top)
                    continue;
                if (preferred && stop.preferred)
                    return stop.id;
                if (!body && stop.kind >= Kind::Body)
                    body = &stop;
                if (!any)
                    any = &stop;
            }
            return body ? body->id : any ? any->id : 0;
        }

        ImGuiID Move(const Stop& from, Action action)
        {
            const bool vertical = action == Action::Up || action == Action::Down;
            const float sign = action == Action::Down || action == Action::Right ? 1.0f : -1.0f;
            const ImVec2 centre = from.bb.GetCenter();
            const Stop* best = nullptr;
            float bestScore = FLT_MAX;
            for (const Stop& stop : last)
            {
                if (stop.scope != top || stop.id == from.id)
                    continue;
                const ImVec2 at = stop.bb.GetCenter();
                const float ahead = (vertical ? at.y - centre.y : at.x - centre.x) * sign;
                const float overlap = vertical ? std::min(stop.bb.Max.x, from.bb.Max.x) - std::max(stop.bb.Min.x, from.bb.Min.x)
                                               : std::min(stop.bb.Max.y, from.bb.Max.y) - std::max(stop.bb.Min.y, from.bb.Min.y);
                if (ahead <= 0.0f || overlap <= 0.0f)
                    continue;
                const float gap = vertical ? (sign > 0.0f ? stop.bb.Min.y - from.bb.Max.y : from.bb.Min.y - stop.bb.Max.y)
                                           : (sign > 0.0f ? stop.bb.Min.x - from.bb.Max.x : from.bb.Min.x - stop.bb.Max.x);
                const float aside = vertical ? std::fabs(at.x - centre.x) : std::fabs(at.y - centre.y);
                const float score = std::max(gap, 0.0f) + aside * 0.25f;
                if (score < bestScore)
                {
                    bestScore = score;
                    best = &stop;
                }
            }
            if (best)
                return best->id;
            if (!vertical)
                return from.id;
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
    }

    void Begin(const std::vector<input::Press>& actions)
    {
        const ImGuiContext& g = *ImGui::GetCurrentContext();
        // A gap means the menu was shut, and it opens with the ring hidden.
        if (begun != g.FrameCount - 1)
            shown = false;
        begun = g.FrameCount;
        last.swap(now);
        now.clear();
        recording = true;
        pressed = 0;
        step = 0;
        back = false;
        reset = false;
        options = false;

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
                focused = First(true);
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
            focused = First(false);

        for (const input::Press& press : actions)
        {
            const Action action = press.action;
            if (action == Action::Back)
            {
                back = true;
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
                focused = First(false);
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
        now.push_back(Stop{id, bb, window->ClipRect, window, kind, g.BeginPopupStack.Size, preferred});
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
