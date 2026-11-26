// Draws the battery-percentage tray icon: the number, colored by level, with a thin level bar.
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include <algorithm>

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

    // 1) render the digits white-on-black to get anti-aliased coverage
    int barH = std::max(2, size / 8);
    std::wstring txt = std::to_wstring(pct);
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
    auto* px = (uint32_t*)bits;
    for (int i = 0; i < size * size; ++i) {
        uint32_t p = px[i];
        int cov = std::max({(int)(p & 0xFF), (int)((p >> 8) & 0xFF), (int)((p >> 16) & 0xFF)});
        px[i] = cov ? ((uint32_t)cov << 24) | ((uint32_t)GetRValue(text) << 16) | ((uint32_t)GetGValue(text) << 8) | GetBValue(text) : 0;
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
