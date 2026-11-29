// Draws the battery-percentage tray icon: the number, colored by level, with a thin level bar,
// and a lightning bolt on the right of the number while the device is charging.
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>

// Lightning bolt outline in a unit box (x right, y down), chunky so it reads at 16 px.
static const float kBolt[][2] = {{0.58f, 0.00f}, {0.00f, 0.60f}, {0.42f, 0.60f}, {0.26f, 1.00f},
                                 {1.00f, 0.36f}, {0.58f, 0.36f}, {0.82f, 0.00f}};

static bool inBolt(float x, float y) {  // even-odd test
    bool in = false;
    const int n = sizeof(kBolt) / sizeof(kBolt[0]);
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float xi = kBolt[i][0], yi = kBolt[i][1], xj = kBolt[j][0], yj = kBolt[j][1];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) in = !in;
    }
    return in;
}

// The digits drawn big (white on black), cropped to their ink: coverage 0..1.
struct Ink {
    int w = 0, h = 0;
    std::vector<float> a;
    float at(float x, float y) const {  // bilinear, 0 outside
        int x0 = (int)std::floor(x), y0 = (int)std::floor(y);
        float fx = x - x0, fy = y - y0;
        auto px = [&](int X, int Y) { return (X < 0 || Y < 0 || X >= w || Y >= h) ? 0.f : a[Y * w + X]; };
        return (px(x0, y0) * (1 - fx) + px(x0 + 1, y0) * fx) * (1 - fy) + (px(x0, y0 + 1) * (1 - fx) + px(x0 + 1, y0 + 1) * fx) * fy;
    }
};

static Ink renderInk(const std::wstring& txt, int fontPx) {
    Ink k;
    int W = fontPx * ((int)txt.size() + 1), H = fontPx * 2;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!bmp) {
        DeleteDC(dc);
        return k;
    }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    memset(bits, 0, (size_t)W * H * 4);
    HFONT font = CreateFontW(-fontPx, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                             ANTIALIASED_QUALITY, VARIABLE_PITCH, L"Segoe UI");
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    TextOutW(dc, fontPx / 2, fontPx / 3, txt.c_str(), (int)txt.size());
    GdiFlush();
    auto* px = (uint32_t*)bits;
    int x0 = W, y0 = H, x1 = -1, y1 = -1;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            if (px[y * W + x] & 0xFFFFFF) x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    if (x1 >= x0) {
        k.w = x1 - x0 + 1, k.h = y1 - y0 + 1;
        k.a.resize((size_t)k.w * k.h);
        for (int y = 0; y < k.h; ++y)
            for (int x = 0; x < k.w; ++x) {
                uint32_t p = px[(y + y0) * W + x + x0];
                k.a[y * k.w + x] = std::max({(int)(p & 0xFF), (int)((p >> 8) & 0xFF), (int)((p >> 16) & 0xFF)}) / 255.f;
            }
    }
    SelectObject(dc, oldFont);
    DeleteObject(font);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    return k;
}

static uint32_t argb(float a, COLORREF c) {
    return ((uint32_t)(std::clamp(a, 0.f, 1.f) * 255 + 0.5f) << 24) | ((uint32_t)GetRValue(c) << 16) |
           ((uint32_t)GetGValue(c) << 8) | GetBValue(c);
}

// Charging: the number (drawn 4x big and scaled down smoothly) on the left, a bolt on the right.
static void drawCharging(uint32_t* px, int size, int barH, const std::wstring& txt, COLORREF text, COLORREF bolt) {
    int areaH = size - barH;
    int boltW = std::max(6, (int)(size * 0.36f + 0.5f));
    int gap = std::max(1, size / 16);
    float availW = (float)(size - boltW - gap);
    Ink k = renderInk(txt, size * 4);
    if (k.w && k.h) {
        float inkH = areaH * (txt.size() >= 3 ? 0.62f : 0.80f);
        float sy = inkH / k.h, sx = std::min(sy, availW / k.w);  // squeeze only if it doesn't fit
        float ox = (availW - k.w * sx) / 2, oy = (areaH - inkH) / 2;
        const int N = 6;
        for (int y = 0; y < areaH; ++y)
            for (int x = 0; x < (int)availW + 1 && x < size; ++x) {
                float cov = 0;
                for (int j = 0; j < N; ++j)
                    for (int i = 0; i < N; ++i)
                        cov += k.at((x + (i + 0.5f) / N - ox) / sx - 0.5f, (y + (j + 0.5f) / N - oy) / sy - 0.5f);
                cov = std::min(1.f, cov / (N * N) * 1.15f);
                if (cov > 0.01f) px[y * size + x] = argb(cov, text);
            }
    }
    float bx = (float)(size - boltW), by = areaH * 0.03f, bh = areaH * 0.94f;
    const int N = 6;
    for (int y = 0; y < areaH; ++y)
        for (int x = (int)bx - 1; x < size; ++x) {
            if (x < 0) continue;
            int hits = 0;
            for (int j = 0; j < N; ++j)
                for (int i = 0; i < N; ++i) hits += inBolt((x + (i + 0.5f) / N - bx) / boltW, (y + (j + 0.5f) / N - by) / bh);
            if (hits) px[y * size + x] = argb(hits / (float)(N * N), bolt);
        }
}

