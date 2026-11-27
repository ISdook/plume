// Shared runtime state between the device thread, input hooks, macro engine, tray and UI.
#pragma once
#include <windows.h>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>
#include "config.h"

#ifndef PLUME_VERSION  // (tests can build an "older" copy to exercise the updater)
#define PLUME_VERSION "1.6.0"
#define PLUME_VERSION_W L"1.6.0"
#endif
#define PLUME_REPO "ISdook/plume"  // updates come from this GitHub repo's Releases
#define PLUME_REPO_W L"ISdook/plume"

struct DeviceStatus {
    enum State { NotFound, Waiting, Connected } state = NotFound;
    std::string name;       // e.g. "PRO X SUPERLIGHT"
    std::string via;        // "LIGHTSPEED receiver" / "USB cable"
    int battery = -1;       // percent, -1 unknown
    bool charging = false;
    int dpiMin = 100, dpiMax = 25600, dpiStep = 50;
    int currentDpi = 0;
    int currentHz = 0;
    std::vector<int> rates{125, 250, 500, 1000};
    bool hasDpi = false, hasRate = false, hostMode = false, dpiButton = false;
    std::string features;   // HID++ features used, for the Settings page
};

namespace app {
extern Config cfg;
extern std::recursive_mutex cfgMx;  // guards cfg
extern DeviceStatus dev;
extern std::mutex devMx;  // guards dev
extern std::atomic<int> activeProfileId;
extern std::atomic<int> currentStage;  // index into active profile's stages
extern std::atomic<bool> shiftHeld;
extern std::atomic<bool> manualOverride;  // user picked a profile by hand
extern std::atomic<uint64_t> hookBind[BTN_HOOK_COUNT];  // packed bindings for middle/back/forward (lock-free for hooks)
extern std::string mouseKey;  // connected (or last connected) mouse model, guarded by cfgMx
extern std::atomic<bool> isAdmin;
extern HWND trayHwnd;
extern HANDLE showEvent, quitEvent;
extern std::wstring exePath;
extern std::atomic<bool> showWhatsNew;  // open the "What's new" window when the UI opens

uint64_t packBinding(const Binding& b);
Binding unpackBinding(uint64_t v);

Profile* profileById(int id);  // call with cfgMx held
Profile activeProfile();       // copy
MouseSettings activeSettings();  // active profile's settings for the current mouse (copy)
MouseModel currentModel();       // capabilities of the current mouse (copy)
Binding effectiveBinding(int id);  // "Default" replaced by the button's stock action
void onMouseConnected(const MouseModel& m);
void publishBindings();
void setActiveProfile(int id, bool announce);
void onForegroundExe(const std::string& exeLower);
std::string foregroundExe();
void markDirty();        // schedule a save
void saveNow();
void osd(const std::wstring& text);  // small on-screen popup
void refreshTray();
void applyAutostart();
void requestQuit();
}  // namespace app

namespace devmgr {
enum class Cmd { Apply, SetDpi, StageUp, StageDown, StageCycle, StageSet, ShiftOn, ShiftOff, SetRate, Rescan, Notif, Quit };
void start();
void stop();  // undiverts, optionally restores onboard memory
void post(Cmd c, int arg = 0);
}  // namespace devmgr

namespace actions {
void start();
void stop();
void buttonEvent(int id, bool down);  // thread-safe, non-blocking
void macroEvent(int macroId, bool down);  // a macro's keyboard hotkey went down/up
int stopAllMacros();                      // returns how many were running
bool macroRunning(int id);
void stopMacro(int id);
}  // namespace actions

namespace hooks {
void start();
void stop();
void startRecording();
void stopRecording();
bool isRecording();
std::vector<Step> takeRecording();
std::string exeOfWindow(HWND h);  // lowercase exe file name
struct Hotkey {
    int vk, mods, macroId;
    bool whileHeld;  // macro repeats only while the key is held
    bool operator==(const Hotkey& o) const { return vk == o.vk && mods == o.mods && macroId == o.macroId && whileHeld == o.whileHeld; }
};
void setHotkeys(const std::vector<Hotkey>& keys);  // keyboard keys that start/stop macros (work in any app)
void suspendHotkeys(bool on);                       // e.g. while the user is choosing a key in Plume
bool hotkeyTaken(int macroId);                      // another app already uses this macro's key
}  // namespace hooks

namespace tray {
void runThread();  // creates tray icon + OSD, owns a message loop
// tray menu commands: 1 open, 3 auto-switch, 4 battery icon, 5 update, 6 check, 9 exit,
// 1000+i profile i, 2000+i DPI stage i. quiet: no on-screen popup (the flyout shows the change itself)
void command(int cmd, bool quiet = false);
}

// the dark tray menu (Direct2D), runs on the tray thread
namespace flyout {
bool toggle(POINT anchor);  // false if it couldn't be shown (then use the classic menu)
void refresh();             // state changed: redraw if open
void close();
}

namespace ui {
void run();  // blocking: shows the window until it is closed
}
