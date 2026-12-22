#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <deque>
#include <format>
#include <mutex>
#include <string>

#include "xt/novus/support.h"
#include "xt/novus/anim.h"
#include "xt/novus/color.h"
#include "xt/novus/icons.h"
#include "xt/novus/notify.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus {
namespace {

struct Toast {
    ToastKind kind;
    std::string message;
    std::vector<ToastField> fields;
    float duration;
    double born = 0.0;
    float slide = 0.f;    // 0 = offscreen right, 1 = docked
    float stackY = -1.f;  // animated vertical position, below 0 until first placed
    bool dying = false;
    uint64_t id = 0;
};

std::mutex g_mutex;
// The menu on screen, from Anchor. g_anchorLeft stays from the last frame it was set, for when the menu closes.
ImVec2 g_anchorMin{};
ImVec2 g_anchorMax{};
int g_anchorFrame = -1;
bool g_anchorLeft = true;

std::deque<Toast> g_toasts;
std::deque<ToastRecord> g_history;
uint64_t g_nextId = 1;
uint64_t g_historyRev = 0;

// Wall clock time so a log row can be matched to real time. Formatted once at post.
std::string StampNow() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    if (localtime_s(&local, &tt) != 0) return {};
    return std::format("{:02}:{:02}:{:02}", local.tm_hour, local.tm_min, local.tm_sec);
}

// Past this the oldest is dropped rather than queued. A toast seen late is just noise.
constexpr size_t kMaxVisible = 5;

// Cards grow to fit their content between these and only wrap past the ceiling, so long ids
// don't split across lines.
constexpr float kWidthRef = 360.f;
constexpr float kMaxWidthRef = 560.f;

float DefaultDuration(ToastKind k) {
    switch (k) {
        case ToastKind::Error: return 10.f;
        case ToastKind::Warning: return 7.f;
        default: return 4.f;
    }
}

ImU32 AccentFor(ToastKind k) {
    const Theme& t = T();
    switch (k) {
        case ToastKind::Success: return t.color.ok;
        case ToastKind::Warning: return t.color.warn;
        case ToastKind::Error: return t.color.danger;
        default: return t.color.accent;
    }
}

// Semibold only when there are field rows under the headline.
TextWeight HeadWeight(const Toast& toast) {
    return toast.fields.empty() ? TextWeight::Regular : TextWeight::Semibold;
}

// The width the content wants with one line per row. The caller clamps it.
float NaturalWidth(const Toast& toast) {
    const Theme& t = T();
    float widest = MeasureText(t.type.body, toast.message.c_str(), nullptr, HeadWeight(toast)).x;
    if (toast.fields.empty()) return widest;

    float labels = 0.f;
    float values = 0.f;
    for (const ToastField& f : toast.fields) {
        labels = std::max(labels, MeasureText(t.type.small, (f.label + ":").c_str()).x);
        values = std::max(values, MeasureText(t.type.small, f.value.c_str()).x);
    }
    return std::max(widest, labels + t.space.sm + values);
}

// The headline and its field rows. Measures and draws in one function, with `dl` null to measure,
// so the card's size and contents can't disagree. Values share a left edge.
float StructuredBody(ImDrawList* dl, const Toast& toast, ImVec2 pos, float wrapW, ImU32 ink,
                     ImU32 mute) {
    const Theme& t = T();
    const TextWeight weight = HeadWeight(toast);

    const float titleH = WrappedTextHeight(toast.message.c_str(), t.type.body, wrapW, 0.f, weight);
    if (dl) WrappedText(dl, toast.message.c_str(), t.type.body, pos, wrapW, ink, weight);
    if (toast.fields.empty()) return titleH;

    float labelW = 0.f;
    for (const ToastField& f : toast.fields)
        labelW = std::max(labelW, MeasureText(t.type.small, (f.label + ":").c_str()).x);
    // Only matters at the width ceiling. It keeps room for the values so they don't run off the card.
    labelW = std::min(labelW, wrapW * 0.55f);

    const float valueX = labelW + t.space.sm;
    const float valueW = std::max(wrapW - valueX, wrapW * 0.3f);
    const float lineH = MeasureText(t.type.small, "Ag").y;

    float y = pos.y + titleH + t.space.xs;
    for (const ToastField& f : toast.fields) {
        const float rowH = std::max(lineH, WrappedTextHeight(f.value.c_str(), t.type.small, valueW));
        if (dl) {
            DrawString(dl, t.type.small, ImVec2(pos.x, y), mute, (f.label + ":").c_str());
            WrappedText(dl, f.value.c_str(), t.type.small, ImVec2(pos.x + valueX, y), valueW, ink);
        }
        y += rowH;
    }
    return y - pos.y;
}

