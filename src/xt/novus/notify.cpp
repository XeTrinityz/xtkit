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
#include <vector>

#include "xt/novus/support.h"
#include "xt/novus/anim.h"
#include "xt/novus/color.h"
#include "xt/novus/icons.h"
#include "xt/novus/notify.h"
#include "xt/novus/pad.h"
#include "xt/novus/theme.h"
#include "xt/novus/widgets/widgets.h"

namespace xt::novus {
namespace {

struct Posted {
    ToastKind kind;
    std::string title;
    std::string text;
    std::chrono::steady_clock::time_point at = std::chrono::steady_clock::now();
};

struct Toast {
    Posted post;
    ImGuiID id = 0;
    int times = 1;         // how often the same result came while it was up
    float left = 0.f;      // seconds it still stays
    double again = -1.0;   // when a later result landed on it
    bool leaving = false;

    // Laid out every frame. `slot` is how far down the stack it belongs, and `min` and `max` are
    // where it is on the way there.
    float headWrap = 0.f;
    float textWrap = 0.f;
    float headHeight = 0.f;
    float wordsHeight = 0.f;
    float height = 0.f;
    float width = 0.f;
    float slot = 0.f;
    float shown = 0.f;
    float hover = 0.f;
    ImVec2 min{};
    ImVec2 max{};
};

std::mutex g_mutex;
std::vector<Posted> g_posted;    // waiting for the next frame
std::vector<Toast> g_toasts;     // newest first
std::deque<ToastRecord> g_history;
uint64_t g_nextId = 1;
uint64_t g_historyRev = 0;

// The menu on screen, from Anchor, and which corner takes over once the window closes. A pad's
// sheet has its side in the settings.
ImVec2 g_anchorMin{};
ImVec2 g_anchorMax{};
int g_anchorFrame = -1;
bool g_leftCorner = false;

// The pointer is on a toast, which holds them all.
bool g_held = false;

// Past this the oldest leaves early. A toast seen late is just noise.
constexpr int kMaxVisible = 5;

// Posts wait for a frame, and a game can go a long time without one.
constexpr size_t kMaxWaiting = 64;

// Two results of one row this close together are one job with two things to say, so both stay. By
// when they were posted, since the job can hold up the frame that draws them.
constexpr std::chrono::milliseconds kSameMoment{120};

// As long as a pressed row pulses.
constexpr float kPulse = 0.7f;

// Wall clock time so a log row can be matched to real time. Formatted once at post.
std::string StampNow() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    if (localtime_s(&local, &tt) != 0) return {};
    return std::format("{:02}:{:02}:{:02}", local.tm_hour, local.tm_min, local.tm_sec);
}

// Time to notice it and read it, and more when something went wrong.
float Stay(const Posted& post) {
    const auto letters = static_cast<float>(post.title.size() + post.text.size());
    const float read = std::clamp(2.5f + letters * 0.06f, 3.f, 8.f);
    switch (post.kind) {
        case ToastKind::Error: return read * 2.f;
        case ToastKind::Warning: return read * 1.5f;
        default: return read;
    }
}

// The sizes of the layout in use, in screen pixels. A toast is built like that layout's rows, with
// the count of its card headings. The tile is a card heading's, or the page list's on a pad.
struct Sizes {
    float unit;   // one reference pixel
    float head;
    float headLine;   // line heights, as a multiple of the size
    float text;
    float textLine;
    float lineGap;
    float tile;
    float tileRadius;
    float tileGap;
    ImVec2 pad;
    float end;    // right of the words
    float chip;
    float chipGap;
    ImVec2 chipPad;
    float chipRadius;
    float chipEdge;
    float least;  // card widths
    float most;
    float margin;
    float menuGap;
    float stackGap;
};

Sizes SizesFor(bool desk) {
    const Theme& t = T();
    if (desk) {
        return {.unit = Px(1.f),
                .head = t.type.h2,
                .headLine = 1.32f,
                .text = t.type.small,
                .textLine = 1.375f,
                .lineGap = Px(2.f),
                .tile = Px(32.f),
                .tileRadius = Px(10.f),
                .tileGap = t.space.md,
                .pad = ImVec2(t.space.md, Px(10.f)),
                .end = t.space.lg,
                .chip = t.type.micro,
                .chipGap = t.space.sm,
                .chipPad = ImVec2(t.space.sm, Px(2.f)),
                .chipRadius = t.radius.sm * 0.75f,
                .chipEdge = 0.28f,
                .least = Px(220.f),
                .most = Px(360.f),
                .margin = t.space.lg,
                .menuGap = t.space.md,
                .stackGap = t.space.sm};
    }
    const float u = pad::Scale();
    return {.unit = u,
            .head = pad::LabelSize * u,
            .headLine = 1.2f,
            .text = pad::HelpSize * u,
            .textLine = 1.25f,
            .lineGap = 1.f * u,
            .tile = 44.f * u,
            .tileRadius = 12.f * u,
            .tileGap = 14.f * u,
            .pad = ImVec2(14.f * u, 12.f * u),
            .end = 18.f * u,
            .chip = 14.f * u,
            .chipGap = 8.f * u,
            .chipPad = ImVec2(6.f * u, 4.f * u),
            .chipRadius = 8.f * u,
            .chipEdge = 0.f,
            .least = 280.f * u,
            .most = 460.f * u,
            .margin = pad::Margin * u,
            .menuGap = 16.f * u,
            .stackGap = 10.f * u};
}

// Where the stack goes. Cards line up on `x` with their left edge at an `align` of 0 and their
// right edge at 1, and the newest is at `y`.
struct Place {
    float x;
    float align;
    float y;
    float room;              // the widest a card can be there
    bool overMenu = false;
};

Place PlaceFor(const Sizes& s, ImVec2 screen, bool desk) {
    const float room = screen.x - s.margin * 2.f;
    if (g_anchorFrame != ImGui::GetFrameCount()) {
        if (desk ? g_leftCorner : !pad::OnRight()) return {s.margin, 0.f, s.margin, room};
        return {screen.x - s.margin, 1.f, s.margin, room};
    }

    const float right = g_anchorMax.x + s.menuGap;
    const float left = g_anchorMin.x - s.menuGap;
    const float rightRoom = screen.x - s.margin - right;
    const float leftRoom = left - s.margin;
    if (std::max(rightRoom, leftRoom) < s.least) {
        // Over the middle of the title bar, where nothing takes a click.
        return {(g_anchorMin.x + g_anchorMax.x) * 0.5f, 0.5f, g_anchorMin.y, room, true};
    }
    const Place place = rightRoom >= s.least ? Place{right, 0.f, g_anchorMin.y, rightRoom}
                                             : Place{left, 1.f, g_anchorMin.y, leftRoom};
    // The nearest corner, so they don't cross the screen when the window closes.
    if (desk) g_leftCorner = place.x < screen.x * 0.5f;
    return place;
}

// The narrowest width that still takes as few lines, so a last word never sits on its own.
float BalancedWidth(const std::string& text, float size, float most, TextWeight weight) {
    const float whole = MeasureText(size, text.c_str(), nullptr, weight).x;
    if (whole + 1.f <= most) return std::ceil(whole) + 1.f;

    const float height = WrappedTextHeight(text.c_str(), size, most, 0.f, weight);
    float low = most * 0.5f;
    float high = most;
    for (int i = 0; i < 6; ++i) {
        const float mid = (low + high) * 0.5f;
        (WrappedTextHeight(text.c_str(), size, mid, 0.f, weight) > height ? low : high) = mid;
    }
    return std::ceil(high);
}

// With no title the text takes its place.
const std::string& HeadOf(const Posted& post) {
    return post.title.empty() ? post.text : post.title;
}

std::string TimesText(int times) { return std::format("\xC3\x97{}", times); }

ImVec2 ChipSize(int times, const Sizes& s) {
    const std::string text = TimesText(times);
    const float width = MeasureText(s.chip, text.c_str(), nullptr, TextWeight::Semibold).x;
    return ImVec2(width, s.chip) + s.chipPad * 2.f;
}

// Lays the card out for the most width it can take.
void Measure(Toast& toast, const Sizes& s, float most) {
    const float chrome = s.pad.x + s.tile + s.tileGap + s.end;
    const float column = most - chrome;
    const float chip = toast.times > 1 ? s.chipGap + ChipSize(toast.times, s).x : 0.f;
    // Room for a count before there is one, so the name doesn't wrap again when it comes.
    const float spare = s.chipGap + ChipSize(std::max(toast.times, 10), s).x;

    const std::string& head = HeadOf(toast.post);
    toast.headWrap = BalancedWidth(head, s.head, column - spare, TextWeight::Medium);
    toast.headHeight =
        WrappedTextHeight(head.c_str(), s.head, toast.headWrap, s.headLine, TextWeight::Medium);
    toast.wordsHeight = toast.headHeight;
    toast.textWrap = 0.f;
    if (!toast.post.title.empty() && !toast.post.text.empty()) {
        toast.textWrap = BalancedWidth(toast.post.text, s.text, column, TextWeight::Regular);
        toast.wordsHeight += s.lineGap + WrappedTextHeight(toast.post.text.c_str(), s.text,
                                                           toast.textWrap, s.textLine);
    }
    toast.width = chrome + std::max(toast.headWrap + chip, toast.textWrap);
    toast.height = std::round(std::max(toast.wordsHeight, s.tile) + s.pad.y * 2.f);
}

void FadeSince(ImDrawList* dl, int firstVertex, float alpha) {
    for (int i = firstVertex; i < dl->VtxBuffer.Size; ++i) {
        ImU32& col = dl->VtxBuffer[i].col;
        col = Col::Alpha(col, alpha);
    }
}

// Each line sits in the middle of its height, so a block has as much room over it as under. The
// half pixel makes the draw round, which cuts the fraction off.
void Words(ImDrawList* dl, const std::string& text, float size, float line, ImVec2 at, float wrap,
           ImU32 col, TextWeight weight) {
    at.y += size * (line - 1.f) * 0.5f + 0.5f;
    WrappedText(dl, text.c_str(), size, at, wrap, col, weight, line);
}

void DrawCard(ImDrawList* dl, const Toast& toast, const Sizes& s, bool overMenu, double now) {
    const Theme& t = T();
    const Tile tone = ToneForKind(toast.post.kind);
    const ThemeTile& hue = Tone(tone);
    const ImVec2 min = toast.min;
    const ImVec2 max = toast.max;
    const float radius = 12.f * s.unit;
    const float middle = (min.y + max.y) * 0.5f;
    const float hover = toast.hover;
    const int firstVertex = dl->VtxBuffer.Size;

    // The menu's own ground, opaque since the game behind it can be anything. Its shadow only falls
    // on the menu, since the window has none over the game either.
    if (overMenu) {
        dl->PushClipRect(g_anchorMin, g_anchorMax, true);
        DropShadow(dl, min, max, radius, t.elev.modal);
        dl->PopClipRect();
    }
    GradientRect(dl, min, max,
                 Col::Opaque(Col::Lighten(t.color.surface, 0.045f + 0.03f * hover)),
                 Col::Opaque(Col::Lighten(t.color.surfaceAlt, 0.012f + 0.03f * hover)), radius);
    {
        // The edge takes the status colour on the tile's side.
        const int first = dl->VtxBuffer.Size;
        const ImU32 near = Col::Alpha(hue.from, 0.45f + 0.25f * hover);
        dl->AddRect(min, max, near, radius, 0, 1.f);
        GradientPaint(dl, first, min, ImVec2(min.x + (max.x - min.x) * 0.6f, min.y), near,
                      Col::Mix(t.color.stroke, Col::White(0.18f), hover));
    }
    dl->AddLine(ImVec2(min.x + radius, min.y + 1.f), ImVec2(max.x - radius, min.y + 1.f),
                Col::White(0.05f), 1.f);

    // The words can be wider than a card that's still growing.
    dl->PushClipRect(min, max, true);

    const ImVec2 tileMin(min.x + s.pad.x, std::round(middle - s.tile * 0.5f));
    const ImVec2 tileMax = tileMin + ImVec2(s.tile, s.tile);
    {
        const int first = dl->VtxBuffer.Size;
        // A bare mark has to be larger than the tile's default to hold the same weight.
        DrawIconTile(dl, tileMin, tileMax, tone, IconForKind(toast.post.kind), s.tileRadius, 0.f,
                     0.74f);
        if (hover > 0.f) FadeSince(dl, first, 1.f - hover);
    }
    if (hover > 0.f) {
        dl->AddRectFilled(tileMin, tileMax, Col::White(0.08f * hover), s.tileRadius);
        dl->AddRect(tileMin, tileMax, Col::Alpha(t.color.stroke, hover), s.tileRadius, 0, 1.f);
        DrawIconRef(dl, icons::Close, (tileMin + tileMax) * 0.5f, s.tile * 0.62f,
                    Col::Alpha(t.color.ink, hover), 1.15f);
    }

    const float x = tileMax.x + s.tileGap;
    const float y = std::round(middle - toast.wordsHeight * 0.5f);
    Words(dl, HeadOf(toast.post), s.head, s.headLine, ImVec2(x, y), toast.headWrap, t.color.ink,
          TextWeight::Medium);
    if (toast.textWrap > 0.f) {
        Words(dl, toast.post.text, s.text, s.textLine, ImVec2(x, y + toast.headHeight + s.lineGap),
              toast.textWrap, t.color.inkMute, TextWeight::Regular);
    }
    if (toast.times > 1) {
        const ImVec2 size = ChipSize(toast.times, s);
        // Capitals sit a little under the middle of their line.
        const ImVec2 at(std::round(x + toast.headWrap + s.chipGap),
                        std::round(y + s.head * (s.headLine * 0.5f + 0.03f) - size.y * 0.5f));
        dl->AddRectFilled(at, at + size, hue.soft, s.chipRadius);
        if (s.chipEdge > 0.f)
            dl->AddRect(at, at + size, Col::Alpha(hue.from, s.chipEdge), s.chipRadius, 0, 1.f);
        const float words = TextTopForCentre(s.chip, at.y + size.y * 0.5f, TextWeight::Semibold);
        DrawString(dl, s.chip, ImVec2(at.x + s.chipPad.x, words), hue.text,
                   TimesText(toast.times).c_str(), nullptr, TextWeight::Semibold);
    }
    dl->PopClipRect();

    // A later result on the same card pulses, the way a pressed row does.
    const auto since = static_cast<float>(now - toast.again);
    if (toast.again >= 0.0 && since < kPulse) {
        const float k = 1.f - Ease::OutCubic(since / kPulse);
        dl->AddRectFilled(min, max, Col::White(0.16f * k), radius);
        dl->AddRect(min, max, Col::Alpha(hue.from, 0.9f * k), radius, 0, 1.f + 0.6f * s.unit);
    }

    if (toast.shown < 1.f) FadeSince(dl, firstVertex, toast.shown);
}

// The toast a new result goes on, or null when it gets its own.
Toast* CardFor(const Posted& post) {
    Toast* last = nullptr;
    for (Toast& toast : g_toasts) {
        if (toast.leaving || toast.post.title != post.title) continue;
        if (toast.post.kind == post.kind && toast.post.text == post.text) return &toast;
        if (!post.title.empty() && post.at - toast.post.at > kSameMoment) last = &toast;
    }
    return last;
}

void Take(Posted post, double now) {
    if (Toast* toast = CardFor(post)) {
        const bool same = toast->post.kind == post.kind && toast->post.text == post.text;
        toast->times = same ? toast->times + 1 : 1;
        toast->post = std::move(post);
        toast->left = Stay(toast->post);
        toast->again = now;
        return;
    }
    static unsigned made = 0;
    Toast toast;
    toast.post = std::move(post);
    toast.id = SubId(ImHashStr("##toast"), ++made);
    toast.left = Stay(toast.post);
    g_toasts.insert(g_toasts.begin(), std::move(toast));
}

// A window with nothing in it under the cards, in front of the menu's, so a click on a toast never
// reaches what it covers, and neither does a second one while it fades. Gives the toast under the
// pointer, and a click sends that one away.
Toast* Pointed() {
    ImRect all(g_toasts.front().min, g_toasts.front().max);
    for (const Toast& toast : g_toasts) all.Add(ImRect(toast.min, toast.max));

    Toast* pointed = nullptr;
    ImGui::SetNextWindowPos(all.Min);
    ImGui::SetNextWindowSize(all.GetSize());
    ImGui::Begin("##toasts", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    for (Toast& toast : g_toasts) {
        ImGui::SetCursorScreenPos(toast.min);
        ImGui::PushID(static_cast<int>(toast.id));
        const bool clicked = ImGui::InvisibleButton("##card", toast.max - toast.min);
        if (!toast.leaving && ImGui::IsItemHovered()) pointed = &toast;
        if (clicked) toast.leaving = true;
        ImGui::PopID();
    }
    ImGui::End();
    return pointed;
}

}  // namespace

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

void Notify::Post(ToastKind kind, std::string title, std::string text) {
    const auto flat = [&] { return title.empty() ? text : title + ": " + text; };
    // Every toast also goes to the log so a screenshot and the log agree.
    switch (kind) {
        case ToastKind::Error: Log::Error(Cat::Ui, "{}", flat()); break;
        case ToastKind::Warning: Log::Warn(Cat::Ui, "{}", flat()); break;
        default: Log::Info(Cat::Ui, "{}", flat()); break;
    }

    // Translated here since a toast is a caller-built string with no later chance. The log keeps
    // the English so whoever debugs it can read it.
    title = core::I18n::TrCopy(title);
    text = core::I18n::TrCopy(text);

    std::lock_guard lk(g_mutex);
    // The record is kept even if the card gets dropped, since a burst is when people look back.
    g_history.push_back(ToastRecord{kind, flat(), StampNow(), g_nextId++});
    while (g_history.size() > Notify::kHistoryMax) g_history.pop_front();
    ++g_historyRev;

    g_posted.push_back({kind, std::move(title), std::move(text)});
    if (g_posted.size() > kMaxWaiting) g_posted.erase(g_posted.begin());
}

void Notify::Draw(bool desk) {
    std::lock_guard lk(g_mutex);
    const Theme& t = T();
    const ImGuiIO& io = ImGui::GetIO();
    const double now = ImGui::GetTime();

    // The first one comes up in its place. Only what's already on screen glides.
    const float glide = g_toasts.empty() ? 0.f : t.motion.base;
    for (Posted& post : g_posted) Take(std::move(post), now);
    g_posted.clear();
    if (g_toasts.empty()) return;

    const Sizes s = SizesFor(desk);
    const Place place = PlaceFor(s, io.DisplaySize, desk);

    // They all take the widest one's width, so the stack has straight sides. The newest that fit
    // stay and the rest leave early. Over the menu that's only one, so the page stays clear.
    float width = s.least;
    float total = 0.f;
    int spots = place.overMenu ? 1 : kMaxVisible;
    for (Toast& toast : g_toasts) {
        // The pointer on any of them holds them all, so nothing moves under it.
        if (!g_held) toast.left -= std::min(io.DeltaTime, 0.1f);
        if (toast.left <= 0.f) toast.leaving = true;
        if (toast.leaving) continue;
        Measure(toast, s, std::min(s.most, place.room));
        const float bottom = (total > 0.f ? total + s.stackGap : 0.f) + toast.height;
        if (total > 0.f && bottom > io.DisplaySize.y - s.margin * 2.f) spots = 0;
        if (spots == 0) {
            toast.leaving = true;
            continue;
        }
        --spots;
        width = std::max(width, toast.width);
        total = bottom;
    }

    // The stack moves as one, so it keeps its shape on the way to a corner. It sits higher than the
    // menu's top when the menu is too low for all of it.
    const ImGuiID stack = ImHashStr("##toaststack");
    const float lowest = std::max(s.margin, io.DisplaySize.y - s.margin - total);
    const float x = Anim::To(SubId(stack, 1), place.x, glide);
    const float align = Anim::To(SubId(stack, 2), place.align, glide);
    const float y = Anim::To(SubId(stack, 3), std::clamp(place.y, s.margin, lowest), glide);
    // They come in from the menu's side, or from the edge of the screen they sit at.
    const float slide = 16.f * s.unit;
    const ImVec2 from = place.overMenu ? ImVec2(0.f, -slide)
                                       : ImVec2(place.align > 0.f ? slide : -slide, 0.f);

    float slot = 0.f;
    for (Toast& toast : g_toasts) {
        if (!toast.leaving) {
            toast.slot = slot;
            toast.width = std::round(width);
            slot += toast.height + s.stackGap;
        }
        toast.shown = toast.leaving
                          ? Anim::To(SubId(toast.id, 1), 0.f, t.motion.fast)
                          : Ease::OutCubic(Anim::To(SubId(toast.id, 1), 1.f, t.motion.base));
        const float wide = Anim::ToSnapFirst(SubId(toast.id, 2), toast.width, t.motion.fast);
        const float down = Anim::ToSnapFirst(SubId(toast.id, 3), toast.slot, t.motion.fast);
        const ImVec2 off = from * (1.f - toast.shown);
        toast.min = ImVec2(std::round(x - align * wide + off.x), std::round(y + down + off.y));
        toast.max = toast.min + ImVec2(std::round(wide), toast.height);
    }
    std::erase_if(g_toasts, [](const Toast& each) { return each.leaving && each.shown < 0.02f; });

    // There's no position while the pointer is off, and in the pad layout it's a stale one. A
    // dialog takes every click, so over one they'd only be in the way of its buttons.
    const Toast* pointed = desk && !g_toasts.empty() && ImGui::IsMousePosValid() &&
                                   !ImGui::GetTopMostPopupModal()
                               ? Pointed()
                               : nullptr;
    // A pointer that was resting where one comes up isn't there to hold it, so that takes a move.
    if (!g_held && io.MouseDelta.x == 0.f && io.MouseDelta.y == 0.f) pointed = nullptr;
    g_held = pointed != nullptr;

    // Leaving ones first, then newest to oldest. A settled card is opaque, so it hides the one that
    // fades where it's going to or coming from.
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    for (const bool leaving : {true, false}) {
        for (Toast& toast : g_toasts) {
            if (toast.leaving != leaving) continue;
            if (!leaving)
                toast.hover =
                    Anim::To(SubId(toast.id, 4), &toast == pointed ? 1.f : 0.f, t.motion.fast);
            DrawCard(dl, toast, s, place.overMenu, now);
        }
    }
}

void Notify::Anchor(ImVec2 min, ImVec2 max) {
    g_anchorMin = min;
    g_anchorMax = max;
    g_anchorFrame = ImGui::GetFrameCount();
}

void Notify::Clear() {
    std::lock_guard lk(g_mutex);
    g_posted.clear();
    g_toasts.clear();
}

size_t Notify::Count() {
    std::lock_guard lk(g_mutex);
    return g_posted.size() + g_toasts.size();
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
