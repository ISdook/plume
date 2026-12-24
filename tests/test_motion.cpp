// Pure logic, runs natively: g++ -std=c++17 -Wall tests/test_motion.cpp -o build/test_motion && ./build/test_motion
#include "../src/motion.h"
#include <cmath>
#include <cstdio>
using namespace motion;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static bool near(float a, float b, float e = 1e-4f) { return std::fabs(a - b) <= e; }

int main() {
    // tokens sit in the ranges the motion spec asks for
    CHECK(kFast >= 0.12f && kFast <= 0.15f, "fast %.3f", kFast);
    CHECK(kStandard >= 0.2f && kStandard <= 0.25f, "standard %.3f", kStandard);
    CHECK(kEmphasis >= 0.28f && kEmphasis <= 0.35f, "emphasis %.3f", kEmphasis);
    CHECK(kStagger * kStaggerMax <= kStandard, "stagger total %.3f", kStagger * kStaggerMax);

    // easing: fixed ends, monotonic, no overshoot; Out/Decel front-loaded, In back-loaded
    for (Ease e : {Ease::Linear, Ease::Out, Ease::In, Ease::Decel, Ease::Weighted}) {
        CHECK(ease(e, 0) == 0 && ease(e, 1) == 1, "ease %d ends", (int)e);
        CHECK(ease(e, -1) == 0 && ease(e, 2) == 1, "ease %d clamps", (int)e);
        float prev = 0;
        for (int i = 1; i <= 100; ++i) {
            float v = ease(e, i / 100.f);
            CHECK(v >= prev - 1e-6f && v <= 1.f + 1e-6f, "ease %d monotonic at %d", (int)e, i);
            prev = v;
        }
    }
    CHECK(ease(Ease::Out, 0.5f) > 0.8f, "out front-loaded");
    CHECK(ease(Ease::Decel, 0.5f) > ease(Ease::Out, 0.5f), "decel slows harder");
    CHECK(ease(Ease::In, 0.5f) < 0.2f, "in back-loaded");
    // weighted = cubic-bezier(0.2, 0, 0, 1): matches the CSS curve, starts with weight and settles without a bump
    CHECK(near(bezier(0.2f, 0.f, 0.f, 1.f, 0.5f), 0.8778f, 1e-3f), "weighted mid %.4f", ease(Ease::Weighted, 0.5f));
    CHECK(ease(Ease::Weighted, 0.1f) > ease(Ease::Linear, 0.1f) && ease(Ease::Weighted, 0.9f) > 0.995f, "weighted shape");
    CHECK(near(bezier(0.f, 0.f, 1.f, 1.f, 0.37f), 0.37f, 1e-3f), "bezier identity");

    Tweens tw;
    bool run = false;
    // first use: no animation (prevents flicker on first draw)
    CHECK(tw.get(1, 1.f, kStandard, Ease::Out, 10.0, 1, &run) == 1.f && !run, "first draw snaps");
    // an explicit start value animates in
    float zero = 0;
    run = false;
    CHECK(tw.get(2, 1.f, kStandard, Ease::Out, 10.0, 1, &run, &zero) == 0.f && run, "init value animates");
    CHECK(near(tw.get(2, 1.f, kStandard, Ease::Out, 10.0 + kStandard / 2, 2), ease(Ease::Out, 0.5f)), "mid-way follows curve");
    run = false;
    CHECK(tw.get(2, 1.f, kStandard, Ease::Out, 10.0 + kStandard, 3, &run) == 1.f && !run, "arrives exactly and stops");

    // interruptible: a new target mid-flight starts from the value on screen, with no jump
    tw.get(3, 0.f, kStandard, Ease::Linear, 0.0, 1);
    tw.get(3, 1.f, 1.f, Ease::Linear, 0.0, 1);
    float mid = tw.get(3, 1.f, 1.f, Ease::Linear, 0.3, 2);
    CHECK(near(mid, 0.3f), "linear mid %.3f", mid);
    float back = tw.get(3, 0.f, 1.f, Ease::Linear, 0.3, 3);
    CHECK(near(back, 0.3f), "retarget keeps on-screen value %.3f", back);
    CHECK(near(tw.get(3, 0.f, 1.f, Ease::Linear, 0.45, 4), 0.3f * 0.85f), "then heads back from there");
    // rapid toggling never escapes [0,1] or sticks
    for (int i = 0; i < 200; ++i) {
        float v = tw.get(4, (float)(i & 1), kFast, Ease::Out, i * 0.005, 10 + i);
        CHECK(v >= 0.f && v <= 1.f, "rapid toggle out of range %.3f", v);
    }
    CHECK(tw.get(4, 1.f, kFast, Ease::Out, 100.0, 300) == 1.f, "rapid toggle settles");

    // reduced motion: duration 0 snaps, even mid-flight
    tw.get(5, 0.f, kStandard, Ease::Out, 0.0, 1);
    tw.get(5, 1.f, kStandard, Ease::Out, 0.0, 1);
    run = false;
    CHECK(tw.get(5, 1.f, 0.f, Ease::Out, 0.01, 2, &run) == 1.f && !run, "snap");

    // delay holds the start value, then runs the full curve
    tw.start(6, 0.f, 1.f, 0.2f, Ease::Linear, 0.0, 1, 0.1f);
    CHECK(tw.get(6, 1.f, 0.2f, Ease::Linear, 0.05, 2) == 0.f, "held during delay");
    CHECK(near(tw.get(6, 1.f, 0.2f, Ease::Linear, 0.2, 3), 0.5f), "runs after delay");

    // garbage collection forgets widgets no longer drawn, keeps live ones
    tw.gc(1000, 120);
    CHECK(tw.size() == 0, "gc drops stale (%zu left)", tw.size());
    tw.get(7, 1.f, kFast, Ease::Out, 0.0, 1000);
    tw.gc(1050, 120);
    CHECK(tw.has(7) && tw.lastSeen(7) == 1000, "gc keeps recent");

    // springs: settle on the target, overshoot only when under-damped, keep their value when retargeted, survive a
    // slow frame, and stretch() stays in bounds
    {
        Springs sp;
        float zero = 0.f, top = 0.f;
        bool going = false;
        for (int i = 0; i < 240; ++i) {
            going = false;
            top = std::max(top, sp.get(1, 1.f, 19.f, 0.66f, 1 / 60.f, 1 + i, &going, &zero));
        }
        CHECK(top > 1.01f && top < 1.2f, "under-damped overshoots a little (%.3f)", top);
        CHECK(!going && sp.get(1, 1.f, 19.f, 0.66f, 1 / 60.f, 300) == 1.f && sp.vel(1) == 0.f, "spring settles");
        float top2 = 0.f;
        for (int i = 0; i < 240; ++i) top2 = std::max(top2, sp.get(2, 1.f, 26.f, 1.f, 1 / 60.f, 1 + i, nullptr, &zero));
        CHECK(top2 <= 1.001f, "critically damped never overshoots (%.4f)", top2);
        sp.snap(3, 0.f, 1);
        for (int i = 0; i < 6; ++i) sp.get(3, 100.f, 19.f, 0.66f, 1 / 60.f, 2 + i);
        float mid = sp.value(3, 0), v = sp.vel(3), next = sp.get(3, 0.f, 19.f, 0.66f, 0.001f, 9);
        CHECK(mid > 5.f && v > 0.f && std::fabs(next - mid) < v * 0.0011f + 1.f, "a new target starts from what is on screen");
        for (int i = 0; i < 400; ++i) {
            float x = sp.get(4, (float)(i / 3 % 2) * 500.f, 34.f, 0.4f, 0.5f, 10 + i);
            CHECK(std::isfinite(x) && x > -500.f && x < 1000.f, "stable on slow frames (%.1f)", x);
        }
        CHECK(sp.get(5, 7.f, 0.f, 1.f, 1 / 60.f, 1, nullptr, &zero) == 7.f, "f 0 snaps (reduced motion)");
        sp.gc(2000, 120);
        CHECK(sp.size() == 0, "springs gc");
        CHECK(stretch(-5000.f, 0.028f, 30.f) == 30.f && stretch(0.f, 0.028f, 30.f) == 0.f, "stretch clamps");
    }

    if (fails) { printf("%d FAILED\n", fails); return 1; }
    printf("motion tests: ALL PASSED\n");
    return 0;
}