// Severity shows in a tile on the left so the card itself stays neutral.
constexpr float kMedallionRef = 32.f;

}  // namespace

// Keep in step with AccentFor so the tile and the hairline agree.
Tile ToneForKind(ToastKind k) {
    switch (k) {
        case ToastKind::Success: return Tile::Emerald;
        case ToastKind::Warning: return Tile::Amber;
        case ToastKind::Error: return Tile::Rose;
        default: return Tile::Blue;
    }
}

const IconRef& IconForKind(ToastKind k) {
    switch (k) {
        case ToastKind::Success: return icons::Success;
        case ToastKind::Warning: return icons::Warning;
        case ToastKind::Error: return icons::Error;
        default: return icons::Info;
    }
}

namespace {

// The plain post, returning the id it assigned. The fields overload uses the id to find its card,
// since back() may be another thread's toast.
uint64_t PostFlat(ToastKind kind, std::string message, float seconds) {
    // Translated here since a toast is a caller-built string with no later chance. The log keeps
    // the English so whoever debugs it can read it.
    std::string translated = core::I18n::TrCopy(message);

    // Every toast also goes to the log so a screenshot and the log agree.
    switch (kind) {
        case ToastKind::Error: Log::Error(Cat::Ui, "{}", message); break;
        case ToastKind::Warning: Log::Warn(Cat::Ui, "{}", message); break;
        default: Log::Info(Cat::Ui, "{}", message); break;
    }

    std::lock_guard lk(g_mutex);
    Toast t;
    t.kind = kind;
    t.message = translated;
    t.duration = seconds > 0.f ? seconds : DefaultDuration(kind);
    t.born = 0.0;   // stamped on first draw, so an early post isn't expired on arrival
    t.id = g_nextId++;
    const uint64_t id = t.id;

    // The record is kept even if the card gets dropped, since a burst is when people look back.
    g_history.push_back(ToastRecord{kind, std::move(translated), StampNow(), id});
    while (g_history.size() > Notify::kHistoryMax) g_history.pop_front();
    ++g_historyRev;

    g_toasts.push_back(std::move(t));
    while (g_toasts.size() > kMaxVisible) g_toasts.pop_front();
    return id;
}

}  // namespace

void Notify::Post(ToastKind kind, std::string message, std::vector<ToastField> fields,
                  float seconds) {
    // The log line and history get one flat string so they stay greppable and one row tall.
    std::string flat = message;
    for (const ToastField& f : fields) {
        flat += " | ";
        flat += f.label;
        flat += ": ";
        flat += f.value;
    }
    const uint64_t id = PostFlat(kind, std::move(flat), seconds);

    // Found by id, since another thread's toast can land between the post above and this.
    std::lock_guard lk(g_mutex);
    for (Toast& toast : g_toasts) {
        if (toast.id != id) continue;
        toast.message = core::I18n::TrCopy(message);
        toast.fields = std::move(fields);
        break;
    }
}

void Notify::Post(ToastKind kind, std::string message, float seconds) {
    (void)PostFlat(kind, std::move(message), seconds);
}

