// Plume's icon set: one family of geometric stroke icons, all drawn on a 24-unit grid at one stroke weight with
// round caps and joins. Each icon is a short list of primitives (lines, circles, arcs, rounded rectangles, dots),
// so the main window can rasterize them into its font atlas and the tray flyout can draw the same shapes with
// Direct2D. Header-only and free of ImGui/Win32 so it can be unit-tested (tests/test_icons.cpp).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace icons {

enum Id : int {
    Mouse, Keyboard, Gamepad, Gear, Plus, Trash, Copy, ChevronUp, ChevronDown, Record, Stop, Folder, Close, Minimize,
    Check, Refresh, Timer, Play, Pencil, Info, Shield, Power, Home, Sun, Wheel, Gauge, Ban, Bolt, Search, Mark,
    Monitor, More, Battery, Download, External, Auto, ChevronLeft, Count
};

constexpr float kStroke = 1.75f;  // design stroke on the 24-unit grid (one weight for every icon)
constexpr int kFirstCodepoint = 0xE000;  // Private Use Area: icon i is U+E000 + i in the UI's fonts

struct Prim {
    enum Type : uint8_t { Line, Circle, Arc, Rect, Dot } t;
    float a, b, c, d, e;  // Line x1 y1 x2 y2 | Circle cx cy r | Arc cx cy r deg0 deg1 | Rect x y w h r | Dot cx cy r
};

namespace detail {
inline void line(std::vector<Prim>& v, float x1, float y1, float x2, float y2) { v.push_back({Prim::Line, x1, y1, x2, y2, 0}); }
inline void poly(std::vector<Prim>& v, std::initializer_list<float> xy, bool closed) {
    std::vector<float> p(xy);
    size_t n = p.size() / 2;
    for (size_t i = 0; i + 1 < n; ++i) line(v, p[i * 2], p[i * 2 + 1], p[i * 2 + 2], p[i * 2 + 3]);
    if (closed && n > 2) line(v, p[(n - 1) * 2], p[(n - 1) * 2 + 1], p[0], p[1]);
}
inline void circle(std::vector<Prim>& v, float x, float y, float r) { v.push_back({Prim::Circle, x, y, r, 0, 0}); }
// angles in degrees, y pointing down (0 = right, 90 = down), drawn from deg0 to deg1 (deg1 > deg0)
inline void arc(std::vector<Prim>& v, float x, float y, float r, float d0, float d1) { v.push_back({Prim::Arc, x, y, r, d0, d1}); }
inline void rect(std::vector<Prim>& v, float x, float y, float w, float h, float r) { v.push_back({Prim::Rect, x, y, w, h, r}); }
inline void dot(std::vector<Prim>& v, float x, float y, float r) { v.push_back({Prim::Dot, x, y, r, 0, 0}); }
// two short strokes forming an arrowhead whose tip is at (x, y), pointing along angle `deg`
inline void head(std::vector<Prim>& v, float x, float y, float deg, float len = 3.6f) {
    const float k = 3.14159265f / 180.f;
    for (float side : {-1.f, 1.f}) {
        float a = (deg + 180.f + side * 42.f) * k;
        line(v, x, y, x + std::cos(a) * len, y + std::sin(a) * len);
    }
}
}  // namespace detail