// Windows' taskbar uses light or dark colors: pick a text color that stays readable.
bool taskbarIsLight() {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        return v != 0;
    return false;
}

HICON makeBatteryIcon(int pct, bool charging, bool lightTaskbar, int size) {
    pct = std::clamp(pct, 0, 100);
    // level color (RGB)
    COLORREF level;
    if (charging) level = RGB(34, 211, 238);        // cyan
    else if (pct <= 15) level = RGB(248, 113, 113);  // red
    else if (pct <= 30) level = RGB(251, 191, 36);   // amber
    else level = RGB(52, 211, 153);                  // green
    COLORREF text = (pct <= 15 && !charging) ? level : (lightTaskbar ? RGB(20, 20, 24) : RGB(246, 246, 248));

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP color = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    HGDIOBJ oldBmp = SelectObject(dc, color);
    memset(bits, 0, size * size * 4);

    int barH = std::max(2, size / 8);
    std::wstring txt = std::to_wstring(pct);
    auto* px = (uint32_t*)bits;
    if (charging) {
        COLORREF bolt = lightTaskbar ? RGB(8, 145, 178) : RGB(34, 211, 238);  // cyan, darker on a light taskbar
        drawCharging(px, size, barH, txt, text, bolt);
    } else {
        // 1) render the digits white-on-black to get anti-aliased coverage
        int fontH = txt.size() >= 3 ? (int)(size * 0.62) : (int)(size * 0.86);
        HFONT font = CreateFontW(-fontH, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 ANTIALIASED_QUALITY, VARIABLE_PITCH, txt.size() >= 3 ? L"Segoe UI Semibold" : L"Segoe UI");
        HGDIOBJ oldFont = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        // squeeze wide numbers horizontally so "100" still fits
        SIZE ts{};
        GetTextExtentPoint32W(dc, txt.c_str(), (int)txt.size(), &ts);
        if (ts.cx > size) {
            SelectObject(dc, oldFont);
            DeleteObject(font);
            int w = (int)(size * 0.9 / txt.size());
            font = CreateFontW(-fontH, std::max(1, w), 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                               CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH, L"Segoe UI");
            oldFont = SelectObject(dc, font);
        }
        RECT rc = {-1, -1, size + 1, size - barH + 1};
        DrawTextW(dc, txt.c_str(), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        SelectObject(dc, oldFont);
        DeleteObject(font);
        GdiFlush();

        // 2) turn coverage into alpha and color the pixels
        for (int i = 0; i < size * size; ++i) {
            uint32_t p = px[i];
            int cov = std::max({(int)(p & 0xFF), (int)((p >> 8) & 0xFF), (int)((p >> 16) & 0xFF)});
            px[i] = cov ? ((uint32_t)cov << 24) | ((uint32_t)GetRValue(text) << 16) | ((uint32_t)GetGValue(text) << 8) | GetBValue(text) : 0;
        }
    }
    // 3) level bar at the bottom
    int y0 = size - barH;
    int fill = (int)((size - 2) * pct / 100.0 + 0.5);
    for (int y = y0; y < size; ++y)
        for (int x = 1; x < size - 1; ++x) {
            bool on = (x - 1) < fill;
            uint32_t c = on ? (0xFFu << 24) | ((uint32_t)GetRValue(level) << 16) | ((uint32_t)GetGValue(level) << 8) | GetBValue(level)
                            : (lightTaskbar ? 0x50000000u : 0x55FFFFFFu);
            px[y * size + x] = c;
        }

    SelectObject(dc, oldBmp);
    DeleteDC(dc);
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
