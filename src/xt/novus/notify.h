#pragma once

// Toasts. Any thread may post one. The queue takes a lock and drawing happens on the render thread.

#include <cstdint>
#include <string>
#include <vector>

#include "xt/novus/icons.h"
#include "xt/novus/theme.h"

namespace xt::novus {

enum class ToastKind { Info, Success, Warning, Error };

// One `label: value` row under a toast's headline. The card mutes the label and lines the values
// up in a column, which newlines glued into the message can't do.
struct ToastField {
    std::string label;
    std::string value;
};

// The tile hue and glyph for a severity. Shared by toasts and the activity log so they match.
[[nodiscard]] Tile ToneForKind(ToastKind k);
[[nodiscard]] const IconRef& IconForKind(ToastKind k);

// One posted toast, kept after its card has gone. The activity log reads these.
struct ToastRecord {
    ToastKind kind = ToastKind::Info;
    std::string message;
    std::string stamp;   // local wall clock, "HH:MM:SS", formatted once at post
    uint64_t id = 0;     // monotonic, and the stable ImGui ID for a log row
};

class Notify {
public:
    // Thread-safe. `seconds` <= 0 picks a duration by kind. Errors stay longest.
    static void Post(ToastKind kind, std::string message, float seconds = 0.f);

    // The same with field rows under the `message` headline. The log line and history keep a
    // flattened single-line form.
    static void Post(ToastKind kind, std::string message, std::vector<ToastField> fields,
                     float seconds = 0.f);


    static void Info(std::string m, float s = 0.f) { Post(ToastKind::Info, std::move(m), s); }
    static void Success(std::string m, float s = 0.f) { Post(ToastKind::Success, std::move(m), s); }
    static void Warn(std::string m, float s = 0.f) { Post(ToastKind::Warning, std::move(m), s); }
    static void Error(std::string m, float s = 0.f) { Post(ToastKind::Error, std::move(m), s); }

    // Render thread, once per frame, after everything else.
    static void Draw();

    // Render thread. The menu on screen this frame, from whichever layout draws it, so toasts sit beside it where the
    // player is already looking. With no menu they go to the bottom corner on the side it was last on.
    static void Anchor(ImVec2 min, ImVec2 max);

    // Dismisses the toasts on screen. History is kept.
    static void Clear();
    [[nodiscard]] static size_t Count();

    // Every toast posted this session, oldest first, capped at kHistoryMax. Returns a copy since
    // other threads may be posting.
    static constexpr size_t kHistoryMax = 200;

    [[nodiscard]] static std::vector<ToastRecord> History();

    // The same list newest first. `max` of 0 means all of it.
    [[nodiscard]] static std::vector<ToastRecord> RecentHistory(size_t max = 0);

    [[nodiscard]] static size_t HistoryCount();

    // Bumped on every Post and ClearHistory. Keep a snapshot of the history and only re-copy it
    // when this changes.
    [[nodiscard]] static uint64_t HistoryRevision();

    // Empties the history.
    static void ClearHistory();
};

}  // namespace xt::novus