inline std::vector<Prim> shape(Id id) {
    using namespace detail;
    std::vector<Prim> v;
    const float k = 3.14159265f / 180.f;
    switch (id) {
        case Mouse: rect(v, 6, 3, 12, 18, 6); line(v, 12, 7, 12, 10); break;
        case Keyboard:
            rect(v, 2.5f, 6, 19, 12, 2.5f);
            for (float x : {6.5f, 10.f, 13.5f, 17.5f}) line(v, x, 10, x, 10);
            line(v, 8.5f, 14, 15.5f, 14);
            break;
        case Gamepad:
            rect(v, 2.5f, 7, 19, 11, 5.5f);
            line(v, 6.5f, 12.5f, 10.5f, 12.5f); line(v, 8.5f, 10.5f, 8.5f, 14.5f);
            line(v, 15, 11.5f, 15, 11.5f); line(v, 17.5f, 13.5f, 17.5f, 13.5f);
            break;
        case Gear: {
            std::vector<float> p;
            for (int t = 0; t < 8; ++t) {
                float c = t * 45.f;
                for (auto [r, o] : {std::pair<float, float>{6.7f, -15.f}, {9.f, -8.f}, {9.f, 8.f}, {6.7f, 15.f}})
                    p.push_back(12 + r * std::cos((c + o) * k)), p.push_back(12 + r * std::sin((c + o) * k));
            }
            for (size_t i = 0; i < p.size(); i += 2) line(v, p[i], p[i + 1], p[(i + 2) % p.size()], p[(i + 3) % p.size()]);
            circle(v, 12, 12, 3);
            break;
        }
        case Plus: line(v, 12, 5, 12, 19); line(v, 5, 12, 19, 12); break;
        case Trash:
            line(v, 3.5f, 6, 20.5f, 6);
            poly(v, {6, 6, 6.8f, 20.5f, 17.2f, 20.5f, 18, 6}, false);
            poly(v, {9, 6, 9, 3.5f, 15, 3.5f, 15, 6}, false);
            line(v, 10, 10.5f, 10, 16); line(v, 14, 10.5f, 14, 16);
            break;
        case Copy: rect(v, 8.5f, 8.5f, 12.5f, 12.5f, 2.5f); poly(v, {4.5f, 15.5f, 4.5f, 4.5f, 15.5f, 4.5f}, false); break;
        case ChevronUp: poly(v, {6, 15, 12, 9, 18, 15}, false); break;
        case ChevronDown: poly(v, {6, 9, 12, 15, 18, 9}, false); break;
        case ChevronLeft: poly(v, {15, 6, 9, 12, 15, 18}, false); break;
        case Record: circle(v, 12, 12, 8.5f); dot(v, 12, 12, 4); break;
        case Stop: rect(v, 6, 6, 12, 12, 2.5f); break;
        case Folder: poly(v, {3, 19, 3, 5, 9, 5, 11, 7.5f, 21, 7.5f, 21, 19}, true); break;
        case Close: line(v, 6.5f, 6.5f, 17.5f, 17.5f); line(v, 17.5f, 6.5f, 6.5f, 17.5f); break;
        case Minimize: line(v, 6, 12, 18, 12); break;
        case Check: poly(v, {5, 12.5f, 9.8f, 17.3f, 19, 7.5f}, false); break;
        case Refresh: {
            arc(v, 12, 12, 8, -60, 230);
            float a = -60 * k;
            head(v, 12 + 8 * std::cos(a), 12 + 8 * std::sin(a), -60 - 90);  // travelling anticlockwise at the start
            break;
        }
        case Timer: circle(v, 12, 13, 8); poly(v, {12, 9, 12, 13, 14.8f, 15}, false); line(v, 10, 2.8f, 14, 2.8f); break;
        case Play: poly(v, {8, 5, 19, 12, 8, 19}, true); break;
        case Pencil:
            poly(v, {16, 4.5f, 19.5f, 8, 8.5f, 19, 4.5f, 19.5f, 5, 15.5f}, true);
            line(v, 13.8f, 6.7f, 17.3f, 10.2f);
            break;
        case Info: circle(v, 12, 12, 9); line(v, 12, 11, 12, 16.5f); line(v, 12, 7.8f, 12, 7.8f); break;
        case Shield: poly(v, {12, 3, 19.5f, 5.8f, 19.5f, 11, 17.5f, 16, 12, 21, 6.5f, 16, 4.5f, 11, 4.5f, 5.8f}, true); break;
        case Power: arc(v, 12, 13, 7.5f, -50, 230); line(v, 12, 3.5f, 12, 11); break;
        case Home:
            poly(v, {3.5f, 11, 12, 3.5f, 20.5f, 11}, false);
            poly(v, {5.5f, 9.5f, 5.5f, 20, 18.5f, 20, 18.5f, 9.5f}, false);
            poly(v, {10, 20, 10, 14, 14, 14, 14, 20}, false);
            break;
        case Sun:
            circle(v, 12, 12, 4);
            for (int t = 0; t < 8; ++t) {
                float a = t * 45 * k;
                line(v, 12 + 7 * std::cos(a), 12 + 7 * std::sin(a), 12 + 9.5f * std::cos(a), 12 + 9.5f * std::sin(a));
            }
            break;
        case Wheel:
            circle(v, 12, 12, 9); circle(v, 12, 12, 2.5f);
            line(v, 9.5f, 12, 3, 12); line(v, 14.5f, 12, 21, 12); line(v, 12, 14.5f, 12, 21);
            break;
        case Gauge: arc(v, 12, 15, 8, 180, 360); line(v, 12, 15, 16, 10.5f); line(v, 4, 19, 20, 19); break;
        case Ban: circle(v, 12, 12, 8.5f); line(v, 6, 6, 18, 18); break;
        case Bolt: poly(v, {13, 2.5f, 5, 13.5f, 11.5f, 13.5f, 10.5f, 21.5f, 19, 10, 12.5f, 10}, true); break;
        case Search: circle(v, 10.5f, 10.5f, 6.5f); line(v, 15.3f, 15.3f, 20.5f, 20.5f); break;
        case Mark:  // Plume's mark: a single feather
            arc(v, 16, 8, 6, -135, 45);
            poly(v, {20.24f, 12.24f, 12.7f, 19.5f, 5.5f, 19.5f, 5.5f, 11.3f, 11.76f, 3.76f}, false);
            line(v, 16, 8, 2.5f, 21.5f); line(v, 17.5f, 15, 9, 15);
            break;
        case Monitor: rect(v, 2.5f, 4, 19, 13, 2); line(v, 8.5f, 20.5f, 15.5f, 20.5f); line(v, 12, 17, 12, 20.5f); break;
        case More: dot(v, 5.5f, 12, 1.6f); dot(v, 12, 12, 1.6f); dot(v, 18.5f, 12, 1.6f); break;
        case Battery: rect(v, 2.5f, 7, 17, 10, 2.5f); line(v, 21.5f, 10.5f, 21.5f, 13.5f); break;
        case Download: line(v, 12, 3.5f, 12, 15); poly(v, {7, 10, 12, 15, 17, 10}, false); line(v, 4.5f, 20, 19.5f, 20); break;
        case External:
            poly(v, {18, 13.5f, 18, 20, 4, 20, 4, 6, 10.5f, 6}, false);
            line(v, 11, 13, 20, 4); poly(v, {14, 4, 20, 4, 20, 10}, false);
            break;
        case Auto: {  // two arrows chasing each other (switches by itself)
            arc(v, 12, 12, 8, 200, 340);
            arc(v, 12, 12, 8, 20, 160);
            head(v, 12 + 8 * std::cos(340 * k), 12 + 8 * std::sin(340 * k), 340 + 90);
            head(v, 12 + 8 * std::cos(160 * k), 12 + 8 * std::sin(160 * k), 160 + 90);
            break;
        }
        default: break;
    }
    return v;
}

