#include "app.h"
#include "updater.h"
#include "theme.h"
#include "motion.h"
#include <shellapi.h>
#include <dbt.h>
#include <thread>
#include <mutex>
#include <atomic>
#include <algorithm>
#include <cstdio>
#include <map>

#ifndef NOTIFYICON_VERSION_4
#define NOTIFYICON_VERSION_4 4
#endif
#ifndef NIF_SHOWTIP
#define NIF_SHOWTIP 0x80
#endif

namespace app {
Config cfg;
std::recursive_mutex cfgMx;
DeviceStatus dev;
std::mutex devMx;
std::atomic<int> activeProfileId{1};
std::atomic<int> currentStage{0};
std::atomic<bool> shiftHeld{false};
std::atomic<bool> manualOverride{false};
std::atomic<uint64_t> hookBind[BTN_HOOK_COUNT];
std::string mouseKey;
static std::mutex g_bindMx;
static std::map<int, Binding> g_effective;  // snapshot for the action engine
std::atomic<bool> isAdmin{false};
HWND trayHwnd = nullptr;
HANDLE showEvent = nullptr, quitEvent = nullptr;
std::wstring exePath;
std::atomic<bool> showWhatsNew{false};
std::atomic<int> openSettings{-1};

static std::string g_fgExe;
static std::mutex g_fgMx;

enum {
    WM_TRAYICON = WM_APP + 10,
    WM_TRAY_REFRESH,
    WM_TRAY_OSD,
    WM_TRAY_SAVE,
};
enum { TIMER_SAVE = 1, TIMER_RESCAN = 2 };

uint64_t packBinding(const Binding& b) {
    return (uint64_t)b.act | ((uint64_t)b.vk << 8) | ((uint64_t)b.mods << 16) | ((uint64_t)b.mouse << 24) |
           ((uint64_t)(uint32_t)b.macro << 32);
}
Binding unpackBinding(uint64_t v) {
    Binding b;
    b.act = (Act)(v & 0xFF);
    b.vk = (uint8_t)(v >> 8);
    b.mods = (uint8_t)(v >> 16);
    b.mouse = (uint8_t)(v >> 24);
    b.macro = (int)(uint32_t)(v >> 32);
    return b;
}

std::vector<KeyboardStatus> keyboards;
std::vector<WheelStatus> wheels;
std::atomic<bool> winLock{false};

Profile* profileById(int id) {
    for (auto& p : cfg.profiles)
        if (p.id == id) return &p;
    return nullptr;
}

Profile activeProfile() {
    std::lock_guard<std::recursive_mutex> lk(cfgMx);
    Profile* p = profileById(activeProfileId);
    if (!p) p = &cfg.profiles[0];
    return *p;
}

MouseSettings activeSettings() {
    std::lock_guard<std::recursive_mutex> lk(cfgMx);
    Profile* p = profileById(activeProfileId);
    if (!p) p = &cfg.profiles[0];
    return cfg.mouseSettings(*p, mouseKey);
}

MouseModel currentModel() {
    std::lock_guard<std::recursive_mutex> lk(cfgMx);
    const MouseModel* m = cfg.model(mouseKey);
    return m ? *m : genericModel();
}

KeyboardSettings keyboardSettings(const std::string& key) {
    std::lock_guard<std::recursive_mutex> lk(cfgMx);
    Profile* p = profileById(activeProfileId);
    if (!p) p = &cfg.profiles[0];
    return cfg.keyboardSettings(*p, key);
}

WheelSettings wheelSettings(const std::string& key) {
    std::lock_guard<std::recursive_mutex> lk(cfgMx);
    Profile* p = profileById(activeProfileId);
    if (!p) p = &cfg.profiles[0];
    return cfg.wheelSettings(*p, key);
}

void onKeyboardConnected(const KeyboardModel& m) {
    {
        std::lock_guard<std::recursive_mutex> lk(cfgMx);
        bool found = false;
        for (auto& x : cfg.keyboards)
            if (x.key == m.key) x = m, found = true;
        if (!found) cfg.keyboards.push_back(m);
        for (auto& p : cfg.profiles) cfg.keyboardSettings(p, m.key);
    }
    publishBindings();
    markDirty();
}

void onWheelConnected(const WheelModel& m) {
    {
        std::lock_guard<std::recursive_mutex> lk(cfgMx);
        bool found = false;
        for (auto& x : cfg.wheels)
            if (x.key == m.key) {
                int b = x.buttons, a = x.axes;
                x = m;
                if (!x.buttons) x.buttons = b;
                if (!x.axes) x.axes = a;
                found = true;
            }
        if (!found) cfg.wheels.push_back(m);
        for (auto& p : cfg.profiles) cfg.wheelSettings(p, m.key);
    }
    publishBindings();
    markDirty();
}

void applyAllDevices() {
    devmgr::post(devmgr::Cmd::Apply, 0);
    kbd::post(0);
    wheels::post(0);
}

void publishBindings() {
    MouseSettings s = activeSettings();
    MouseModel m = currentModel();
    std::map<int, Binding> eff;
    for (auto& kv : s.bind) eff[kv.first] = kv.second;
    {
        // keyboard G / M / MR keys and wheel buttons of the active profile
        std::lock_guard<std::recursive_mutex> lk(cfgMx);
        Profile* p = profileById(activeProfileId);
        if (!p) p = &cfg.profiles[0];
        bool lock = false;
        for (auto& kv : p->keyboards) {
            for (auto& b : kv.second.bind)
                if (b.second.act != Act::Default) eff[b.first] = b.second;
            lock = lock || kv.second.winLock;
        }
        for (auto& kv : p->wheels)
            for (auto& b : kv.second.bind)
                if (b.second.act != Act::Default) eff[b.first] = b.second;
        winLock = lock;
    }
    for (auto& b : m.buttons)  // extra buttons: "Default" means the mouse's stock action
        if (!eff.count(b.id) || eff[b.id].act == Act::Default) eff[b.id] = b.stock;
    for (int i = 0; i < BTN_HOOK_COUNT; ++i) hookBind[i] = packBinding(s.get(i));
    {
        std::lock_guard<std::mutex> lk(g_bindMx);
        g_effective.swap(eff);
    }
    std::vector<hooks::Hotkey> keys;
    {
        std::lock_guard<std::recursive_mutex> lk(cfgMx);
        for (auto& m : cfg.macros)
            if (m.hotkeyVk && m.enabled) keys.push_back({m.hotkeyVk, m.hotkeyMods, m.id, m.mode == MacroMode::WhileHeld});
    }
    hooks::setHotkeys(keys);
}

Binding effectiveBinding(int id) {
    std::lock_guard<std::mutex> lk(g_bindMx);
    auto it = g_effective.find(id);
    return it == g_effective.end() ? Binding{} : it->second;
}

void onMouseConnected(const MouseModel& m) {
    {
        std::lock_guard<std::recursive_mutex> lk(cfgMx);
        // One physical mouse = one entry. Move to this mouse's key everything saved for it under another key:
        // its own reported name (older Plume, e.g. "PRO X 2"), a name taken from the receiver it was on, or any
        // entry with the same hardware ID (e.g. first seen on the cable, now through LIGHTSPEED / Bolt).
        std::vector<std::string> same;
        if (!m.rawName.empty() && m.rawName != m.key) same.push_back(m.rawName);
        if (!m.altKey.empty() && m.altKey != m.key) same.push_back(m.altKey);
        for (auto& x : cfg.models)
            if (!m.hwId.empty() && x.hwId == m.hwId && x.key != m.key) same.push_back(x.key);
        for (auto& k : same) {
            cfg.mergeMouse(k, m.key);
            if (mouseKey == k) mouseKey = m.key;
        }
        bool found = false;
        for (auto& x : cfg.models)
            if (x.key == m.key) {
                std::string hw = x.hwId;
                x = m;
                if (x.hwId.empty()) x.hwId = hw;  // this read couldn't get the hardware ID: keep the saved one
                found = true;
            }
        if (!found) cfg.models.push_back(m);
        cfg.dedupeMice(m.key);  // and anything else that is plainly the same mouse (same key twice, case or spacing)
        bool changed = mouseKey != m.key;
        // create settings for this mouse in every profile (adapted from the previous mouse)
        for (auto& p : cfg.profiles) cfg.mouseSettings(p, m.key);
        mouseKey = m.key;
        cfg.lastMouse = m.key;
        if (changed) {
            Profile* p = profileById(activeProfileId);
            if (!p) p = &cfg.profiles[0];
            auto& s = cfg.mouseSettings(*p, m.key);
            currentStage = std::clamp(s.defaultStage, 0, (int)s.stages.size() - 1);
        }
    }
    publishBindings();
    markDirty();
}

void setActiveProfile(int id, bool announce) {
    int old = activeProfileId.exchange(id);
    Profile p = activeProfile();
    MouseSettings ms = activeSettings();
    if (old != id) {
        currentStage = std::clamp(ms.defaultStage, 0, (int)ms.stages.size() - 1);
        shiftHeld = false;
        actions::stopAllMacros();
    }
    publishBindings();
    applyAllDevices();
    if (announce && old != id) {
        bool show;
        {
            std::lock_guard<std::recursive_mutex> lk(cfgMx);
            show = cfg.s.osd;
        }
        if (show) {
            int dpi = ms.stages.empty() ? 0 : ms.stages[std::clamp(ms.defaultStage, 0, (int)ms.stages.size() - 1)];
            osd(toWide(p.name) + L"  ·  " + std::to_wstring(dpi) + L" DPI");
        }
    }
    refreshTray();
}

void onForegroundExe(const std::string& exe) {
    {
        std::lock_guard<std::mutex> lk(g_fgMx);
        g_fgExe = exe;
    }
    int target;
    {
        std::lock_guard<std::recursive_mutex> lk(cfgMx);
        if (!cfg.s.autoSwitch) return;
        target = cfg.profiles[0].id;
        for (auto& p : cfg.profiles)
            for (auto& e : p.exes)
                if (e == exe) target = p.id;
    }
    manualOverride = false;
    if (target != activeProfileId) setActiveProfile(target, true);
}

std::string foregroundExe() {
    std::lock_guard<std::mutex> lk(g_fgMx);
    return g_fgExe;
}

void markDirty() {
    if (trayHwnd) PostMessageW(trayHwnd, WM_TRAY_SAVE, 0, 0);
}
void saveNow() {
    std::lock_guard<std::recursive_mutex> lk(cfgMx);
    saveConfig(cfg);
}

void osd(const std::wstring& text) {
    if (!trayHwnd) return;
    auto* s = new std::wstring(text);
    if (!PostMessageW(trayHwnd, WM_TRAY_OSD, 0, (LPARAM)s)) delete s;
}

void refreshTray() {
    if (trayHwnd) PostMessageW(trayHwnd, WM_TRAY_REFRESH, 0, 0);
}

void requestQuit() { SetEvent(quitEvent); }

// ---------------- autostart ----------------
static const wchar_t* RUN_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

static void setRunKey(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        std::wstring v = L"\"" + exePath + L"\" --tray";
        RegSetValueExW(k, L"Plume", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, L"Plume");
    }
    RegCloseKey(k);
}

