// The picture behind the Liquid Glass theme: your own desktop wallpaper, softened like the view through thick glass,
// or a set of colours made from the accent. It is kept small (the blur hides that) and its brightness is capped, so
// white text stays readable on any wallpaper. The main window draws it as its canvas, the tray menu and the on-screen
// popup as the part of the wallpaper they sit on. The picture never leaves the PC's memory.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace backdrop {

enum Source : int { Wallpaper = 0, Colours = 1 };
constexpr double kMaxLum = 0.075;  // the brightest the picture gets (WCAG relative luminance)
constexpr int kWidth = 640;

struct Image {
    int w = 0, h = 0;
    std::vector<uint32_t> px;  // 0xFFRRGGBB
};

// ---- pure (tests/test_backdrop.cpp)
inline float toLin(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
inline float toSrgb(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f; }

// three box blurs make a smooth, gaussian-like one; the picture's edges are repeated outwards
inline void blur(Image& im, int r) {
    if (r <= 0 || im.w < 2 || im.h < 2) return;
    std::vector<uint32_t> tmp(im.px.size());
    auto pass = [r](const uint32_t* src, uint32_t* dst, int n, int step) {
        auto at = [&](int i) { return src[(size_t)std::clamp(i, 0, n - 1) * step]; };
        int sum[3] = {0, 0, 0};
        for (int i = -r; i <= r; ++i)
            for (int c = 0; c < 3; ++c) sum[c] += (at(i) >> (c * 8)) & 255;
        const int d = 2 * r + 1;
        for (int i = 0; i < n; ++i) {
            uint32_t o = 0xFF000000u;
            for (int c = 0; c < 3; ++c) o |= (uint32_t)((sum[c] + d / 2) / d) << (c * 8);
            dst[(size_t)i * step] = o;
            for (int c = 0; c < 3; ++c) sum[c] += (int)((at(i + r + 1) >> (c * 8)) & 255) - (int)((at(i - r) >> (c * 8)) & 255);
        }
    };
    for (int k = 0; k < 3; ++k) {
        for (int y = 0; y < im.h; ++y) pass(&im.px[(size_t)y * im.w], &tmp[(size_t)y * im.w], im.w, 1);
        for (int x = 0; x < im.w; ++x) pass(&tmp[x], &im.px[x], im.h, im.w);
    }
}
// Brings the picture into the dark range white text needs: bright parts end at kMaxLum, dark parts are lifted a
// little so they keep their shapes, and the colours get richer to make up for the light they lose.
inline void tone(Image& im) {
    float lin[256];
    for (int i = 0; i < 256; ++i) lin[i] = toLin(i / 255.f);
    for (size_t i = 0; i < im.px.size(); ++i) {
        uint32_t p = im.px[i];
        float c[3] = {lin[(p >> 16) & 255], lin[(p >> 8) & 255], lin[p & 255]};
        float l = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        float want = (float)kMaxLum * std::pow(l, 0.62f), k = l > 1e-5f ? want / l : 0;
        // pale pictures (snow, clouds) get more of their faint colour, or they would end up a dull grey
        float mx = std::max({c[0], c[1], c[2]}), sat = mx > 1e-5f ? (mx - std::min({c[0], c[1], c[2]})) / mx : 0;
        float boost = 1.08f + 1.9f * (1 - sat) * (1 - sat);
        uint32_t o = 0xFF000000u;
        uint32_t x = (uint32_t)(i % (size_t)std::max(1, im.w)), y = (uint32_t)(i / (size_t)std::max(1, im.w));
        float n = std::fmod(52.9829189f * std::fmod(x * 0.06711056f + y * 0.00583715f, 1.f), 1.f) - 0.5f;  // no visible bands
        const float base[3] = {0.0012f, 0.0016f, 0.0030f};  // a black wallpaper is a very deep blue, not nothing
        for (int j = 0; j < 3; ++j) {
            float v = want + (c[j] * k - want) * boost;
            v = std::clamp(toSrgb(std::clamp(v, 0.f, 1.f) * 0.97f + base[j]) * 255.f + n, 0.f, 255.f);
            o |= (uint32_t)(v + 0.5f) << (16 - j * 8);
        }
        im.px[i] = o;
    }
}
// Colours made from the accent: a dusk sky of its hue and the two next to it. `hue` turns a colour around the wheel
// (theme::rotateHue), passed in so this file stays free of the theme.
template <class Hue> inline Image colours(int w, int h, uint32_t vividAccent, Hue hue) {
    Image im;
    im.w = w, im.h = h;
    im.px.resize((size_t)w * h);
    struct Blob { float x, y, r; uint32_t c; float a; };
    const Blob b[] = {{0.14f, 0.10f, 0.62f, vividAccent, 0.85f},         {0.86f, 0.16f, 0.52f, hue(vividAccent, 42.f), 0.80f},
                      {0.60f, 0.98f, 0.60f, hue(vividAccent, 78.f), 0.70f}, {0.04f, 0.92f, 0.48f, hue(vividAccent, -46.f), 0.80f},
                      {0.52f, 0.46f, 0.30f, 0xFFFFFF, 0.16f}};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float u = (x + 0.5f) / w, v = (y + 0.5f) / h, asp = (float)h / w, c[3] = {14, 18, 34};
            for (const Blob& k : b) {
                float dx = u - k.x, dy = (v - k.y) * asp, a = k.a * std::exp(-3.f * (dx * dx + dy * dy) / (k.r * k.r));
                for (int j = 0; j < 3; ++j) c[j] += (((k.c >> (16 - j * 8)) & 255) - c[j]) * a;
            }
            im.px[(size_t)y * w + x] = 0xFF000000u | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | (uint32_t)c[2];
        }
    return im;
}
// The part of a picture (as 0..1 of its size) that fills a w x h area the way Windows' "Fill" does: whole area
// covered, sides cut off evenly.
inline void cover(int iw, int ih, float w, float h, float* u0, float* v0, float* u1, float* v1) {
    float k = std::max(w / std::max(1, iw), h / std::max(1, ih));
    float uw = w / (iw * k), vh = h / (ih * k);
    *u0 = (1 - uw) / 2, *u1 = (1 + uw) / 2, *v0 = (1 - vh) / 2, *v1 = (1 + vh) / 2;
}

// ---- Windows (backdrop.cpp)
void setSource(int source);  // Wallpaper or Colours
// The picture to draw now; loaded or made the first time it is needed and after a change. Safe from any thread.
// Without a wallpaper (a plain colour desktop) it is the colours. `gen`, when given, changes whenever it does.
std::shared_ptr<const Image> get(uint32_t* gen = nullptr);
#ifdef PLUME_STRESS
Image demoRaw();             // the wallpaper as it is
#endif
void recheck();              // the wallpaper may have changed: the next get() looks (cheap when it hasn't)

}  // namespace backdrop
