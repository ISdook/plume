// Input hooks (side / middle buttons, macro recorder) and game detection (foreground app).
#include "app.h"
#include <thread>
#include <algorithm>
#include <tlhelp32.h>
#include <cwctype>
#include <cstring>

namespace hooks {

// ================= mouse buttons =================
static DWORD g_inputTid = 0;
static std::thread g_inputThread;
static HHOOK g_mouseHook = nullptr, g_kbHook = nullptr;
static bool g_swallowed[BTN_HOOK_COUNT] = {};

static LRESULT CALLBACK mouseProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        auto* m = (MSLLHOOKSTRUCT*)lp;
        if (!(m->flags & LLMHF_INJECTED)) {  // ignore our own SendInput
            int btn = -1;
            bool down = false;
            switch (wp) {
                case WM_MBUTTONDOWN: btn = BTN_MIDDLE; down = true; break;
                case WM_MBUTTONUP: btn = BTN_MIDDLE; break;
                case WM_XBUTTONDOWN:
                case WM_XBUTTONUP:
                    btn = HIWORD(m->mouseData) == XBUTTON1 ? BTN_BACK : BTN_FORWARD;
                    down = wp == WM_XBUTTONDOWN;
                    break;
            }
            if (btn >= 0) {
                if (down) {
                    Binding b = app::unpackBinding(app::hookBind[btn].load(std::memory_order_relaxed));
                    if (b.act != Act::Default) {
                        g_swallowed[btn] = true;
                        actions::buttonEvent(btn, true);
                        return 1;
                    }
                } else if (g_swallowed[btn]) {
                    g_swallowed[btn] = false;
                    actions::buttonEvent(btn, false);
                    return 1;
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

// ================= macro recorder =================
static std::mutex g_recMx;
static std::vector<Step> g_rec;
static std::atomic<bool> g_recording{false};
static double g_lastEvent = 0;
static bool g_keyDown[256] = {};

static double tickMs() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart * 1000.0 / f.QuadPart;
}

static void recordEvent(StepKind k, int value) {
    double t = tickMs();
    std::lock_guard<std::mutex> lk(g_recMx);
    if (!g_rec.empty() || g_lastEvent > 0) {
        int gap = (int)(t - g_lastEvent + 0.5);
        if (!g_rec.empty() && gap > 0) g_rec.push_back({StepKind::Delay, std::min(gap, 60000)});
    }
    g_lastEvent = t;
    g_rec.push_back({k, value});
}

static bool g_winSwallowed[2] = {};  // left / right Windows key: its press was blocked, so block its release too

static LRESULT CALLBACK kbProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        // game mode: the Windows key does nothing (so it can't throw you out of a game). Only a release whose
        // press was blocked is blocked too: a Win key already held when the lock came on must still come up,
        // or Windows thinks it's stuck down.
        auto* k = (KBDLLHOOKSTRUCT*)lp;
        if ((k->vkCode == VK_LWIN || k->vkCode == VK_RWIN) && !(k->flags & LLKHF_INJECTED)) {
            int side = k->vkCode == VK_RWIN;
            bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
            if (down) {
                g_winSwallowed[side] = app::winLock && !g_recording;
                if (g_winSwallowed[side]) return 1;
            }
            if (!down && g_winSwallowed[side]) {
                g_winSwallowed[side] = false;
                return 1;
            }
        }
    }
    if (code == HC_ACTION && g_recording) {
        auto* k = (KBDLLHOOKSTRUCT*)lp;
        if (!(k->flags & LLKHF_INJECTED) && k->vkCode < 256) {
            bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
            int vk = (int)k->vkCode;
            bool changed;
            {
                std::lock_guard<std::mutex> lk(g_recMx);  // takeRecording() reads g_keyDown from the UI thread
                changed = g_keyDown[vk] != down;
                g_keyDown[vk] = down;
            }
            if (changed) recordEvent(down ? StepKind::KeyDown : StepKind::KeyUp, vk);
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

enum { MSG_REC_START = WM_APP + 1, MSG_REC_STOP, MSG_QUIT, MSG_HOTKEYS };

// ================= macro start/stop keys (RegisterHotKey: works in every app, even games) =================
static std::mutex g_hkMx;
static std::vector<Hotkey> g_hkWant, g_hkActive;
static std::vector<int> g_hkTaken;  // macro ids whose key another app owns
static bool g_hkSuspended = false;
// "while held" macros started by their key, each watched until its key goes up (one shared 15 ms timer)
struct HeldKey {
    int macro, vk;
};
static std::vector<HeldKey> g_held;
static UINT_PTR g_heldTimer = 0;

static void applyHotkeys() {
    for (size_t i = 0; i < g_hkActive.size(); ++i) UnregisterHotKey(nullptr, (int)i + 1);
    std::lock_guard<std::mutex> lk(g_hkMx);
    g_hkActive.clear();
    g_hkTaken.clear();
    if (g_hkSuspended) return;
    for (auto& k : g_hkWant) {
        UINT mods = MOD_NOREPEAT;
        if (k.mods & MOD_CTRL_) mods |= MOD_CONTROL;
        if (k.mods & MOD_SHIFT_) mods |= MOD_SHIFT;
        if (k.mods & MOD_ALT_) mods |= MOD_ALT;
        if (k.mods & MOD_WIN_) mods |= MOD_WIN;
        g_hkActive.push_back(k);
        if (!RegisterHotKey(nullptr, (int)g_hkActive.size(), mods, (UINT)k.vk)) g_hkTaken.push_back(k.macroId);
    }
}

void setHotkeys(const std::vector<Hotkey>& keys) {
    {
        std::lock_guard<std::mutex> lk(g_hkMx);
        if (keys == g_hkWant) return;
        g_hkWant = keys;
    }
    PostThreadMessageW(g_inputTid, MSG_HOTKEYS, 0, 0);
}
void suspendHotkeys(bool on) {
    {
        std::lock_guard<std::mutex> lk(g_hkMx);
        if (g_hkSuspended == on) return;
        g_hkSuspended = on;
    }
    PostThreadMessageW(g_inputTid, MSG_HOTKEYS, 0, 0);
}
bool hotkeyTaken(int macroId) {
    std::lock_guard<std::mutex> lk(g_hkMx);
    return std::find(g_hkTaken.begin(), g_hkTaken.end(), macroId) != g_hkTaken.end();
}

static void inputThread() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);  // create the queue
    g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouseProc, GetModuleHandleW(nullptr), 0);
    applyHotkeys();  // keys published before this thread existed
    // the keyboard hook only exists while it's needed (recording a macro, or the Windows-key lock)
    auto syncKbHook = [] {
        bool want = g_recording || app::winLock;
        if (want && !g_kbHook) g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, kbProc, GetModuleHandleW(nullptr), 0);
        if (!want && g_kbHook) {
            UnhookWindowsHookEx(g_kbHook);
            g_kbHook = nullptr;
        }
    };
    UINT_PTR lockTimer = SetTimer(nullptr, 0, 500, nullptr);
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_TIMER && msg.wParam == lockTimer) {
            syncKbHook();
            continue;
        }
        if (msg.message == MSG_REC_START || msg.message == MSG_REC_STOP) {
            syncKbHook();
        } else if (msg.message == MSG_QUIT) {
            break;
        } else if (msg.message == MSG_HOTKEYS) {
            applyHotkeys();
            continue;
        } else if (msg.message == WM_HOTKEY) {
            int idx = (int)msg.wParam - 1;
            if (idx >= 0 && idx < (int)g_hkActive.size()) {
                const Hotkey& k = g_hkActive[idx];
                actions::macroEvent(k.macroId, true);
                if (k.whileHeld) {  // watch for the key going up
                    bool known = std::any_of(g_held.begin(), g_held.end(), [&](const HeldKey& h) { return h.macro == k.macroId; });
                    if (!known) g_held.push_back({k.macroId, k.vk});
                    // a thread timer (no window): Windows picks the id, so keep the one it returns
                    if (!g_heldTimer) g_heldTimer = SetTimer(nullptr, 0, 15, nullptr);
                }
            }
            continue;
        } else if (msg.message == WM_TIMER && g_heldTimer && msg.wParam == g_heldTimer) {
            for (size_t i = 0; i < g_held.size();) {
                if (!(GetAsyncKeyState(g_held[i].vk) & 0x8000)) {
                    actions::macroEvent(g_held[i].macro, false);
                    g_held.erase(g_held.begin() + i);
                } else {
                    ++i;
                }
            }
            if (g_held.empty()) {
                KillTimer(nullptr, g_heldTimer);
                g_heldTimer = 0;
            }
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    KillTimer(nullptr, lockTimer);
    if (g_heldTimer) KillTimer(nullptr, g_heldTimer);
    g_heldTimer = 0;
    g_held.clear();
    if (g_kbHook) UnhookWindowsHookEx(g_kbHook);
    if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);
    g_kbHook = g_mouseHook = nullptr;
    for (size_t i = 0; i < g_hkActive.size(); ++i) UnregisterHotKey(nullptr, (int)i + 1);
}