static std::wstring xmlEscape(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        if (c == L'&') o += L"&amp;";
        else if (c == L'<') o += L"&lt;";
        else if (c == L'>') o += L"&gt;";
        else o += c;
    }
    return o;
}

static DWORD runSchtasks(const std::wstring& args, bool elevate) {
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NO_CONSOLE;
    sei.lpVerb = elevate ? L"runas" : L"open";
    sei.lpFile = L"schtasks.exe";
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) return (DWORD)-1;
    WaitForSingleObject(sei.hProcess, 30000);
    DWORD code = 1;
    GetExitCodeProcess(sei.hProcess, &code);
    CloseHandle(sei.hProcess);
    return code;
}

static bool taskExists() {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"schtasks.exe /Query /TN \"Plume\"";
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return false;
    WaitForSingleObject(pi.hProcess, 10000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code == 0;
}

static void createAdminTask() {
    wchar_t user[256] = L"", dom[256] = L"";
    GetEnvironmentVariableW(L"USERNAME", user, 256);
    GetEnvironmentVariableW(L"USERDOMAIN", dom, 256);
    std::wstring uid = std::wstring(dom) + L"\\" + user;
    std::wstring xml =
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"<RegistrationInfo><Description>Starts Plume (mouse settings) at sign-in with administrator rights.</Description></RegistrationInfo>\r\n"
        L"<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>" + xmlEscape(uid) + L"</UserId></LogonTrigger></Triggers>\r\n"
        L"<Principals><Principal id=\"Author\"><UserId>" + xmlEscape(uid) +
        L"</UserId><LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>\r\n"
        L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
        L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><AllowHardTerminate>true</AllowHardTerminate>"
        L"<StartWhenAvailable>false</StartWhenAvailable><RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>"
        L"<IdleSettings><StopOnIdleEnd>false</StopOnIdleEnd><RestartOnIdle>false</RestartOnIdle></IdleSettings>"
        L"<AllowStartOnDemand>true</AllowStartOnDemand><Enabled>true</Enabled><Hidden>false</Hidden><RunOnlyIfIdle>false</RunOnlyIfIdle>"
        L"<WakeToRun>false</WakeToRun><ExecutionTimeLimit>PT0S</ExecutionTimeLimit><Priority>4</Priority></Settings>\r\n"
        L"<Actions Context=\"Author\"><Exec><Command>" + xmlEscape(exePath) +
        L"</Command><Arguments>--tray</Arguments></Exec></Actions>\r\n</Task>\r\n";
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring path = std::wstring(tmp) + L"plume_task.xml";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w;
    WORD bom = 0xFEFF;
    WriteFile(f, &bom, 2, &w, nullptr);
    WriteFile(f, xml.data(), (DWORD)(xml.size() * sizeof(wchar_t)), &w, nullptr);
    CloseHandle(f);
    runSchtasks(L"/Create /F /TN \"Plume\" /XML \"" + path + L"\"", !isAdmin);
    DeleteFileW(path.c_str());
}

void applyAutostart() {
    bool start, admin;
    {
        std::lock_guard<std::recursive_mutex> lk(cfgMx);
        start = cfg.s.startWithWindows;
        admin = cfg.s.runAsAdmin;
    }
    setRunKey(start && !admin);
    // The scheduled task needs a UAC prompt, so do it in the background. Requests run one at a time and only
    // the newest one does anything (with the settings as they are then), so flipping the switches quickly
    // can't leave the task out of step with them.
    static std::mutex mx;
    static std::atomic<int> latest{0};
    int me = ++latest;
    std::thread([me] {
        std::lock_guard<std::mutex> lk(mx);
        if (me != latest) return;  // a newer request follows and will apply the final state
        bool start, admin;
        {
            std::lock_guard<std::recursive_mutex> lk2(cfgMx);
            start = cfg.s.startWithWindows;
            admin = cfg.s.runAsAdmin;
        }
        bool exists = taskExists();
        if (start && admin) createAdminTask();
        else if (exists) runSchtasks(L"/Delete /F /TN \"Plume\"", !isAdmin);
    }).detach();
}

}  // namespace app

