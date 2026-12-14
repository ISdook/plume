// Pure logic, runs natively: g++ -std=c++17 -Wall tests/test_icons.cpp -o build/test_icons && ./build/test_icons
#include "../src/icons.h"
#include <cstdio>
using namespace icons;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

int main() {
    for (int i = 0; i < Count; ++i) {
        auto prims = shape((Id)i);
        CHECK(!prims.empty(), "icon %d has no shape", i);
        // everything stays inside the 24-unit grid with room for the stroke, so nothing is clipped
        for (const Prim& p : prims) {
            float lo = 1e9f, hi = -1e9f;
            auto take = [&](float v) { lo = std::min(lo, v), hi = std::max(hi, v); };
            switch (p.t) {
                case Prim::Line: take(p.a), take(p.b), take(p.c), take(p.d); break;
                case Prim::Rect: take(p.a), take(p.b), take(p.a + p.c), take(p.b + p.d); break;
                default: take(p.a - p.c), take(p.a + p.c), take(p.b - p.c), take(p.b + p.c); break;
            }
            CHECK(lo >= kStroke * 0.5f - 0.01f && hi <= 24 - kStroke * 0.5f + 0.01f, "icon %d primitive out of the grid (%.2f..%.2f)", i, lo, hi);
        }
        // rasterizes to a visible, not-solid mark at the sizes the UI uses
        for (int px : {13, 16, 22, 28}) {
            std::vector<unsigned char> buf(px * px);
            rasterize((Id)i, px, buf.data(), px);
            int on = 0, full = 0;
            for (unsigned char c : buf) on += c > 0, full += c > 150;
            CHECK(full > 0 && on < px * px * 0.75, "icon %d at %dpx: %d lit / %d solid", i, px, on, full);
        }
    }
    // one weight, crisp: a stroke through the middle is a whole number of fully lit pixel rows at every size
    for (int px : {13, 16, 20, 24, 28}) {
        std::vector<unsigned char> b(px * px);
        rasterize(Minimize, px, b.data(), px);
        int solid = 0, soft = 0;
        for (int y = 0; y < px; ++y) solid += b[y * px + px / 2] > 230, soft += b[y * px + px / 2] > 25 && b[y * px + px / 2] <= 230;
        CHECK(solid >= 1 && solid <= 2 && soft == 0, "minimize at %dpx: %d solid rows, %d grey rows", px, solid, soft);
    }
    // distances: on the line, on the ring, inside a dot
    CHECK(distance({Prim::Line, 0, 0, 10, 0, 0}, 5, 0) < 1e-5f && std::fabs(distance({Prim::Circle, 12, 12, 5, 0, 0}, 12, 7)) < 1e-4f, "dist");
    CHECK(distance({Prim::Dot, 12, 12, 3, 0, 0}, 12, 13) < 0.f, "dot inside");
    CHECK(distance({Prim::Arc, 12, 12, 5, 0, 90, }, 12, 7) > 1.f, "arc gap");
    if (fails) { printf("%d FAILED\n", fails); return 1; }
    printf("icon tests: ALL PASSED\n");
    return 0;
}
