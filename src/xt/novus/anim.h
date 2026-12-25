#pragma once

// Motion. Every interactive element animates its hover and active state. State lives in a map
// keyed by ImGuiID and is evicted after about 60 untouched frames, so closed panels don't leak.

#include <cmath>

#include <imgui.h>

namespace xt::novus {

// Easing curves for a 0..1 value. Exponential smoothing alone is interruptible but uniformly soft,
// so anything that should feel like it lands is reshaped through one of these.
namespace Ease {

[[nodiscard]] inline float OutCubic(float t) noexcept {
    const float u = 1.f - t;
    return 1.f - u * u * u;
}

[[nodiscard]] inline float OutQuint(float t) noexcept {
    const float u = 1.f - t;
    return 1.f - u * u * u * u * u;
}

// Overshoots and settles back. Only for things appearing, like a popup opening. On a hover it
// makes the UI feel unstable.
[[nodiscard]] inline float OutBack(float t, float overshoot = 1.35f) noexcept {
    const float c = overshoot + 1.f;
    const float u = t - 1.f;
    return 1.f + c * u * u * u + overshoot * u * u;
}

[[nodiscard]] inline float InOutCubic(float t) noexcept {
    return t < 0.5f ? 4.f * t * t * t : 1.f - std::pow(-2.f * t + 2.f, 3.f) * 0.5f;
}

// Smootherstep. Zero velocity and acceleration at both ends, where the curves above only zero the
// velocity. Use it for size changes, where a cubic's leftover acceleration reads as a skip.
[[nodiscard]] inline float Smoother(float t) noexcept {
    t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    return t * t * t * (t * (t * 6.f - 15.f) + 10.f);
}

// No flatter curve than this on purpose. Over short distances the flattened ends round to zero
// pixels per frame and the motion hitches. Scale the duration by distance instead.

}  // namespace Ease

class Anim {
public:
    // Exponentially smooth the value stored under `id` toward `target`.
    // `seconds` is the time constant, from theme.motion.
    static float To(ImGuiID id, float target, float seconds);

    // Same, but snaps on the first call instead of animating in from zero.
    static float ToSnapFirst(ImGuiID id, float target, float seconds);

    // Linear progress toward `target`, covering 0..1 in `seconds`. Feed this to Ease curves, which
    // expect a linear input. An exponential under them crawls through its last pixel.
    // `seconds` is a duration, not a time constant. Snaps on the first call.
    static float Ramp(ImGuiID id, float target, float seconds);

    // The Animations setting. Off, every To, ToSnapFirst and Ramp lands on its target at once. Any thread.
    static void SetEnabled(bool on);
    [[nodiscard]] static bool Enabled();

    // Advances the frame and evicts stale entries. The shell calls it once per frame before any
    // widget runs.
    static void NewFrame(float dt);

    // Drops all state, for when the UI is torn down.
    static void Clear();

    [[nodiscard]] static size_t TrackedCount();

    // A 0..1 wave on the clock for ambient motion like a breathing glow. Not stored per id so
    // everything that reads it stays in phase.
    [[nodiscard]] static float Pulse(float periodSeconds) noexcept;
};

// Derives an id from a widget id and an index. A full hash mix rather than an xor, since xor is
// symmetric and nested SubIds would collide. Order-dependent and safe to nest.
[[nodiscard]] inline ImGuiID SubId(ImGuiID base, unsigned n) noexcept {
    ImGuiID h = base + 0x9E3779B9u + (n << 6) + (n >> 2);
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

}  // namespace xt::novus