// Distance (grid units) from (x, y) to the centre line of one stroked primitive (dots: signed, negative inside).
inline float distance(const Prim& p, float x, float y) {
    auto seg = [](float px, float py, float ax, float ay, float bx, float by) {
        float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
        float t = l > 0 ? std::clamp(((px - ax) * dx + (py - ay) * dy) / l, 0.f, 1.f) : 0.f;
        float ex = ax + dx * t - px, ey = ay + dy * t - py;
        return std::sqrt(ex * ex + ey * ey);
    };
    switch (p.t) {
        case Prim::Line: return seg(x, y, p.a, p.b, p.c, p.d);
        case Prim::Circle: return std::fabs(std::hypot(x - p.a, y - p.b) - p.c);
        case Prim::Dot: return std::hypot(x - p.a, y - p.b) - p.c;
        case Prim::Arc: {
            const float k = 3.14159265f / 180.f;
            float ang = std::atan2(y - p.b, x - p.a) / k;
            float rel = std::fmod(ang - p.d + 720.f, 360.f);
            if (rel <= p.e - p.d) return std::fabs(std::hypot(x - p.a, y - p.b) - p.c);
            float e0 = std::hypot(x - (p.a + p.c * std::cos(p.d * k)), y - (p.b + p.c * std::sin(p.d * k)));
            float e1 = std::hypot(x - (p.a + p.c * std::cos(p.e * k)), y - (p.b + p.c * std::sin(p.e * k)));
            return std::min(e0, e1);
        }
        case Prim::Rect: {  // outline of a rounded rectangle
            float r = std::min({p.e, p.c * 0.5f, p.d * 0.5f});
            float cx = p.a + p.c * 0.5f, cy = p.b + p.d * 0.5f;
            float qx = std::fabs(x - cx) - (p.c * 0.5f - r), qy = std::fabs(y - cy) - (p.d * 0.5f - r);
            float out = std::hypot(std::max(qx, 0.f), std::max(qy, 0.f)) + std::min(std::max(qx, qy), 0.f) - r;
            return std::fabs(out);
        }
    }
    return 1e9f;
}

// Coverage (0..255) of a `px` x `px` icon, written row by row into `out` with `stride` bytes per row. The stroke is
// kStroke on the grid, never thinner than `minPx`, and rounded to whole device pixels; the icon is nudged by up to
// half a pixel so straight strokes through the middle of the grid land on whole pixels (crisp, not two grey rows).
inline void rasterize(Id id, int px, unsigned char* out, int stride, float minPx = 1.f) {
    std::vector<Prim> prims = shape(id);
    float sc = px / 24.f;
    float w = std::max(1.f, std::round(std::max(kStroke * sc, minPx)));
    float mid = 12 * sc, want = (int)w % 2 ? 0.5f : 0.f;
    float shift = want - (mid - std::floor(mid));
    if (shift < -0.5f) shift += 1.f;
    if (shift > 0.5f) shift -= 1.f;
    float half = w * 0.5f;
    for (int y = 0; y < px; ++y)
        for (int x = 0; x < px; ++x) {
            float gx = (x + 0.5f - shift) / sc, gy = (y + 0.5f - shift) / sc, cov = 0;
            for (const Prim& p : prims) {
                float d = distance(p, gx, gy) * sc;  // device pixels
                float c = p.t == Prim::Dot ? std::clamp(0.5f - d, 0.f, 1.f) : std::clamp(half + 0.5f - d, 0.f, 1.f);
                cov = std::max(cov, c);
            }
            out[y * stride + x] = (unsigned char)std::lround(cov * 255);
        }
}

}  // namespace icons
