#pragma once

// Toasts. Any thread may post one. The queue takes a lock and drawing happens on the render thread.

#include <cstdint>
#include <string>
#include <vector>

#include "xt/novus/icons.h"
#include "xt/novus/theme.h"

namespace xt::novus {

enum class ToastKind { Info, Success, Warning, Error };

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
    // Thread-safe. `title` is what it's about, like a row's name, and `text` is how it went. With
    // no title the text stands alone. A title's next result takes the place of its last one, and
    // the same result again counts up on the card that's already there.
    static void Post(ToastKind kind, std::string title, std::string text);

    // Render thread, once per frame, after everything else. `desk` is the keyboard and mouse
    // layout. Toasts take the sizes of the layout in use, and only that one has a pointer to hold
    // them with.
    static void Draw(bool desk);

    // Render thread. The menu on screen this frame, from whichever layout draws it, so toasts sit
    // beside it where the player is already looking. With no menu they go to the top corner on its
    // side.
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
