// Test helper: a window whose title shows how many left clicks it received.
#include <windows.h>
#include <cstdio>
static int g_clicks = 0;
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_LBUTTONDOWN) {
        ++g_clicks;
        char t[64];
        snprintf(t, sizeof t, "clicks=%d", g_clicks);
        SetWindowTextA(h, t);
        return 0;
    }
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(h, m, w, l);
}
int WINAPI WinMain(HINSTANCE i, HINSTANCE, LPSTR, int) {
    WNDCLASSA wc{}; wc.lpfnWndProc = proc; wc.hInstance = i; wc.lpszClassName = "cc"; wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassA(&wc);
    HWND h = CreateWindowA("cc", "clicks=0", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 1300, 700, 280, 220, nullptr, nullptr, i, nullptr);
    SetForegroundWindow(h);
    MSG msg; while (GetMessageA(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    return 0;
}
