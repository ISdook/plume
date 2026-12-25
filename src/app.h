// Shared runtime state between the device thread, input hooks, macro engine, tray and UI.
#pragma once
#include <windows.h>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>
#include "config.h"
#include "devicedb.h"

#ifndef PLUME_VERSION  // (tests can build an "older" copy to exercise the updater)
#define PLUME_VERSION "2.2.2"
#define PLUME_VERSION_W L"2.2.2"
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
    bool hasBattery = true;  // false on cable-only mice: no battery to show
    std::string features;   // HID++ features used, for the Settings page
};

struct KeyboardStatus {
    std::string key;           // model key (settings are kept per model)
    bool connected = false;
    std::string via;           // "USB cable" / "wireless receiver"
    int battery = -1;
    bool charging = false;
    bool hasBattery = false;
    bool lightingOwned = false;  // Plume currently drives the lighting
    std::string features;
};
struct WheelStatus {
    std::string key;
    bool connected = false;
    bool compat = false;       // in compatibility mode: offer to switch to the full mode
    std::string compatName;    // what it really is
    bool needsDriver = false;  // e.g. a G920 still in Xbox mode
    std::string note;          // extra info shown on the wheel page
};
// live input from a wheel (for the test page and button bindings)
struct WheelLive {
    bool ok = false;
    int axes[6] = {32767, 32767, 32767, 32767, 32767, 32767};  // 0..65535 (X Y Z R U V)
    int nAxes = 0;
    uint32_t buttons = 0;  // bit n = button n+1
    int nButtons = 0;
    int pov = -1;          // hat switch, hundredths of a degree (-1 centered)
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
extern std::atomic<bool> showWhatsNew;  // open Settings > Updates > "What's new" when the UI opens
extern std::atomic<int> openSettings;   // -1, or a Settings page to open in the main window (0 = General)
extern std::vector<KeyboardStatus> keyboards;  // guarded by devMx
extern std::vector<WheelStatus> wheels;        // guarded by devMx
extern std::atomic<bool> winLock;              // block the Windows key (a game profile asks for it)

uint64_t packBinding(const Binding& b);
Binding unpackBinding(uint64_t v);

Profile* profileById(int id);  // call with cfgMx held
Profile activeProfile();       // copy
MouseSettings activeSettings();  // active profile's settings for the current mouse (copy)
MouseModel currentModel();       // capabilities of the current mouse (copy)
Binding effectiveBinding(int id);  // "Default" replaced by the button's stock action
void onMouseConnected(const MouseModel& m);
void onKeyboardConnected(const KeyboardModel& m);
void onWheelConnected(const WheelModel& m);
KeyboardSettings keyboardSettings(const std::string& key);  // active profile (copy)
WheelSettings wheelSettings(const std::string& key);        // active profile (copy)
void applyAllDevices();  // settings or profile changed: push them to every device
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

namespace kbd {  // keyboards (HID++): lighting, G / M / MR keys, F-keys, report rate
void start();
void stop();
void post(int cmd);  // 0 apply settings, 1 look for keyboards again
}

namespace wheels {  // racing wheels: range, centering, LEDs, buttons, live test
void start();
void stop();
void post(int cmd);  // 0 apply settings, 1 look again, 2 switch compat-mode wheels to full mode
WheelLive live(const std::string& key);
void setTesting(bool on);  // poll fast while the test page is open
}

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
void popup(const std::wstring& text);  // the small message near the bottom of the screen ("1600 DPI")
#ifdef PLUME_STRESS
// demo build only: both, painted into memory (premultiplied BGRA; no window)
struct DemoImage {
    const uint32_t* px = nullptr;
    int w = 0, h = 0;
    float alpha = 0;
};
void demoMenu(bool open, float scale);
void demoPopup(const std::wstring& text, float scale);  // empty: let it leave
void demoStage(int w, int h, float scale);  // the made-up screen they sit on
DemoImage demoMenuFrame(float dt, float x, float y, int button);
DemoImage demoPopupFrame(float dt);
#endif
}

namespace ui {
void run();  // blocking: shows the window until it is closed
}
