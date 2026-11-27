// Action / macro engine. Button events arrive from the input hook (side + middle buttons)
// and from the device thread (DPI button). Everything that sends input runs here, never in
// the hook callback, so the mouse never lags.
#include "app.h"
#include <mmsystem.h>
#include <thread>
#include <deque>
#include <map>
#include <memory>
#include <condition_variable>
#include <set>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace actions {

// ---------------- low level input ----------------
static bool isVkOnly(int vk) { return vk >= 0xA6 && vk <= 0xB7; }  // browser / volume / media / launch keys

void sendKey(int vk, bool down) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    if (isVkOnly(vk)) {
        in.ki.wVk = (WORD)vk;
        in.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    } else {
        UINT sc = MapVirtualKeyW(vk, 4 /*MAPVK_VK_TO_VSC_EX*/);
        if (!sc) {
            in.ki.wVk = (WORD)vk;
            in.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
        } else {
            // Scan codes: games that read raw input / DirectInput see these as real key presses
            in.ki.wVk = (WORD)vk;
            in.ki.wScan = (WORD)(sc & 0xFF);
            in.ki.dwFlags = KEYEVENTF_SCANCODE | (((sc & 0xFF00) == 0xE000 || (sc & 0xFF00) == 0xE100) ? KEYEVENTF_EXTENDEDKEY : 0) |
                            (down ? 0 : KEYEVENTF_KEYUP);
            switch (vk) {  // keys MapVirtualKey doesn't flag as extended on some layouts
                case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
                case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_RCONTROL: case VK_RMENU:
                case VK_LWIN: case VK_RWIN: case VK_APPS: case VK_DIVIDE: case VK_NUMLOCK: case VK_SNAPSHOT:
                    in.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
                    break;
            }
        }
    }
    SendInput(1, &in, sizeof(in));
}

void sendMouse(int b, bool down) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    switch (b) {
        case MBT_LEFT: in.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP; break;
        case MBT_RIGHT: in.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP; break;
        case MBT_MIDDLE: in.mi.dwFlags = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP; break;
        case MBT_BACK:
            in.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            in.mi.mouseData = XBUTTON1;
            break;
        case MBT_FORWARD:
            in.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            in.mi.mouseData = XBUTTON2;
            break;
        case MBT_WHEEL_UP:
        case MBT_WHEEL_DOWN:
            if (!down) return;
            in.mi.dwFlags = MOUSEEVENTF_WHEEL;
            in.mi.mouseData = (DWORD)(b == MBT_WHEEL_UP ? WHEEL_DELTA : -WHEEL_DELTA);
            break;
        case MBT_WHEEL_LEFT:
        case MBT_WHEEL_RIGHT:
            if (!down) return;
            in.mi.dwFlags = MOUSEEVENTF_HWHEEL;
            in.mi.mouseData = (DWORD)(b == MBT_WHEEL_RIGHT ? WHEEL_DELTA : -WHEEL_DELTA);
            break;
        default: return;
    }
    SendInput(1, &in, sizeof(in));
}

static void sendMods(uint8_t mods, bool down) {
    const int vks[4] = {VK_LCONTROL, VK_LSHIFT, VK_LMENU, VK_LWIN};
    if (down) {
        for (int i = 0; i < 4; ++i)
            if (mods & (1 << i)) sendKey(vks[i], true);
    } else {
        for (int i = 3; i >= 0; --i)
            if (mods & (1 << i)) sendKey(vks[i], false);
    }
}

// ---------------- precise timing ----------------
static double g_qpcFreq = 0;
static double nowMs() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart * 1000.0 / g_qpcFreq;
}

// Sleeps `ms` with ~0.1 ms accuracy. Returns false if stopped early.
static bool preciseSleep(double ms, const std::atomic<bool>& stop, HANDLE timer) {
    double end = nowMs() + ms;
    while (true) {
        if (stop) return false;
        double left = end - nowMs();
        if (left <= 0) return true;
        if (left > 2.0) {
            double chunk = std::min(left - 1.2, 8.0);
            if (timer) {
                LARGE_INTEGER due;
                due.QuadPart = -(LONGLONG)(chunk * 10000.0);  // 100ns units, relative
                SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
                WaitForSingleObject(timer, 50);
            } else {
                Sleep((DWORD)std::max(1.0, chunk - 1.0));
            }
        } else {
            YieldProcessor();
        }
    }
}

// ---------------- macro runners ----------------
struct Runner {
    std::atomic<bool> stop{false};
    std::atomic<bool> running{false};
    std::thread th;
};
static std::mutex g_rmx;
static std::map<int, std::shared_ptr<Runner>> g_runners;  // by macro id

static void runMacro(std::shared_ptr<Runner> r, Macro m, bool loop) {
    timeBeginPeriod(1);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerW(nullptr, TRUE, nullptr);
    std::set<int> heldKeys, heldMouse;
    // a repeating macro (auto-clicker, key spam) stops if you switch to another window,
    // so it can never click around in the wrong app
    HWND startWnd = GetForegroundWindow();
    bool switched = false;
    do {
        if (loop) {
            HWND fg = GetForegroundWindow();
            DWORD pid = 0;
            if (fg) GetWindowThreadProcessId(fg, &pid);
            if (fg && fg != startWnd && pid != GetCurrentProcessId()) {
                switched = true;
                break;
            }
        }
        for (auto& s : m.steps) {
            if (r->stop) break;
            switch (s.kind) {
                case StepKind::KeyDown: sendKey(s.value, true); heldKeys.insert(s.value); break;
                case StepKind::KeyUp: sendKey(s.value, false); heldKeys.erase(s.value); break;
                case StepKind::MouseDown: sendMouse(s.value, true); heldMouse.insert(s.value); break;
                case StepKind::MouseUp: sendMouse(s.value, false); heldMouse.erase(s.value); break;
                case StepKind::Delay: preciseSleep(std::max(0, s.value), r->stop, timer); break;
                default: break;
            }
        }
        if (loop && !r->stop) {
            // always leave a tiny gap so a macro without delays can't flood the system
            preciseSleep(std::max(1, m.repeatGapMs), r->stop, timer);
        }
    } while (loop && !r->stop);
    // never leave keys stuck down
    for (int vk : heldKeys) sendKey(vk, false);
    for (int b : heldMouse) sendMouse(b, false);
    if (timer) CloseHandle(timer);
    timeEndPeriod(1);
    r->running = false;
    if (switched) app::osd(toWide(m.name) + L"  \u00B7  stopped (window changed)");
}

