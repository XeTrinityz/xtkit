#pragma once

// Toasts. Any thread may post one. The queue takes a lock and drawing happens on the render thread.

#include <imgui.h>

#include <cstddef>
#include <string>

namespace xt::novus {

enum class ToastKind { Info, Success, Warning, Error };

class Notify {
public:
    // Thread-safe. `title` is what it's about, like a row's name, and `text` is how it went. With
    // no title the text stands alone. A title's next result takes the place of its last one, and
    // the same result again counts up on the card that's already there.
    static void Post(ToastKind kind, std::string title, std::string text);

    // Seconds a toast with these words stays, for what waits on an answer to it.
    [[nodiscard]] static float Stay(ToastKind kind, const std::string& title, const std::string& text);

    // Render thread, once per frame, after everything else. `desk` is the keyboard and mouse
    // layout. Toasts take the sizes of the layout in use, and only that one has a pointer to hold
    // them with.
    static void Draw(bool desk);

    // Render thread. The menu on screen this frame, from whichever layout draws it, so toasts sit
    // beside it where the player is already looking. With no menu they go to the top corner on its
    // side.
    static void Anchor(ImVec2 min, ImVec2 max);

    // Dismisses the toasts on screen.
    static void Clear();
    [[nodiscard]] static size_t Count();
};

}  // namespace xt::novus
