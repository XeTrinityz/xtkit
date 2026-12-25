#include "xt/novus/anim.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <unordered_map>

namespace xt::novus {
namespace {

struct Entry {
    float value = 0.f;
    uint32_t lastTouched = 0;
    bool seeded = false;
};

std::unordered_map<ImGuiID, Entry> g_state;
uint32_t g_frame = 0;
float g_dt = 1.f / 60.f;
std::atomic<bool> g_enabled = true;

constexpr uint32_t kEvictAfterFrames = 60;

float Step(ImGuiID id, float target, float seconds, bool snapFirst) {
    Entry& e = g_state[id];
    e.lastTouched = g_frame;

    if (!e.seeded) {
        e.seeded = true;
        e.value = snapFirst ? target : 0.f;
        if (snapFirst) return e.value;
    }

    if (seconds <= 0.f || !g_enabled.load(std::memory_order_relaxed)) {
        e.value = target;
        return e.value;
    }

    // Frame-rate independent, so the UI feels the same at 60 and 144fps.
    const float alpha = 1.f - std::exp(-g_dt / seconds);
    e.value += (target - e.value) * alpha;

    // Snap when close, or the value creeps toward the target forever.
    if (std::fabs(target - e.value) < 0.001f) e.value = target;
    return e.value;
}

}  // namespace

float Anim::To(ImGuiID id, float target, float seconds) {
    return Step(id, target, seconds, false);
}

float Anim::ToSnapFirst(ImGuiID id, float target, float seconds) {
    return Step(id, target, seconds, true);
}

float Anim::Ramp(ImGuiID id, float target, float seconds) {
    Entry& e = g_state[id];
    e.lastTouched = g_frame;

    if (!e.seeded) {
        e.seeded = true;
        e.value = target;
        return e.value;
    }
    if (seconds <= 0.f || !g_enabled.load(std::memory_order_relaxed)) {
        e.value = target;
        return e.value;
    }

    // Constant rate of the full 0..1 per `seconds`. A reversal mid-flight walks back from where it
    // is, so the position stays continuous.
    const float step = g_dt / seconds;
    e.value = (target > e.value) ? std::min(target, e.value + step)
                                 : std::max(target, e.value - step);
    return e.value;
}

void Anim::NewFrame(float dt) {
    g_dt = dt > 0.f ? dt : 1.f / 60.f;
    ++g_frame;

    // Sweep once a second rather than every frame. A few hundred stale floats cost less.
    if ((g_frame % 60) != 0) return;
    for (auto it = g_state.begin(); it != g_state.end();) {
        it = (g_frame - it->second.lastTouched > kEvictAfterFrames) ? g_state.erase(it)
                                                                    : std::next(it);
    }
}

void Anim::SetEnabled(bool on) { g_enabled = on; }

bool Anim::Enabled() { return g_enabled; }

void Anim::Clear() { g_state.clear(); }

size_t Anim::TrackedCount() { return g_state.size(); }

float Anim::Pulse(float periodSeconds) noexcept {
    if (periodSeconds <= 0.f) return 0.f;
    const float phase = static_cast<float>(ImGui::GetTime()) / periodSeconds;
    // Cosine rather than a triangle, which reverses with a visible corner.
    return 0.5f - 0.5f * std::cos(phase * 6.2831853f);
}

}  // namespace xt::novus