static void startMacro(const Macro& m, bool loop) {
    std::lock_guard<std::mutex> lk(g_rmx);
    auto& slot = g_runners[m.id];
    if (slot && slot->running) return;
    if (slot && slot->th.joinable()) slot->th.join();
    slot = std::make_shared<Runner>();
    slot->running = true;
    slot->th = std::thread(runMacro, slot, m, loop);
}
void stopMacro(int id) {
    std::lock_guard<std::mutex> lk(g_rmx);
    auto it = g_runners.find(id);
    if (it != g_runners.end() && it->second) it->second->stop = true;
}
bool macroRunning(int id) {
    std::lock_guard<std::mutex> lk(g_rmx);
    auto it = g_runners.find(id);
    return it != g_runners.end() && it->second && it->second->running;
}

int stopAllMacros() {
    std::lock_guard<std::mutex> lk(g_rmx);
    int n = 0;
    for (auto& kv : g_runners)
        if (kv.second && kv.second->running && !kv.second->stop) {
            kv.second->stop = true;
            ++n;
        }
    return n;
}

static void announce(const Macro& m, bool on) {
    bool show;
    {
        std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
        show = app::cfg.s.osd;
    }
    if (show) app::osd(toWide(m.name) + (on ? L"  \u00B7  ON" : L"  \u00B7  OFF"));
}

// ---------------- event queue ----------------
struct Ev {
    int btn;
    bool down;
    int macro = -1;  // >= 0: a macro's keyboard hotkey
};
static std::mutex g_mx;
static std::condition_variable g_cv;
static std::deque<Ev> g_q;
static std::thread g_thread;
static std::atomic<bool> g_quit{false};
static std::map<int, Binding> g_downBinding;  // binding captured at press time, used for the release

void buttonEvent(int btn, bool down) {
    if (btn < 0) return;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_q.push_back({btn, down});
    }
    g_cv.notify_one();
}

void macroEvent(int macroId, bool down) {
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_q.push_back({-1, down, macroId});
    }
    g_cv.notify_one();
}

static void triggerMacro(int id, bool down) {
    Macro m;
    bool found = false;
    {
        std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
        for (auto& x : app::cfg.macros)
            if (x.id == id) {
                m = x;
                found = true;
            }
    }
    if (!found || m.steps.empty()) return;
    if (!m.enabled) {  // switched off: its key and mouse buttons do nothing
        stopMacro(m.id);
        return;
    }
    switch (m.mode) {
        case MacroMode::Once:
            if (down) startMacro(m, false);
            break;
        case MacroMode::WhileHeld:
            if (down) startMacro(m, true);
            else stopMacro(m.id);
            break;
        case MacroMode::Toggle:
            if (down) {
                bool on = !macroRunning(m.id);
                if (on) startMacro(m, true);
                else stopMacro(m.id);
                announce(m, on);
            }
            break;
    }
}

static void handle(const Ev& e) {
    if (e.macro >= 0) {
        triggerMacro(e.macro, e.down);
        return;
    }
    Binding b = e.down ? app::effectiveBinding(e.btn) : g_downBinding[e.btn];
    if (e.down) g_downBinding[e.btn] = b;

    switch (b.act) {
        case Act::Key:
            if (e.down) {
                sendMods(b.mods, true);
                if (b.vk) sendKey(b.vk, true);
            } else {
                if (b.vk) sendKey(b.vk, false);
                sendMods(b.mods, false);
            }
            break;
        case Act::Mouse: sendMouse(b.mouse, e.down); break;
        case Act::DpiUp: if (e.down) devmgr::post(devmgr::Cmd::StageUp); break;
        case Act::DpiDown: if (e.down) devmgr::post(devmgr::Cmd::StageDown); break;
        case Act::DpiCycle: if (e.down) devmgr::post(devmgr::Cmd::StageCycle); break;
        case Act::DpiShift: devmgr::post(e.down ? devmgr::Cmd::ShiftOn : devmgr::Cmd::ShiftOff); break;
        case Act::Macro: triggerMacro(b.macro, e.down); break;
        case Act::Default:
        case Act::Disabled:
        default: break;
    }
}

void start() {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpcFreq = (double)f.QuadPart;
    g_quit = false;
    g_thread = std::thread([] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        while (true) {
            Ev e;
            {
                std::unique_lock<std::mutex> lk(g_mx);
                g_cv.wait(lk, [] { return !g_q.empty() || g_quit; });
                if (g_quit) return;
                e = g_q.front();
                g_q.pop_front();
            }
            handle(e);
        }
    });
}

void stop() {
    stopAllMacros();
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_quit = true;
    }
    g_cv.notify_all();
    if (g_thread.joinable()) g_thread.join();
    std::lock_guard<std::mutex> lk(g_rmx);
    for (auto& kv : g_runners)
        if (kv.second && kv.second->th.joinable()) kv.second->th.join();
    g_runners.clear();
}

}  // namespace actions
