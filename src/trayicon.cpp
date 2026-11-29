// Draws the battery-percentage tray icon: the number, colored by level, with a thin level bar,
// and a lightning bolt on the right of the number while the device is charging.
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include <algorithm>

// Lightning bolt outline in a unit box (x right, y down).
static const float kBolt[][2] = {{0.56f, 0.00f}, {0.06f, 0.58f}, {0.45f, 0.58f}, {0.30f, 1.00f},
                                 {0.94f, 0.38f}, {0.55f, 0.38f}, {0.82f, 0.00f}};

static bool inBolt(float x, float y) {  // even-odd test
    bool in = false;
    const int n = sizeof(kBolt) / sizeof(kBolt[0]);
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float xi = kBolt[i][0], yi = kBolt[i][1], xj = kBolt[j][0], yj = kBolt[j][1];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) in = !in;
    }
    return in;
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

    // while charging the number shares the width with a bolt on its right
    int barH = std::max(2, size / 8);
    int boltW = charging ? std::max(5, (int)(size * 0.34f + 0.5f)) : 0;
    int textW = size - boltW;

    // 1) render the digits white-on-black to get anti-aliased coverage
    std::wstring txt = std::to_wstring(pct);
    int fontH = txt.size() >= 3 ? (int)(size * (charging ? 0.56 : 0.62)) : (int)(size * (charging ? 0.80 : 0.86));
    HFONT font = CreateFontW(-fontH, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                             ANTIALIASED_QUALITY, VARIABLE_PITCH, txt.size() >= 3 ? L"Segoe UI Semibold" : L"Segoe UI");
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    // squeeze wide numbers horizontally so "100" (or the number next to the bolt) still fits
    SIZE ts{};
    GetTextExtentPoint32W(dc, txt.c_str(), (int)txt.size(), &ts);
    int maxW = charging ? textW + 1 : size;
    for (int w = (int)(textW * (charging ? 1.0 : 0.9) / txt.size()); ts.cx > maxW && w >= 1; --w) {
        SelectObject(dc, oldFont);
        DeleteObject(font);
        font = CreateFontW(-fontH, w, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           ANTIALIASED_QUALITY, VARIABLE_PITCH, L"Segoe UI");
        oldFont = SelectObject(dc, font);
        GetTextExtentPoint32W(dc, txt.c_str(), (int)txt.size(), &ts);
        if (!charging) break;  // the plain icon keeps its old one-step squeeze
    }
    RECT rc = {-1, -1, textW + 1, size - barH + 1};
    DrawTextW(dc, txt.c_str(), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    SelectObject(dc, oldFont);
    DeleteObject(font);
    GdiFlush();

    // 2) turn coverage into alpha and color the pixels
    auto* px = (uint32_t*)bits;
    for (int i = 0; i < size * size; ++i) {
        uint32_t p = px[i];
        int cov = std::max({(int)(p & 0xFF), (int)((p >> 8) & 0xFF), (int)((p >> 16) & 0xFF)});
        px[i] = cov ? ((uint32_t)cov << 24) | ((uint32_t)GetRValue(text) << 16) | ((uint32_t)GetGValue(text) << 8) | GetBValue(text) : 0;
    }
    // 2b) the bolt: 4x4 samples per pixel for smooth edges, laid over the digits
    if (charging) {
        COLORREF bolt = lightTaskbar ? RGB(8, 145, 178) : RGB(34, 211, 238);  // cyan, darker on a light taskbar
        float bx = (float)textW, bw = (float)boltW;
        float by = (size - barH) * 0.06f, bh = (size - barH) * 0.88f;
        for (int y = 0; y < size - barH; ++y)
            for (int x = textW - 1; x < size; ++x) {
                if (x < 0) continue;
                int hits = 0;
                for (int sy = 0; sy < 4; ++sy)
                    for (int sx = 0; sx < 4; ++sx)
                        hits += inBolt((x + (sx + 0.5f) / 4 - bx) / bw, (y + (sy + 0.5f) / 4 - by) / bh);
                if (!hits) continue;
                float a = hits / 16.f, under = (px[y * size + x] >> 24) / 255.f;
                float outA = a + under * (1 - a);
                auto mix = [&](int top, int low) { return (int)((top * a + low * under * (1 - a)) / outA + 0.5f); };
                uint32_t old = px[y * size + x];
                px[y * size + x] = ((uint32_t)(outA * 255 + 0.5f) << 24) |
                                   ((uint32_t)mix(GetRValue(bolt), (old >> 16) & 0xFF) << 16) |
                                   ((uint32_t)mix(GetGValue(bolt), (old >> 8) & 0xFF) << 8) |
                                   (uint32_t)mix(GetBValue(bolt), old & 0xFF);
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