// ======================= tray + on-screen display =======================
HICON makeBatteryIcon(int pct, bool charging, bool lightTaskbar, int size);
bool taskbarIsLight();

namespace tray {
using namespace app;

static NOTIFYICONDATAW g_nid{};
static UINT g_taskbarCreated = 0;
static HWND g_osd = nullptr;
static std::wstring g_osdText;
static int g_osdAlpha = 0;
// the popup fades in and out over the "fast" motion token (16 ms steps); instant with reduced motion
static const int kOsdAlpha = 240, kOsdStep = (int)(kOsdAlpha * 0.016f / motion::kFast + 0.5f);
static HFONT g_osdFont = nullptr;
static HICON g_icon = nullptr;
static HICON g_battIcon = nullptr;
static int g_battKey = -2;  // what the current battery icon shows (pct, charging, theme)

static void addIcon(HWND h) {
    g_nid = {};
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = h;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_SHOWTIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = g_battIcon ? g_battIcon : g_icon;
    wcscpy(g_nid.szTip, L"Plume");
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    g_nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &g_nid);
}

static void updateTip() {
    DeviceStatus d;
    {
        std::lock_guard<std::mutex> lk(devMx);
        d = dev;
    }
    Profile p = activeProfile();
    std::wstring tip = L"Plume — " + toWide(p.name);
    if (d.state == DeviceStatus::Connected) {
        tip += L"\n" + toWide(d.name);
        if (d.currentDpi) tip += L"\n" + std::to_wstring(d.currentDpi) + L" DPI";
        if (d.battery >= 0) tip += L"  ·  " + std::to_wstring(d.battery) + L"%" + (d.charging ? L" (charging)" : L"");
    } else if (d.state == DeviceStatus::Waiting) {
        tip += L"\nMouse asleep or off";
    } else {
        tip += L"\nNo mouse found";
    }
    wcsncpy(g_nid.szTip, tip.c_str(), 127);
    g_nid.szTip[127] = 0;
    g_nid.uFlags = NIF_TIP | NIF_SHOWTIP;

    // icon: battery percentage (when known and enabled) or the app icon
    bool showBatt;
    {
        std::lock_guard<std::recursive_mutex> lk(cfgMx);
        showBatt = cfg.s.trayBattery;
    }
    int key = -1;
    if (showBatt && d.state == DeviceStatus::Connected && d.battery >= 0)
        key = d.battery * 4 + (d.charging ? 2 : 0) + (taskbarIsLight() ? 1 : 0);
    if (key != g_battKey) {
        HICON old = g_battIcon;
        g_battIcon = key >= 0 ? makeBatteryIcon(d.battery, d.charging, key & 1, GetSystemMetrics(SM_CXSMICON)) : nullptr;
        g_nid.hIcon = g_battIcon ? g_battIcon : g_icon;
        g_nid.uFlags |= NIF_ICON;
        g_battKey = key;
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
        if (old) DestroyIcon(old);
        return;
    }
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

void command(int cmd, bool quiet) {
    if (cmd == 1) SetEvent(showEvent);
    else if (cmd == 7) {  // Settings: the main window opens (or comes forward) on its Settings page
        openSettings = 0;
        SetEvent(showEvent);
    }
    else if (cmd == 9) requestQuit();
    else if (cmd == 3) {
        bool on;
        {
            std::lock_guard<std::recursive_mutex> lk(cfgMx);
            on = cfg.s.autoSwitch = !cfg.s.autoSwitch;
        }
        markDirty();
        if (on) onForegroundExe(foregroundExe());
    } else if (cmd == 5) {
        updater::installNow();
        if (!quiet) osd(L"Downloading the update\u2026");
    } else if (cmd == 6) {
        updater::checkNow();
    } else if (cmd == 4) {
        {
            std::lock_guard<std::recursive_mutex> lk(cfgMx);
            cfg.s.trayBattery = !cfg.s.trayBattery;
        }
        markDirty();
        updateTip();
    } else if (cmd >= 1000 && cmd < 2000) {
        int id = -1;
        {
            std::lock_guard<std::recursive_mutex> lk(cfgMx);
            if (cmd - 1000 < (int)cfg.profiles.size()) id = cfg.profiles[cmd - 1000].id;
        }
        if (id >= 0) {
            manualOverride = true;
            setActiveProfile(id, !quiet);
        }
    } else if (cmd >= 2000 && cmd < 2010) {
        MouseSettings ams = activeSettings();
        devmgr::post(devmgr::Cmd::StageSet, cmd - 2000);
        if (!quiet && cmd - 2000 < (int)ams.stages.size()) osd(std::to_wstring(ams.stages[cmd - 2000]) + L" DPI");
    }
}

// Windows 10 1903+ / 11: dark classic menus for this process (undocumented uxtheme exports, checked at runtime)
static void darkClassicMenus() {
    static bool done = false;
    if (done) return;
    done = true;
    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    using SetMode = int(WINAPI*)(int);
    using Flush = void(WINAPI*)();
    auto set = (SetMode)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    auto flush = (Flush)GetProcAddress(ux, MAKEINTRESOURCEA(136));
    if (set) set(2);  // ForceDark
    if (flush) flush();
}

// fallback when the flyout can't be drawn
static void classicMenu(HWND h, POINT pt) {
    darkClassicMenus();
    HMENU m = CreatePopupMenu();
    HMENU mp = CreatePopupMenu();
    HMENU md = CreatePopupMenu();
    Profile act = activeProfile();
    MouseSettings ams = activeSettings();
    {
        std::lock_guard<std::recursive_mutex> lk(cfgMx);
        for (size_t i = 0; i < cfg.profiles.size() && i < 200; ++i)
            AppendMenuW(mp, MF_STRING | (cfg.profiles[i].id == act.id ? MF_CHECKED : 0), 1000 + i,
                        toWide(cfg.profiles[i].name).c_str());
        for (size_t i = 0; i < ams.stages.size(); ++i)
            AppendMenuW(md, MF_STRING | ((int)i == currentStage ? MF_CHECKED : 0), 2000 + i,
                        (std::to_wstring(ams.stages[i]) + L" DPI").c_str());
        AppendMenuW(m, MF_STRING, 1, L"Open Plume");
        SetMenuDefaultItem(m, 1, FALSE);
        AppendMenuW(m, MF_STRING, 7, L"Settings");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_POPUP, (UINT_PTR)mp, L"Profile");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)md, L"DPI");
        AppendMenuW(m, MF_STRING | (cfg.s.autoSwitch ? MF_CHECKED : 0), 3, L"Automatic game profiles");
        AppendMenuW(m, MF_STRING | (cfg.s.trayBattery ? MF_CHECKED : 0), 4, L"Show battery % in tray icon");
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    updater::Status us = updater::status();
    if (us.state == updater::State::Available)
        AppendMenuW(m, MF_STRING, 5, (L"Update to Plume " + toWide(us.latest)).c_str());
    else
        AppendMenuW(m, MF_STRING, 6, L"Check for updates");
    AppendMenuW(m, MF_STRING, 9, L"Exit");
    SetForegroundWindow(h);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, h, nullptr);
    PostMessageW(h, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (cmd) command(cmd);
}

