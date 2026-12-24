// The picture behind the Liquid Glass theme (src/backdrop.h): readable on any wallpaper, laid out like Windows' "Fill".
//   g++ -std=c++17 -Wall tests/test_backdrop.cpp src/theme.cpp -o build/test_backdrop && ./build/test_backdrop
#include "../src/backdrop.h"
#include "../src/theme.h"
#include <cstdio>

static int fails = 0;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); ++fails; } } while (0)
using backdrop::Image;

static Image flat(uint32_t c) {
    Image im;
    im.w = 32, im.h = 20, im.px.assign(32 * 20, 0xFF000000u | c);
    return im;
}
static double brightest(const Image& im) {
    double m = 0;
    for (uint32_t p : im.px) m = std::max(m, theme::luminance(p & 0xFFFFFF));
    return m;
}

int main() {
    // whatever the wallpaper, nothing gets brighter than the limit the text colours are made for, and a brighter
    // wallpaper still gives a brighter picture
    double last = -1;
    for (int v = 0; v <= 255; v += 5) {
        Image im = flat((uint32_t)v * 0x010101u);
        backdrop::tone(im);
        double l = brightest(im);
        CHECK(l <= backdrop::kMaxLum + 0.004);
        CHECK(l >= last - 0.004);
        last = l;
    }
    for (int r = 0; r < 256; r += 51)
        for (int g = 0; g < 256; g += 51)
            for (int b = 0; b < 256; b += 51) {
                Image im = flat((uint32_t)(r << 16 | g << 8 | b));
                backdrop::tone(im);
                CHECK(brightest(im) <= backdrop::kMaxLum + 0.006);
                CHECK((im.px[0] >> 24) == 255);
            }
    // the colours made from any accent stay within it too
    for (uint32_t a : {0x7389A9u, 0xFFFF00u, 0xFFFFFFu, 0x000000u, 0x00FFCCu, 0x7C5CFFu}) {
        Image im = backdrop::colours(64, 40, theme::vivid(a), theme::rotateHue);
        backdrop::tone(im);
        CHECK(brightest(im) <= backdrop::kMaxLum + 0.006);
    }
    // blur: a flat picture stays as it is, an edge becomes a slope, and nothing leaks in from outside
    {
        Image im = flat(0x336699);
        backdrop::blur(im, 5);
        CHECK(im.px[0] == 0xFF336699u && im.px.back() == 0xFF336699u);
        Image e = flat(0);
        for (int y = 0; y < e.h; ++y)
            for (int x = 16; x < e.w; ++x) e.px[(size_t)y * e.w + x] = 0xFFFFFFFFu;
        backdrop::blur(e, 2);
        CHECK((e.px[0] & 255) == 0 && (e.px[31] & 255) == 255);
        for (int x = 1; x < e.w; ++x) CHECK((e.px[x] & 255) >= (e.px[x - 1] & 255));
        CHECK((e.px[15] & 255) > 60 && (e.px[16] & 255) < 195);
    }
    // cover: the whole area is filled, centred, without stretching
    for (auto [w, h] : {std::pair<float, float>{1650, 1110}, {800, 1200}, {3440, 1440}}) {
        float u0, v0, u1, v1;
        backdrop::cover(640, 400, w, h, &u0, &v0, &u1, &v1);
        CHECK(u0 >= -1e-5f && v0 >= -1e-5f && u1 <= 1 + 1e-5f && v1 <= 1 + 1e-5f);
        CHECK(std::fabs(u0 + u1 - 1) < 1e-5f && std::fabs(v0 + v1 - 1) < 1e-5f);
        CHECK(std::fabs((u1 - u0) * 640 / w - (v1 - v0) * 400 / h) < 1e-5f);
        CHECK(std::fabs(u0) < 1e-5f || std::fabs(v0) < 1e-5f);
    }
    printf(fails ? "backdrop tests: %d FAILED\n" : "backdrop tests: ALL PASSED\n", fails);
    return fails != 0;
}
