// Renders tray icons onto a dark and a light "taskbar" strip and saves a BMP to look at.
#include <windows.h>
#include <cstdio>
#include <vector>
HICON makeBatteryIcon(int pct, bool charging, bool lightTaskbar, int size);
int main() {
    const int sizes[] = {16, 20, 24, 32};
    const int vals[] = {100, 85, 50, 27, 9, 64};
    const bool chg[] = {false, false, false, false, false, true};
    int cell = 40, W = cell * 6, H = cell * 4 * 2;
    HDC scr = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(scr);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
    void* bits;
    HBITMAP bmp = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    SelectObject(dc, bmp);
    for (int theme = 0; theme < 2; ++theme) {
        RECT r = {0, theme * H / 2, W, (theme + 1) * H / 2};
        HBRUSH b = CreateSolidBrush(theme ? RGB(238, 238, 238) : RGB(32, 32, 32));
        FillRect(dc, &r, b);
        DeleteObject(b);
        for (int si = 0; si < 4; ++si)
            for (int vi = 0; vi < 6; ++vi) {
                HICON ic = makeBatteryIcon(vals[vi], chg[vi], theme == 1, sizes[si]);
                DrawIconEx(dc, vi * cell + (cell - sizes[si]) / 2, theme * H / 2 + si * cell + (cell - sizes[si]) / 2, ic,
                           sizes[si], sizes[si], 0, nullptr, DI_NORMAL);
                DestroyIcon(ic);
            }
    }
    GdiFlush();
    FILE* f = fopen("icons.bmp", "wb");
    BITMAPFILEHEADER fh{0x4D42, (DWORD)(sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) + W * H * 4), 0, 0,
                        sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER)};
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f);
    fwrite(bits, W * H * 4, 1, f);
    fclose(f);
    return 0;
}