static void showMenu(HWND h, WPARAM anchor) {
    POINT pt{(short)LOWORD(anchor), (short)HIWORD(anchor)};
    if (!anchor) GetCursorPos(&pt);
    if (!flyout::toggle(pt)) classicMenu(h, pt);
}

// ---- OSD: a small rounded popup near the bottom of the screen ----
static LRESULT CALLBACK osdProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            theme::Palette tp = theme::current();
            auto ref = [](uint32_t c) { return RGB((c >> 16) & 255, (c >> 8) & 255, c & 255); };
            // A glass panel: flat popup fill, a 1px hairline and a lit top edge (GDI has no alpha, so each is blended
            // over the fill here; the whole window fades as one layer)
            uint32_t fillC = tp.mode == theme::Oled ? 0x000000 : tp.popup;  // OLED: pure black, as the tray menu
            HBRUSH bg = CreateSolidBrush(ref(fillC));
            FillRect(dc, &rc, bg);
            DeleteObject(bg);
            int s = rc.bottom;  // height
            uint32_t edgeC = theme::over(tp.hairline, tp.hairlineAlpha + 10, fillC);
            HPEN pen = CreatePen(PS_SOLID, 1, ref(edgeC));
            HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
            RoundRect(dc, 0, 0, rc.right, rc.bottom, s / 2, s / 2);
            SelectObject(dc, ob);
            SelectObject(dc, op);
            DeleteObject(pen);
            bool liquidGlass = tp.glass == theme::Liquid;
            if (liquidGlass) {  // Liquid Glass: a Fresnel rim just inside the edge
                HPEN rp = CreatePen(PS_SOLID, 1, ref(theme::over(0xFFFFFF, (int)(tp.lgRim * 0.6f * 255), fillC)));
                HGDIOBJ o3 = SelectObject(dc, rp), ob3 = SelectObject(dc, GetStockObject(NULL_BRUSH));
                RoundRect(dc, 1, 1, rc.right - 1, rc.bottom - 1, s / 2 - 2, s / 2 - 2);
                SelectObject(dc, ob3);
                SelectObject(dc, o3);
                DeleteObject(rp);
            }
            if (tp.specularAlpha > 0) {  // the lit top edge (Liquid Glass: the brighter specular bevel)
                int a = liquidGlass ? (int)(tp.lgSpecTop * 255) : tp.specularAlpha;
                HPEN sp = CreatePen(PS_SOLID, 1, ref(theme::over(tp.specular, a, fillC)));
                HGDIOBJ o2 = SelectObject(dc, sp);
                MoveToEx(dc, s / 2, 1, nullptr);
                LineTo(dc, rc.right - s / 2, 1);
                SelectObject(dc, o2);
                DeleteObject(sp);
            }
            if (liquidGlass) {  // and the softer bounce of light along the bottom
                HPEN bp = CreatePen(PS_SOLID, 1, ref(theme::over(0xFFFFFF, (int)(tp.lgSpecBottom * 255), fillC)));
                HGDIOBJ o4 = SelectObject(dc, bp);
                MoveToEx(dc, s / 2, rc.bottom - 2, nullptr);
                LineTo(dc, rc.right - s / 2, rc.bottom - 2);
                SelectObject(dc, o4);
                DeleteObject(bp);
            }
            RECT bar = {s / 4, s / 3, s / 4 + std::max(2, s / 24), s - s / 3};
            HBRUSH ac = CreateSolidBrush(ref(tp.accent));
            FillRect(dc, &bar, ac);
            DeleteObject(ac);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, ref(tp.text));
            HGDIOBJ old = SelectObject(dc, g_osdFont);
            RECT tr = rc;
            tr.left += s / 4 + std::max(2, s / 24) + s / 4;
            tr.right -= s / 4;
            {  // DT_VCENTER centres the whole text cell; move it so the capitals and figures sit in the middle
                OUTLINETEXTMETRICW om{};
                om.otmSize = sizeof om;
                if (GetOutlineTextMetricsW(dc, sizeof om, &om) && om.otmsCapEmHeight) {
                    int d = (int)std::lround((om.otmTextMetrics.tmAscent - om.otmTextMetrics.tmDescent - (int)om.otmsCapEmHeight) / 2.0);
                    OffsetRect(&tr, 0, -d);
                }
            }
            DrawTextW(dc, g_osdText.c_str(), -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS);
            SelectObject(dc, old);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_TIMER:
            if (wp == 3) {  // fading in
                g_osdAlpha = std::min(kOsdAlpha, g_osdAlpha + kOsdStep);
                SetLayeredWindowAttributes(h, 0, (BYTE)g_osdAlpha, LWA_ALPHA);
                if (g_osdAlpha >= kOsdAlpha) KillTimer(h, 3);
            } else if (wp == 1) {  // start fading out
                KillTimer(h, 1);
                KillTimer(h, 3);
                if (!theme::motionEnabled()) g_osdAlpha = 0;
                SetTimer(h, 2, 16, nullptr);
            } else if (wp == 2) {
                g_osdAlpha -= kOsdStep;
                if (g_osdAlpha <= 0) {
                    KillTimer(h, 2);
                    ShowWindow(h, SW_HIDE);
                } else {
                    SetLayeredWindowAttributes(h, 0, (BYTE)g_osdAlpha, LWA_ALPHA);
                }
            }
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void showOsd(const std::wstring& text) {
    // don't draw over fullscreen games (could knock them out of exclusive fullscreen)
    QUERY_USER_NOTIFICATION_STATE qs;
    if (SUCCEEDED(SHQueryUserNotificationState(&qs)) && (qs == QUNS_RUNNING_D3D_FULL_SCREEN ||
                                                         qs == QUNS_PRESENTATION_MODE))
        return;
    g_osdText = text;
    POINT pt;
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    UINT dpi = 96;
    typedef HRESULT(WINAPI * GetDpiForMonitor_t)(HMONITOR, int, UINT*, UINT*);
    static auto pGetDpi = (GetDpiForMonitor_t)GetProcAddress(LoadLibraryW(L"shcore.dll"), "GetDpiForMonitor");
    UINT dx = 96, dy = 96;
    if (pGetDpi && SUCCEEDED(pGetDpi(mon, 0, &dx, &dy))) dpi = dx;
    float sc = dpi / 96.0f;
    int w = (int)(250 * sc), hgt = (int)(52 * sc);
    if (g_osdFont) DeleteObject(g_osdFont);
    g_osdFont = CreateFontW(-(int)(20 * sc), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                            L"Segoe UI Semibold");
    // fit width to text
    HDC dc = GetDC(nullptr);
    HGDIOBJ old = SelectObject(dc, g_osdFont);
    SIZE ts{};
    GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &ts);
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
    w = std::max(w, (int)(ts.cx + hgt / 4 + std::max(2, hgt / 24) + hgt / 4 + hgt / 3 + 4));
    w = std::min(w, (int)(mi.rcWork.right - mi.rcWork.left - 40));
    int x = (mi.rcWork.left + mi.rcWork.right - w) / 2;
    int y = mi.rcWork.bottom - hgt - (int)(90 * sc);
    SetWindowPos(g_osd, HWND_TOPMOST, x, y, w, hgt, SWP_NOACTIVATE);
    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, hgt + 1, hgt / 2, hgt / 2);
    SetWindowRgn(g_osd, rgn, TRUE);
    // fade in from what's showing now, so a quick second press doesn't flash (it's still up: carry on from there)
    bool shown = IsWindowVisible(g_osd);
    KillTimer(g_osd, 2);
    if (!theme::motionEnabled()) g_osdAlpha = kOsdAlpha;
    else if (!shown) g_osdAlpha = 0;
    SetLayeredWindowAttributes(g_osd, 0, (BYTE)g_osdAlpha, LWA_ALPHA);
    if (g_osdAlpha < kOsdAlpha) SetTimer(g_osd, 3, 16, nullptr);
    ShowWindow(g_osd, SW_SHOWNOACTIVATE);
    InvalidateRect(g_osd, nullptr, TRUE);
    UpdateWindow(g_osd);
    SetTimer(g_osd, 1, 1100, nullptr);
}

