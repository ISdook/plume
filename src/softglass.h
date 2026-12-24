// Liquid Glass drawn by the CPU, for the windows that aren't DirectX 11: the tray menu and the on-screen popup. They
// are per-pixel-alpha windows painted into a 32-bit bitmap, and once Direct2D has put the text there, draw() lays a
// drop of glass over it: it bends and magnifies what is under it, with the same thin light-catching edge as the
// main window's shader (liquidglass.cpp), so every window's glass looks alike. Only the pixels a drop changes are
// touched. No Windows headers here (tests/test_softglass.cpp).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace softglass {

struct Image {
    uint32_t* px = nullptr;  // premultiplied BGRA, top row first
    int w = 0, h = 0;
};

struct Shape {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, radius = 0;  // px
    float fill = 0, shade = 1;                         // how solid it is, and how white (1) that solid is
    float zoom = 1, refract = 0, bezel = 1;            // magnifies the inside; the edge (bezel px wide) bends by `refract`
    float top = 0, bottom = 0, rim = 0, line = 1;      // the edge line: towards the light, away from it, all round; its width
    float lift = 0;                                    // light gathering towards the edge
    float shadow = 0, shadowR = 1;                     // strength and reach (px) of the shadow around it
    float alpha = 1;
    float cx0 = -1e6f, cy0 = -1e6f, cx1 = 1e6f, cy1 = 1e6f;  // nothing is drawn outside this
    uint32_t tint = 0xFFFFFF;                          // colour of the solid part (0xRRGGBB), multiplied by `shade`
};

