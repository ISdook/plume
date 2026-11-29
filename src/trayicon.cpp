// Draws the battery-percentage tray icon: the number, colored by level, with a thin level bar,
// and a lightning bolt on the right of the number while the device is charging.
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>

// Lightning bolt outline in a unit box (x right, y down). It gets the icon's full height.
static const float kBolt[][2] = {{0.45f, 0.00f}, {1.00f, 0.00f}, {0.62f, 0.42f}, {1.00f, 0.42f},
                                 {0.18f, 1.00f}, {0.38f, 0.56f}, {0.00f, 0.56f}};

static bool inBolt(float x, float y) {  // even-odd test
    bool in = false;
    const int n = sizeof(kBolt) / sizeof(kBolt[0]);
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float xi = kBolt[i][0], yi = kBolt[i][1], xj = kBolt[j][0], yj = kBolt[j][1];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) in = !in;
    }
    return in;
}

static uint32_t argb(float a, COLORREF c) {
    return ((uint32_t)(std::clamp(a, 0.f, 1.f) * 255 + 0.5f) << 24) | ((uint32_t)GetRValue(c) << 16) |
           ((uint32_t)GetGValue(c) << 8) | GetBValue(c);
}

static void fillRect(uint32_t* px, int size, int x, int y, int w, int h, uint32_t c) {
    for (int yy = std::max(0, y); yy < std::min(size, y + h); ++yy)
        for (int xx = std::max(0, x); xx < std::min(size, x + w); ++xx) px[yy * size + xx] = c;
}

// Pixel-sharp block digit (seven-segment style) in a w x h cell, stroke s.
static void drawDigit(uint32_t* px, int size, int x, int y, int w, int h, int s, char d, uint32_t c) {
    int my = (h - s) / 2;
    if (d == '1') {
        int f = std::max(1, s / 2), off = (w - s - f + 1) / 2;
        fillRect(px, size, x + off, y, f, s, c);         // flag
        fillRect(px, size, x + off + f, y, s, h, c);     // stem
        return;
    }
    static const char* seg[10] = {"TBlLrR", "", "TrMLB", "TMBrR", "lMrR", "TlMRB", "TlLMRB", "TrR", "TMBlLrR", "TlrRMB"};
    for (const char* p = seg[d - '0']; *p; ++p) switch (*p) {
            case 'T': fillRect(px, size, x, y, w, s, c); break;                       // top bar
            case 'M': fillRect(px, size, x, y + my, w, s, c); break;                  // middle bar
            case 'B': fillRect(px, size, x, y + h - s, w, s, c); break;               // bottom bar
            case 'l': fillRect(px, size, x, y, s, my + s, c); break;                  // left, upper half
            case 'L': fillRect(px, size, x, y + my, s, h - my, c); break;             // left, lower half
            case 'r': fillRect(px, size, x + w - s, y, s, my + s, c); break;          // right, upper half
            case 'R': fillRect(px, size, x + w - s, y + my, s, h - my, c); break;     // right, lower half
        }
}

// Charging: big block digits filling the height with a full-height bolt on their right.
// At 100% there's no room for three digits and a bolt, so "100" fills the icon in the bolt's color.
static void drawCharging(uint32_t* px, int size, int pct, COLORREF text, COLORREF bolt) {
    std::string txt = std::to_string(pct);
    int n = (int)txt.size();
    int sp = std::max(1, (int)std::lround(size / 20.0));
    int m = std::max(1, (int)std::lround(size / 16.0));
    int dh = size - 2 * m;
    if (n >= 3) {
        int s = std::max(2, size / 10), f = std::max(1, s / 2), w1 = s + f;
        int dw = std::min((size - w1 - 2 * sp) / 2, (int)std::lround(dh * 0.62));
        if ((dh - 3 * s) % 2) --dh;
        int x = (size - (w1 + 2 * sp + 2 * dw)) / 2, y = (size - dh) / 2;
        drawDigit(px, size, x, y, w1, dh, s, '1', argb(1, bolt));
        drawDigit(px, size, x + w1 + sp, y, dw, dh, s, '0', argb(1, bolt));
        drawDigit(px, size, x + w1 + 2 * sp + dw, y, dw, dh, s, '0', argb(1, bolt));
        return;
    }
    int boltW = std::max(5, (int)std::lround(size * 0.32));
    int avail = size - boltW - (size < 24 ? 0 : 1);
    int dw = std::min((avail - (n - 1) * sp) / n, (int)std::lround(dh * 0.62));
    int s = std::max(2, dw / 3);  // keeps the holes in 0/6/8/9 open
    if ((dh - 3 * s) % 2) --dh;
    int x0 = (avail - (n * dw + (n - 1) * sp)) / 2, y0 = (size - dh) / 2;
    for (int i = 0; i < n; ++i) drawDigit(px, size, x0 + i * (dw + sp), y0, dw, dh, s, txt[i], argb(1, text));

    // bolt: 8x8 samples per pixel, laid over anything under its soft edge
    const int N = 8;
    int bx = size - boltW;
    for (int y = 0; y < size; ++y)
        for (int x = std::max(0, bx - 1); x < size; ++x) {
            int hits = 0;
            for (int j = 0; j < N; ++j)
                for (int i = 0; i < N; ++i) hits += inBolt((x + (i + 0.5f) / N - bx) / boltW, (y + (j + 0.5f) / N) / size);
            float a = std::min(1.f, hits / (float)(N * N) * 1.25f);
            if (a < 0.03f) continue;
            uint32_t old = px[y * size + x];
            float under = (old >> 24) / 255.f, outA = a + under * (1 - a);
            auto mix = [&](int top, int low) { return (uint32_t)((top * a + low * under * (1 - a)) / outA + 0.5f); };
            px[y * size + x] = ((uint32_t)(outA * 255 + 0.5f) << 24) | (mix(GetRValue(bolt), (old >> 16) & 0xFF) << 16) |
                               (mix(GetGValue(bolt), (old >> 8) & 0xFF) << 8) | mix(GetBValue(bolt), old & 0xFF);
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
        drawCharging(px, size, pct, text, bolt);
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
    // 3) level bar at the bottom (not while charging: the bolt says it, the digits get the height)
    int y0 = charging ? size : size - barH;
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