static LRESULT CALLBACK trayProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_taskbarCreated && g_taskbarCreated) {
        addIcon(h);
        updateTip();
        return 0;
    }
    switch (msg) {
        case WM_TRAYICON:
            switch (LOWORD(lp)) {
                case NIN_SELECT:
                case NIN_KEYSELECT:
                case WM_LBUTTONDBLCLK: SetEvent(showEvent); break;
                case WM_CONTEXTMENU: showMenu(h, wp); break;
            }
            return 0;
        case WM_TRAY_REFRESH:
            updateTip();
            flyout::refresh();
            return 0;
        case WM_SETTINGCHANGE:  // taskbar or apps colour switch: redraw the tray icon and flyout
            // "Transparency effects" or high contrast switched: every Plume window follows (Solid surfaces)
            theme::refreshSystem();  // one registry read; the palette is only rebuilt when it changed
            updateTip();
            flyout::refresh();
            return 0;
        case WM_TRAY_OSD: {
            auto* s = (std::wstring*)lp;
            showOsd(*s);
            delete s;
            return 0;
        }
        case WM_TRAY_SAVE: SetTimer(h, TIMER_SAVE, 700, nullptr); return 0;
        case WM_TIMER:
            if (wp == TIMER_SAVE) {
                KillTimer(h, TIMER_SAVE);
                saveNow();
            } else if (wp == TIMER_RESCAN) {
                KillTimer(h, TIMER_RESCAN);
                devmgr::post(devmgr::Cmd::Rescan);
                kbd::post(1);
                wheels::post(1);
            }
            return 0;
        case WM_DEVICECHANGE:
            if (wp == DBT_DEVNODES_CHANGED || wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE)
                SetTimer(h, TIMER_RESCAN, 800, nullptr);
            return TRUE;
        case WM_POWERBROADCAST:
            if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) SetTimer(h, TIMER_RESCAN, 2500, nullptr);
            return TRUE;
        case WM_QUERYENDSESSION: return TRUE;
        case WM_ENDSESSION:
            if (wp) {
                saveNow();
                requestQuit();
            }
            return 0;
        case WM_CLOSE:  // someone outside asked us to close (installer, taskkill): shut down cleanly
            requestQuit();
            return 0;
        case WM_APP + 30:  // internal: main thread finished cleanup
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            flyout::close();
            if (g_osd) DestroyWindow(g_osd);
            DestroyWindow(h);
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void runThread() {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    g_icon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                               GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSW wc{};
    wc.lpfnWndProc = trayProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"PlumeTrayWnd";
    RegisterClassW(&wc);
    // hidden top-level window (message-only windows don't receive device-change broadcasts)
    trayHwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"Plume", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);

    WNDCLASSW oc{};
    oc.lpfnWndProc = osdProc;
    oc.hInstance = inst;
    oc.lpszClassName = L"PlumeOsdWnd";
    oc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&oc);
    g_osd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
                            oc.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, inst, nullptr);

    addIcon(trayHwnd);
    updateTip();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    trayHwnd = nullptr;
}

}  // namespace tray
