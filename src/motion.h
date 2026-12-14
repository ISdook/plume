// Plume's motion system: one set of timing and easing tokens, and a small tween store the UI uses for every
// transition. Header-only and free of ImGui/Win32 so it can be unit-tested anywhere (tests/test_motion.cpp).
//
// Rules the UI follows:
//  - only "transform" and "opacity" change while something animates: vertices are moved, scaled or faded after
//    layout, so no item ever changes size or position for hit-testing and nothing reflows mid-animation;
//  - every tween can be interrupted: a new target starts from the value on screen, never from the old start;
//  - with Windows' "Show animations" off (reduced motion) movement is instant and fades are short opacity only.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace motion {

// ---- timing tokens (seconds)
constexpr float kFast = 0.14f;      // micro-interactions: hover, press, focus, checkbox, tooltip, exits
constexpr float kStandard = 0.22f;  // UI transitions: pages, tabs, sliding indicators, dropdowns, list items
constexpr float kEmphasis = 0.32f;  // modals and dialogs
constexpr float kStagger = 0.03f;   // delay between items revealed together
constexpr int kStaggerMax = 5;      // items after this many share the last delay, so long lists never wait

// ---- distance / scale tokens (unscaled pixels; the UI multiplies by its DPI scale)
constexpr float kShiftView = 8.f;     // a new page or tab rises this far into place
constexpr float kShiftItem = 6.f;     // a new card or list row
constexpr float kShiftModal = 10.f;   // a dialog
constexpr float kShiftPopup = 4.f;    // dropdowns, popovers, tooltips
constexpr float kPressScale = 0.97f;  // buttons shrink this much while pressed
constexpr float kViewFrom = 0.4f;     // a new page starts at this opacity (never from blank)
constexpr float kItemFrom = 0.3f;     // a new card or row starts at this opacity

// ---- easing curves
enum class Ease : uint8_t {
    Linear,
    Out,    // entrances: fast start, gentle stop (cubic)
    In,     // exits: gentle start, quick finish (cubic)
    Decel,  // sliding / layout: strong deceleration (quartic out), no overshoot
    Weighted,  // views, navigation, toggles, popups: cubic-bezier(0.2, 0, 0, 1), a heavy start that settles softly
};
// cubic-bezier(x1, y1, x2, y2) as in CSS: solve x(u) = t for u (Newton, then bisection), return y(u)
inline float bezier(float x1, float y1, float x2, float y2, float t) {
    auto bx = [&](float u) { float v = 1 - u; return 3 * v * v * u * x1 + 3 * v * u * u * x2 + u * u * u; };
    auto by = [&](float u) { float v = 1 - u; return 3 * v * v * u * y1 + 3 * v * u * u * y2 + u * u * u; };
    auto dx = [&](float u) { float v = 1 - u; return 3 * v * v * x1 + 6 * v * u * (x2 - x1) + 3 * u * u * (1 - x2); };
    float u = t;
    for (int i = 0; i < 6; ++i) {
        float d = dx(u), e = bx(u) - t;
        if (std::fabs(e) < 1e-6f) return by(u);
        if (std::fabs(d) < 1e-6f) break;
        u = std::clamp(u - e / d, 0.f, 1.f);
    }
    float lo = 0, hi = 1;
    u = t;
    for (int i = 0; i < 30; ++i) {
        float x = bx(u);
        if (std::fabs(x - t) < 1e-6f) break;
        (x < t ? lo : hi) = u;
        u = (lo + hi) * 0.5f;
    }
    return by(u);
}
inline float ease(Ease e, float t) {
    t = std::clamp(t, 0.f, 1.f);
    switch (e) {
        case Ease::Out: { float u = 1.f - t; return 1.f - u * u * u; }
        case Ease::In: return t * t * t;
        case Ease::Decel: { float u = 1.f - t; return 1.f - u * u * u * u; }
        case Ease::Weighted: return t >= 1.f ? 1.f : std::clamp(bezier(0.2f, 0.f, 0.f, 1.f, t), 0.f, 1.f);
        default: return t;
    }
}

// ---- tween store: one entry per animated value, keyed by a 32-bit id (an ImGuiID in the UI)
struct Tween {
    float from = 0, to = 0, value = 0;
    double start = 0;
    float dur = 0, delay = 0;
    Ease curve = Ease::Out;
    uint64_t seen = 0;  // last frame the value was asked for
};

class Tweens {
public:
    // The value of `id` this frame, heading for `target` over `dur` seconds. A new id starts at `init` (or at the
    // target, so nothing animates the first time it is drawn). A changed target restarts from the current value.
    // `dur` <= 0 snaps. `running` is set when the value hasn't arrived yet.
    float get(uint32_t id, float target, float dur, Ease e, double now, uint64_t frame, bool* running = nullptr,
              const float* init = nullptr, float delay = 0) {
        auto it = map_.find(id);
        if (it == map_.end()) {
            Tween t;
            t.from = t.to = t.value = init ? *init : target;
            t.start = now;
            it = map_.emplace(id, t).first;
        }
        Tween& t = it->second;
        t.seen = frame;
        if (dur <= 0) {
            t.from = t.to = t.value = target;
            return target;
        }
        if (target != t.to) {
            t.from = t.value;
            t.to = target;
            t.start = now;
            t.dur = dur;
            t.delay = delay;
            t.curve = e;
        }
        step(t, now);
        if (running && t.value != t.to) *running = true;
        return t.value;
    }
    // Start `id` explicitly: from `from` to `to` (used for reveals and for kicking a slide after a reorder).
    void start(uint32_t id, float from, float to, float dur, Ease e, double now, uint64_t frame, float delay = 0) {
        Tween& t = map_[id];
        t.from = t.value = from;
        t.to = to;
        t.start = now;
        t.dur = dur;
        t.delay = delay;
        t.curve = e;
        t.seen = frame;
        if (dur <= 0) t.from = t.value = to;
    }
    // Last frame `id` was used (0 if never or forgotten).
    uint64_t lastSeen(uint32_t id) const {
        auto it = map_.find(id);
        return it == map_.end() ? 0 : it->second.seen;
    }
    bool has(uint32_t id) const { return map_.count(id) != 0; }
    float value(uint32_t id, float fallback) const {
        auto it = map_.find(id);
        return it == map_.end() ? fallback : it->second.value;
    }
    // Forget values nobody asked for in the last `keep` frames (widgets that are no longer drawn), so the store
    // never grows and a widget that comes back starts fresh instead of replaying an old transition.
    void gc(uint64_t frame, uint64_t keep) {
        for (auto it = map_.begin(); it != map_.end();)
            it = frame > it->second.seen + keep ? map_.erase(it) : std::next(it);
    }
    void clear() { map_.clear(); }
    size_t size() const { return map_.size(); }

private:
    static void step(Tween& t, double now) {
        if (t.value == t.to && t.from == t.to) return;
        float p = t.dur > 0 ? (float)((now - t.start - t.delay) / t.dur) : 1.f;
        if (p >= 1.f) t.value = t.from = t.to;
        else t.value = t.from + (t.to - t.from) * ease(t.curve, std::max(p, 0.f));
    }
    std::unordered_map<uint32_t, Tween> map_;
};

}  // namespace motion
