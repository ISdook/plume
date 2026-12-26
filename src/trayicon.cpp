// Draws the battery tray icon: a gauge (a ring open at the bottom) filled to the battery level, the number inside,
// and a bolt in the gap while the device is charging. A cable mouse has no battery: its gauge holds a mouse.
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>

namespace {

struct Pt { float x, y; };  // in icon units: 0..1, y down

// Lightning bolt in the gap at the bottom of the gauge.
const Pt kBolt[] = {{0.515f, 0.640f}, {0.650f, 0.640f}, {0.548f, 0.784f}, {0.644f, 0.784f},
                    {0.416f, 1.000f}, {0.470f, 0.842f}, {0.365f, 0.842f}};

float segDist(Pt p, Pt a, Pt b) {
    float dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
    float t = len > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / len, 0.f, 1.f) : 0.f;
    return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
}

bool inBolt(Pt p) {  // even-odd test
    bool in = false;
    const int n = sizeof(kBolt) / sizeof(kBolt[0]);
    for (int i = 0, j = n - 1; i < n; j = i++) {
        const Pt &a = kBolt[i], &b = kBolt[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

float boltEdge(Pt p) {
    float d = 1.f;
    const int n = sizeof(kBolt) / sizeof(kBolt[0]);
    for (int i = 0, j = n - 1; i < n; j = i++) d = std::min(d, segDist(p, kBolt[i], kBolt[j]));
    return d;
}

// The gauge: 270 degrees open at the bottom, with round ends. `frac` of it from the lower left, clockwise.
bool inGauge(Pt p, float frac) {
    if (frac <= 0) return false;
    const float r = 0.443f, half = 0.057f, pi = 3.14159265f;
    float x = p.x - 0.5f, y = p.y - 0.5f;
    float a = std::atan2(y, x) * 180 / pi - 135;  // 0 at the gauge's start
    while (a < 0) a += 360;
    float sweep = 270 * std::min(1.f, frac);
    if (a <= sweep) return std::fabs(std::hypot(x, y) - r) <= half;
    for (float end : {135.f, 135.f + sweep})
        if (std::hypot(x - r * std::cos(end * pi / 180), y - r * std::sin(end * pi / 180)) <= half) return true;
    return false;
}

// The mouse of a cable mouse, drawn in a box in the middle of the gauge.
const float kBox = 0.64f, kBoxX = 0.18f, kBoxY = 0.17f;
Pt toBox(Pt p) { return {(p.x - kBoxX) / kBox, (p.y - kBoxY) / kBox}; }

float roundRect(Pt p, float x0, float y0, float x1, float y1, float r) {  // signed distance
    float qx = std::fabs(p.x - (x0 + x1) / 2) - (x1 - x0) / 2 + r, qy = std::fabs(p.y - (y0 + y1) / 2) - (y1 - y0) / 2 + r;
    return std::hypot(std::max(qx, 0.f), std::max(qy, 0.f)) + std::min(std::max(qx, qy), 0.f) - r;
}

bool inMouse(Pt at) {
    Pt p = toBox(at);
    float d = roundRect(p, 0.23f, 0.34f, 0.77f, 0.99f, 0.27f);
    return (d <= 0 && d >= -0.1f) || segDist(p, {0.5f, 0.40f}, {0.5f, 0.58f}) <= 0.05f;
}

bool inCable(Pt at) {
    Pt p = toBox(at);
    const Pt line[] = {{0.5f, 0.31f}, {0.5f, 0.23f}, {0.62f, 0.17f}, {0.70f, 0.09f}, {0.70f, 0.02f}};
    for (int i = 0; i < 4; ++i)
        if (segDist(p, line[i], line[i + 1]) <= 0.052f) return true;
    return false;
}

// Lays colour `c` at opacity `a` over a straight-alpha ARGB pixel.
void over(uint32_t& px, COLORREF c, float a) {
    if (a <= 0) return;
    float under = (px >> 24) / 255.f, out = a + under * (1 - a);
    auto mix = [&](int top, int low) { return (uint32_t)((top * a + low * under * (1 - a)) / out + 0.5f); };
    px = ((uint32_t)(out * 255 + 0.5f) << 24) | (mix(GetRValue(c), (px >> 16) & 255) << 16) |
         (mix(GetGValue(c), (px >> 8) & 255) << 8) | mix(GetBValue(c), px & 255);
}

// Fills the shape `in` with 8x8 samples per pixel.
template <class F> void paint(uint32_t* px, int size, COLORREF c, float alpha, F in) {
    const int N = 8;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            int hits = 0;
            for (int j = 0; j < N; ++j)
                for (int i = 0; i < N; ++i) hits += in(Pt{(x + (i + 0.5f) / N) / size, (y + (j + 0.5f) / N) / size});
            if (hits) over(px[y * size + x], c, alpha * hits / (N * N));
        }
}

// The battery number, its ink centred in the gauge. GDI draws it white on black into `dib` for its coverage.
void drawNumber(uint32_t* px, int size, int pct, COLORREF c, HDC dc, uint32_t* dib) {
    std::wstring txt = std::to_wstring(pct);
    bool three = txt.size() >= 3;
    int fontH = std::max(7, (int)std::lround(size * (three ? 0.50 : 0.64)));
    float maxW = size * (three ? 0.72f : 0.70f);
    int width = 0;  // 0: the font's own
    RECT ink{};
    for (int pass = 0; pass < 2; ++pass) {
        memset(dib, 0, (size_t)size * size * 4);
        HFONT font = CreateFontW(-fontH, width, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH, L"Segoe UI");
        HGDIOBJ old = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        TEXTMETRICW tm{};
        GetTextMetricsW(dc, &tm);
        RECT rc = {-size, 0, 2 * size, size};
        DrawTextW(dc, txt.c_str(), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        SelectObject(dc, old);
        DeleteObject(font);
        GdiFlush();
        ink = {size, size, 0, 0};
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                if ((dib[y * size + x] & 255) > 40) {
                    ink.left = std::min<LONG>(ink.left, x), ink.right = std::max<LONG>(ink.right, x + 1);
                    ink.top = std::min<LONG>(ink.top, y), ink.bottom = std::max<LONG>(ink.bottom, y + 1);
                }
        if (ink.right - ink.left <= maxW) break;
        width = std::max(1, (int)(tm.tmAveCharWidth * maxW / (ink.right - ink.left)));
    }
    if (ink.right <= ink.left) return;
    int dx = (int)std::lround(size * 0.5f - (ink.left + ink.right) / 2.f);
    int dy = (int)std::lround(size * 0.48f - (ink.top + ink.bottom) / 2.f);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            int sx = x - dx, sy = y - dy;
            if (sx >= 0 && sy >= 0 && sx < size && sy < size) over(px[y * size + x], c, (dib[sy * size + sx] & 255) / 255.f);
        }
}

}  // namespace

// Windows' taskbar uses light or dark colors: pick a text color that stays readable.
bool taskbarIsLight() {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        return v != 0;
    return false;
}

// pct < 0: a cable mouse, which has no battery.
HICON makeBatteryIcon(int pct, bool charging, bool lightTaskbar, int size) {
    bool cable = pct < 0;
    pct = std::clamp(pct, 0, 100);
    bool light = lightTaskbar;
    COLORREF cyan = light ? RGB(8, 145, 178) : RGB(34, 211, 238);
    COLORREF level = charging    ? cyan
                     : pct <= 15 ? (light ? RGB(220, 38, 38) : RGB(248, 113, 113))
                     : pct <= 30 ? (light ? RGB(217, 119, 6) : RGB(251, 191, 36))
                                 : (light ? RGB(5, 150, 105) : RGB(52, 211, 153));
    COLORREF text = light ? RGB(20, 20, 24) : RGB(246, 246, 248);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr, *textBits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP color = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HBITMAP scratch = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &textBits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    HGDIOBJ oldBmp = SelectObject(dc, scratch);
    auto* px = (uint32_t*)bits;
    memset(px, 0, (size_t)size * size * 4);

    if (cable) {
        COLORREF ring = light ? RGB(100, 106, 118) : RGB(200, 205, 215);
        paint(px, size, ring, 1, [](Pt p) { return inGauge(p, 1); });
        paint(px, size, text, 1, inMouse);
        paint(px, size, cyan, 1, inCable);
    } else {
        paint(px, size, light ? RGB(0, 0, 0) : RGB(255, 255, 255), 0.25f, [](Pt p) { return inGauge(p, 1); });
        float frac = pct / 100.f;
        paint(px, size, level, 1, [frac](Pt p) { return inGauge(p, frac); });
        drawNumber(px, size, pct, text, dc, (uint32_t*)textBits);
        if (charging) {
            paint(px, size, light ? RGB(255, 255, 255) : RGB(14, 20, 24), 1, [](Pt p) { return boltEdge(p) <= 0.045f; });
            paint(px, size, light ? RGB(202, 138, 4) : RGB(255, 214, 10), 1, inBolt);
        }
    }

    SelectObject(dc, oldBmp);
    DeleteDC(dc);
    DeleteObject(scratch);
    std::vector<uint8_t> zeros(((size + 15) / 16) * 2 * size, 0);  // all-zero AND mask: alpha decides
    HBITMAP mask = CreateBitmap(size, size, 1, 1, zeros.data());
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = color;
    ii.hbmMask = mask;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return icon;
}