void startRecording() {
    {
        std::lock_guard<std::mutex> lk(g_recMx);
        g_rec.clear();
        g_lastEvent = 0;
        memset(g_keyDown, 0, sizeof g_keyDown);
    }
    g_recording = true;
    PostThreadMessageW(g_inputTid, MSG_REC_START, 0, 0);
}
void stopRecording() {
    g_recording = false;
    PostThreadMessageW(g_inputTid, MSG_REC_STOP, 0, 0);
}
bool isRecording() { return g_recording; }
std::vector<Step> takeRecording() {
    std::lock_guard<std::mutex> lk(g_recMx);
    auto r = g_rec;
    // close any keys still held at the end
    for (int vk = 0; vk < 256; ++vk)
        if (g_keyDown[vk]) r.push_back({StepKind::KeyUp, vk});
    return r;
}

// ================= game detection =================
static DWORD g_fgTid = 0;
static std::thread g_fgThread;

std::string exeOfWindow(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid) return {};
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) {
        // protected processes (some anti-cheats) can't be opened: look the name up in a process snapshot
        std::string out;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
                if (pe.th32ProcessID == pid) {
                    std::wstring w = pe.szExeFile;
                    for (auto& c : w) c = (wchar_t)towlower(c);
                    out = toUtf8(w);
                    break;
                }
            }
            CloseHandle(snap);
        }
        return out;
    }
    wchar_t buf[MAX_PATH * 2];
    DWORD n = MAX_PATH * 2;
    std::string out;
    if (QueryFullProcessImageNameW(p, 0, buf, &n)) {
        std::wstring w(buf, n);
        size_t s = w.find_last_of(L"\\/");
        if (s != std::wstring::npos) w = w.substr(s + 1);
        for (auto& c : w) c = (wchar_t)towlower(c);
        out = toUtf8(w);
    }
    CloseHandle(p);
    return out;
}