void Notify::Draw() {
    std::lock_guard lk(g_mutex);
    if (g_toasts.empty()) return;

    const Theme& t = T();
    const double now = ImGui::GetTime();
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;

    const float medallion = Px(kMedallionRef);
    // Card padding either side of the text column, plus the medallion.
    const float chrome = t.space.md * 3.f + medallion;
    const float maxWidth = std::min(Px(kMaxWidthRef), screen.x - t.space.lg * 2.f);
    const float minWidth = std::min(Px(kWidthRef), maxWidth);

    // Beside the menu while it's on screen, on its far side from the edge it's nearer, lined up with its bottom. They
    // slide out from the menu. With no menu, or no room beside it, the bottom corner on the menu's side.
    const bool anchored = g_anchorFrame == ImGui::GetFrameCount();
    if (anchored) g_anchorLeft = (g_anchorMin.x + g_anchorMax.x) * 0.5f < screen.x * 0.5f;
    float y = anchored ? std::min(g_anchorMax.y, screen.y - t.space.lg) : screen.y - t.space.lg;

    for (auto it = g_toasts.rbegin(); it != g_toasts.rend(); ++it) {
        Toast& toast = *it;
        if (toast.born == 0.0) toast.born = now;

        const double age = now - toast.born;
        if (age > toast.duration) toast.dying = true;

        // Animated by hand since a toast has no ImGuiID for Anim to key on.
        const float target = toast.dying ? 0.f : 1.f;
        const float rate = 1.f - std::exp(-dt / t.motion.base);
        toast.slide += (target - toast.slide) * rate;
        if (toast.dying && toast.slide < 0.02f) continue;

        // Sized to its content and docked to one edge, so mixed widths still line up on it.
        const float width = std::clamp(NaturalWidth(toast) + chrome, minWidth, maxWidth);
        const float wrapW = width - chrome;

        const float textH = StructuredBody(nullptr, toast, ImVec2(0.f, 0.f), wrapW, 0, 0);
        const float height = std::max(textH + t.space.md * 2.f, medallion + t.space.sm * 2.f);

        y -= height;

        // Animate the stack position too, or toasts jump down a row when one expires.
        if (toast.stackY < 0.f) {
            toast.stackY = y;
        } else {
            toast.stackY += (y - toast.stackY) * (1.f - std::exp(-dt / t.motion.base));
        }

        // Eased so the toast settles rather than stopping dead.
        const float eased = Ease::OutCubic(toast.slide);
        // Where it rests, and which way it comes in from.
        float rest = 0.f;
        const bool fromLeft = g_anchorLeft;
        if (anchored && g_anchorLeft && g_anchorMax.x + t.space.md + width <= screen.x - t.space.lg)
            rest = g_anchorMax.x + t.space.md;
        else if (anchored && !g_anchorLeft && g_anchorMin.x - t.space.md - width >= t.space.lg)
            rest = g_anchorMin.x - t.space.md - width;
        else
            rest = g_anchorLeft ? t.space.lg : screen.x - t.space.lg - width;
        const float travel = (1.f - eased) * (Px(24.f) + (anchored ? 0.f : width));
        const float x = fromLeft ? rest - travel : rest + travel;

        const ImVec2 min(x, toast.stackY);
        const ImVec2 max(x + width, toast.stackY + height);
        const float alpha = eased;
        const ImU32 accent = AccentFor(toast.kind);

        // Opaque rather than glass, since it sits over the game with nothing known behind it.
        // The hairline takes the severity colour so it still reads at the edge of vision.
        DropShadow(dl, min, max, t.radius.lg, t.elev.modal * alpha);
        GradientRect(dl, min, max, Col::Alpha(t.color.card, alpha),
                     Col::Alpha(t.color.cardAlt, alpha), t.radius.lg);
        dl->AddRect(min, max, Col::Alpha(accent, 0.28f * alpha), t.radius.lg, 0, Px(1.f));
        dl->AddLine(ImVec2(min.x + t.radius.lg, min.y + Px(1.f)),
                    ImVec2(max.x - t.radius.lg, min.y + Px(1.f)), Col::White(0.05f * alpha),
                    Px(1.f));

        const ImVec2 tileMin(min.x + t.space.md, min.y + (height - medallion) * 0.5f);
        // Bare severity marks need more of the tile than the default. The log rows use the same 0.74.
        DrawIconTile(dl, tileMin, tileMin + ImVec2(medallion, medallion), ToneForKind(toast.kind),
                     IconForKind(toast.kind), Px(10.f), 0.f, 0.74f);

        StructuredBody(dl, toast,
                       ImVec2(min.x + t.space.md + medallion + t.space.md,
                              min.y + (height - textH) * 0.5f),
                       wrapW, Col::Alpha(t.color.ink, alpha),
                       Col::Alpha(t.color.inkMute, alpha));

        y -= t.space.sm;
    }

    // Reap faded toasts after drawing so nothing goes while still on screen.
    while (!g_toasts.empty() && g_toasts.front().dying && g_toasts.front().slide < 0.02f) {
        g_toasts.pop_front();
    }
}

void Notify::Anchor(ImVec2 min, ImVec2 max) {
    g_anchorMin = min;
    g_anchorMax = max;
    g_anchorFrame = ImGui::GetFrameCount();
}

void Notify::Clear() {
    std::lock_guard lk(g_mutex);
    g_toasts.clear();
}

size_t Notify::Count() {
    std::lock_guard lk(g_mutex);
    return g_toasts.size();
}

std::vector<ToastRecord> Notify::History() {
    std::lock_guard lk(g_mutex);
    return {g_history.begin(), g_history.end()};
}

std::vector<ToastRecord> Notify::RecentHistory(size_t max) {
    std::lock_guard lk(g_mutex);
    const size_t take = (max == 0 || max > g_history.size()) ? g_history.size() : max;

    std::vector<ToastRecord> out;
    out.reserve(take);
    for (auto it = g_history.rbegin(); it != g_history.rend() && out.size() < take; ++it) {
        out.push_back(*it);
    }
    return out;
}

size_t Notify::HistoryCount() {
    std::lock_guard lk(g_mutex);
    return g_history.size();
}

uint64_t Notify::HistoryRevision() {
    std::lock_guard lk(g_mutex);
    return g_historyRev;
}

void Notify::ClearHistory() {
    std::lock_guard lk(g_mutex);
    g_history.clear();
    ++g_historyRev;
}

}  // namespace xt::novus