// `scratch` holds a copy of the pixels under the drop between calls (kept so it isn't allocated every frame).
inline void draw(const Image& im, const Shape& s, std::vector<uint32_t>& scratch) {
    float w = s.x1 - s.x0, h = s.y1 - s.y0;
    if (!im.px || w < 1 || h < 1 || s.alpha <= 0.004f) return;
    float hx = w * 0.5f, hy = h * 0.5f, cx = s.x0 + hx, cy = s.y0 + hy, r = std::min({s.radius, hx, hy});
    float reach = s.shadow > 0 ? s.shadowR * 4 : 0;
    int bx0 = std::max(0, (int)std::floor(std::max(s.x0 - reach - 1, s.cx0)));
    int bx1 = std::min(im.w, (int)std::ceil(std::min(s.x1 + reach + 1, s.cx1)));
    int by0 = std::max(0, (int)std::floor(std::max(s.y0 - reach - 1, s.cy0)));
    int by1 = std::min(im.h, (int)std::ceil(std::min(s.y1 + reach * 1.2f + 1, s.cy1)));
    if (bx0 >= bx1 || by0 >= by1) return;
    const bool bends = s.zoom != 1 || s.refract > 0;
    // what can be seen through it: its own rectangle and a little around
    int sx0 = 0, sy0 = 0, sw = 0, sh = 0;
    if (bends) {
        int m = (int)std::ceil(s.refract) + 2;
        sx0 = std::max(0, (int)s.x0 - m), sy0 = std::max(0, (int)s.y0 - m);
        sw = std::min(im.w, (int)std::ceil(s.x1) + m) - sx0, sh = std::min(im.h, (int)std::ceil(s.y1) + m) - sy0;
        if (sw < 2 || sh < 2) return;
        scratch.resize((size_t)sw * sh);
        for (int y = 0; y < sh; ++y) std::copy_n(im.px + (size_t)(sy0 + y) * im.w + sx0, sw, &scratch[(size_t)y * sw]);
    }
    struct P {
        float b, g, r, a;
    };
    auto unpack = [](uint32_t v) { return P{(float)(v & 255), (float)((v >> 8) & 255), (float)((v >> 16) & 255), (float)(v >> 24)}; };
    auto see = [&](float x, float y) {
        x = std::clamp(x - 0.5f - sx0, 0.f, sw - 1.001f), y = std::clamp(y - 0.5f - sy0, 0.f, sh - 1.001f);
        int ix = (int)x, iy = (int)y;
        float fx = x - ix, fy = y - iy;
        const uint32_t* q = &scratch[(size_t)iy * sw + ix];
        P a = unpack(q[0]), b = unpack(q[1]), c = unpack(q[sw]), d = unpack(q[sw + 1]);
        auto mix4 = [&](float P::*m) { return (a.*m * (1 - fx) + b.*m * fx) * (1 - fy) + (c.*m * (1 - fx) + d.*m * fx) * fy; };
        return P{mix4(&P::b), mix4(&P::g), mix4(&P::r), mix4(&P::a)};
    };
    auto sd = [&](float x, float y) {
        float qx = std::fabs(x - cx) - hx + r, qy = std::fabs(y - cy) - hy + r;
        float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
        return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - r;
    };
    const float lx = -0.5524f, ly = -0.8336f;  // the light comes from the upper left
    const float bezel = std::max(s.bezel, 1.f), lw = std::max(s.line, 0.5f);
    const float band = std::max({s.refract > 0 || s.lift > 0 ? bezel : 0.f, lw * 3.5f, 1.f}) + 1;
    const bool hollow = s.fill <= 0 && s.zoom == 1;  // nothing happens further inside than `band`
    const float tb = (s.tint & 255) * s.shade, tg = ((s.tint >> 8) & 255) * s.shade, tr = ((s.tint >> 16) & 255) * s.shade;
    for (int y = by0; y < by1; ++y) {
        uint32_t* row = im.px + (size_t)y * im.w;
        float py = y + 0.5f, edgeY = hy - std::fabs(py - cy);
        for (int x = bx0; x < bx1; ++x) {
            float px = x + 0.5f;
            if (hollow && edgeY > std::max(band, r) && px > s.x0 + band && px < s.x1 - band) {
                x = std::max(x, (int)std::floor(s.x1 - band) - 1);
                if (x >= bx1) break;
                px = x + 0.5f;
            }
            float d = sd(px, py), cov = std::clamp(0.5f - d, 0.f, 1.f);
            float shd = 0;
            if (s.shadow > 0 && cov < 1)
                shd = s.shadow * std::exp(-std::max(sd(px, py - s.shadowR * 0.46f), 0.f) / s.shadowR) * (1 - cov) * s.alpha;
            if (cov <= 0 && shd <= 0.004f) continue;
            P dst = unpack(row[x]);
            if (shd > 0) dst = {dst.b * (1 - shd), dst.g * (1 - shd), dst.r * (1 - shd), dst.a + (255 - dst.a) * shd};
            if (cov > 0) {
                // outward normal of the nearest edge
                float qx = std::fabs(px - cx) - hx + r, qy = std::fabs(py - cy) - hy + r, nx = 0, ny = 0;
                if (qx > 0 && qy > 0) {
                    float l = std::max(1e-4f, std::sqrt(qx * qx + qy * qy));
                    nx = qx / l, ny = qy / l;
                } else if (qx > qy) nx = 1;
                else ny = 1;
                if (px < cx) nx = -nx;
                if (py < cy) ny = -ny;
                float t = std::clamp(1 + d / bezel, 0.f, 1.f);
                P c = dst;
                if (bends) {
                    float lens = s.refract * (1 - std::sqrt(std::max(0.f, 1 - t * t)));
                    c = see(cx + (px - cx) / s.zoom - nx * lens, cy + (py - cy) / s.zoom - ny * lens);
                }
                if (s.fill > 0) {
                    float f = std::min(s.fill, 1.f), k = 1 - f;
                    c = {c.b * k + tb * f, c.g * k + tg * f, c.r * k + tr * f, c.a * k + 255 * f};
                }
                float facing = nx * lx + ny * ly, up = std::max(facing, 0.f), lo = std::max(-facing, 0.f);
                float e = (d + lw) / lw;
                float light = std::exp(-e * e) * (s.rim + s.top * up * up + s.bottom * lo * lo * lo) + t * t * t * s.lift;
                light = std::clamp(light, 0.f, 1.f);
                c = {c.b + (255 - c.b) * light, c.g + (255 - c.g) * light, c.r + (255 - c.r) * light, c.a + (255 - c.a) * light};
                float k = cov * s.alpha, i = 1 - k;
                dst = {dst.b * i + c.b * k, dst.g * i + c.g * k, dst.r * i + c.r * k, dst.a * i + c.a * k};
            }
            int a = std::clamp((int)(dst.a + 0.5f), 0, 255);
            auto ch = [&](float v) { return (uint32_t)std::clamp((int)(v + 0.5f), 0, a); };  // never above alpha
            row[x] = (uint32_t)a << 24 | ch(dst.r) << 16 | ch(dst.g) << 8 | ch(dst.b);
        }
    }
}

}  // namespace softglass