static HWND g_lastFg = nullptr;

static void checkWindow(HWND h) {
    if (!h) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == GetCurrentProcessId()) return;  // Plume itself: keep the current profile
    g_lastFg = h;
    std::string exe = exeOfWindow(h);
    if (!exe.empty()) app::onForegroundExe(exe);
}

static void CALLBACK fgProc(HWINEVENTHOOK, DWORD, HWND h, LONG idObj, LONG, DWORD, DWORD) {
    if (idObj != OBJID_WINDOW || !h) return;
    checkWindow(h);
}

static void fgThread() {
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    HWINEVENTHOOK h = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, fgProc, 0, 0,
                                      WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    HWINEVENTHOOK h2 = SetWinEventHook(EVENT_SYSTEM_MINIMIZEEND, EVENT_SYSTEM_MINIMIZEEND, nullptr, fgProc, 0, 0,
                                       WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    checkWindow(GetForegroundWindow());
    bool quit = false;
    while (!quit) {
        // events arrive instantly; the 1 s check is a safety net for windows that never send one
        DWORD w = MsgWaitForMultipleObjectsEx(0, nullptr, 1000, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (w == WAIT_TIMEOUT) {
            HWND f = GetForegroundWindow();
            if (f && f != g_lastFg) checkWindow(f);
            else if (g_lastFg && !IsWindow(g_lastFg)) {
                // the game closed and focus went nowhere (or to Plume): back to the default profile
                g_lastFg = nullptr;
                app::onForegroundExe("");
            }
            continue;
        }
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == MSG_QUIT || msg.message == WM_QUIT) quit = true;
            DispatchMessageW(&msg);
        }
    }
    if (h) UnhookWinEvent(h);
    if (h2) UnhookWinEvent(h2);
}

void start() {
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_inputThread = std::thread([ready] {
        g_inputTid = GetCurrentThreadId();
        MSG m;
        PeekMessageW(&m, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
        SetEvent(ready);
        inputThread();
    });
    WaitForSingleObject(ready, 2000);
    ResetEvent(ready);
    g_fgThread = std::thread([ready] {
        g_fgTid = GetCurrentThreadId();
        MSG m;
        PeekMessageW(&m, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
        SetEvent(ready);
        fgThread();
    });
    WaitForSingleObject(ready, 2000);
    CloseHandle(ready);
}

void stop() {
    if (g_inputTid) PostThreadMessageW(g_inputTid, MSG_QUIT, 0, 0);
    if (g_fgTid) PostThreadMessageW(g_fgTid, MSG_QUIT, 0, 0);
    if (g_inputThread.joinable()) g_inputThread.join();
    if (g_fgThread.joinable()) g_fgThread.join();
}

}  // namespace hooks
