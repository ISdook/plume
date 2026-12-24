#include "app.h"
#include "updater.h"
#include "shortcuts.h"
#include "theme.h"
#include <shellapi.h>
#include <thread>
#include <algorithm>

static bool checkElevated() {
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    bool r = GetTokenInformation(tok, TokenElevation, &e, sizeof(e), &n) && e.TokenIsElevated;
    CloseHandle(tok);
    return r;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmdLine, int) {
    std::wstring args = cmdLine ? cmdLine : L"";
    bool startInTray = args.find(L"--tray") != std::wstring::npos;
    bool restarting = args.find(L"--restart") != std::wstring::npos;

    // ---- single instance ----
    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\PlumeMouse.Instance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        bool got = false;
        if (restarting) {  // previous instance is shutting down
            for (int i = 0; i < 80 && !got; ++i) {
                DWORD w = WaitForSingleObject(mtx, 100);
                got = (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED);
            }
        }
        if (!got) {
            HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\PlumeMouse.Show");
            if (ev) {
                SetEvent(ev);
                CloseHandle(ev);
            }
            return 0;
        }
    }

    app::showEvent = CreateEventW(nullptr, FALSE, FALSE, L"Local\\PlumeMouse.Show");
    app::quitEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    wchar_t path[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
    app::exePath = path;
    app::isAdmin = checkElevated();
    DeleteFileW((app::exePath + L".old").c_str());  // left behind by a self-update

    bool hadConfig = loadConfig(app::cfg);
    if (!hadConfig) {
        // first run: the installer leaves "autostart.off" next to the exe if the user unticked "Start with Windows"
        std::wstring dir = app::exePath.substr(0, app::exePath.find_last_of(L"\\/"));
        if (GetFileAttributesW((dir + L"\\autostart.off").c_str()) != INVALID_FILE_ATTRIBUTES)
            app::cfg.s.startWithWindows = false;
        app::saveNow();
    }
    // the same physical mouse saved more than once (older versions, receiver vs cable): merge and save it once
    if (hadConfig && !configUnreadable && app::cfg.dedupeMice() > 0) app::saveNow();
    theme::setGlow(app::cfg.s.glowDark, app::cfg.s.glowOled);
    theme::setStrength(app::cfg.s.strengthDark, app::cfg.s.strengthOled);
    theme::set(app::cfg.s.theme, app::cfg.s.accent, app::cfg.s.glass);  // before any window exists, so nothing flashes the wrong theme
    {
        auto& p = app::cfg.profiles[0];
        app::activeProfileId = p.id;
        app::mouseKey = app::cfg.lastMouse;  // until the mouse answers, assume the last one
        auto& s = app::cfg.mouseSettings(p, app::mouseKey);
        app::currentStage = std::clamp(s.defaultStage, 0, (int)s.stages.size() - 1);
    }
    app::publishBindings();

    // keep the Run entry pointing at this exe (e.g. after moving it)
    {
        bool start, admin;
        {
            std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
            start = app::cfg.s.startWithWindows;
            admin = app::cfg.s.runAsAdmin;
        }
        HKEY k;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
                          KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
            if (start && !admin) {
                std::wstring v = L"\"" + app::exePath + L"\" --tray";
                RegSetValueExW(k, L"Plume", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
            } else if (!start) {
                RegDeleteValueW(k, L"Plume");
            }
            RegCloseKey(k);
        }
    }

    std::thread trayThread(tray::runThread);
    for (int i = 0; i < 100 && !app::trayHwnd; ++i) Sleep(5);
    actions::start();
    devmgr::start();
    kbd::start();
    wheels::start();
    hooks::start();
    updater::start();
    // Shortcuts keep the icon Windows cached when they were made: move ours to the current one. In the background
    // (it asks the shell), and it changes nothing once done.
    std::thread iconThread([] { shortcuts::refresh(app::exePath, shortcuts::folders()); });
    // first start of a new version (self-update, installer or manual): open Plume and show "What's new"
    bool justUpdated = args.find(L"--updated") != std::wstring::npos;
    {
        std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
        if (hadConfig && app::cfg.lastVersion != PLUME_VERSION) justUpdated = true;
        app::cfg.lastVersion = PLUME_VERSION;
    }
    bool startMinimized;
    {
        std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
        startMinimized = app::cfg.s.startMinimized;
    }
    app::saveNow();
    // "Start minimized": straight to the tray (except "Restart as administrator", clicked from the open window)
    if (startMinimized && (!restarting || justUpdated)) startInTray = true;
    if (justUpdated) {
        app::showWhatsNew = true;  // shown the next time the window opens
        if (!startMinimized) startInTray = false;
        app::osd(L"Plume updated to " PLUME_VERSION_W);
    }

    if (!startInTray) SetEvent(app::showEvent);

    while (true) {
        HANDLE hs[2] = {app::quitEvent, app::showEvent};
        DWORD w = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
        if (w == WAIT_OBJECT_0) break;
        ui::run();
        bool closeToTray;
        {
            std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
            closeToTray = app::cfg.s.closeToTray;
        }
        app::saveNow();
        if (!closeToTray) break;
        // give the memory used by the window back to Windows while we sit in the tray
        SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
    }

    iconThread.join();
    updater::stop();
    hooks::stop();
    actions::stop();
    devmgr::stop();
    kbd::stop();
    wheels::stop();
    app::saveNow();
    if (app::trayHwnd) PostMessageW(app::trayHwnd, WM_APP + 30, 0, 0);
    if (trayThread.joinable()) trayThread.join();
    ReleaseMutex(mtx);
    CloseHandle(mtx);
    return 0;
}
