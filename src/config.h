#pragma once
#include <string>
#include <vector>
#include <map>
#include <cstdint>

// Button ids. 0-2 are seen by Windows (handled by the input hook); everything else is reported
// by the mouse itself over HID++. Left/right click are intentionally never remappable.
enum {
    BTN_MIDDLE = 0,
    BTN_BACK = 1,
    BTN_FORWARD = 2,
    BTN_DPI = 3,          // the mouse's main DPI button (shared id so bindings carry over between mice)
    BTN_HOOK_COUNT = 3,   // ids handled by the Windows input hook
    BTN_SLOT_BASE = 100,  // gaming mice: 100 + button slot (G-keys, wheel tilt, ...)
    BTN_CID_BASE = 2000,  // other mice: 2000 + control id
};

enum class Act : uint8_t {
    Default = 0,  // what the button normally does
    Disabled,
    Key,       // keyboard key (+ modifiers), held while the button is held
    Mouse,     // another mouse button
    Macro,
    DpiUp,
    DpiDown,
    DpiCycle,
    DpiShift,  // "sniper": lower DPI while held
    COUNT
};

enum Mod : uint8_t { MOD_CTRL_ = 1, MOD_SHIFT_ = 2, MOD_ALT_ = 4, MOD_WIN_ = 8 };
enum MouseBtn : uint8_t { MBT_LEFT = 0, MBT_RIGHT, MBT_MIDDLE, MBT_BACK, MBT_FORWARD, MBT_WHEEL_UP, MBT_WHEEL_DOWN, MBT_WHEEL_LEFT, MBT_WHEEL_RIGHT, MBT_COUNT };

struct Binding {
    Act act = Act::Default;
    uint8_t vk = 0;
    uint8_t mods = 0;
    uint8_t mouse = 0;
    int macro = -1;
};

// ----- lighting (mice and keyboards with HID++ 0x8070 / 0x8071 / 0x8081 / 0x8040) -----
enum LightEffect { FX_OFF = 0, FX_STATIC = 1, FX_PULSE = 2, FX_CYCLE = 3, FX_WAVE = 4, FX_BREATHE = 10, FX_RIPPLE = 11 };
struct LightZone {
    int index = 0;
    int location = 1;          // 1 primary (keys / main), 2 logo, ... (as the device reports it)
    std::vector<int> effects;  // effect IDs this zone can do (LightEffect values)
};
struct LightCaps {
    int feature = 0;            // 0x8070 or 0x8071 (0 = no lighting effects)
    std::vector<LightZone> zones;
    bool perKey = false;        // 0x8081: every key its own colour
    std::vector<int> keyIds;    // key light ids the device has (0x8081 zone presence)
    int brightnessMax = 0;      // 0x8040 (0 = not adjustable)
    int brightnessMin = 0;
    bool any() const { return feature || perKey || brightnessMax; }
};
struct LightSetting {
    int effect = -1;            // -1 = leave the device's own lighting alone
    uint32_t color = 0x7C5CFF;  // 0xRRGGBB
    int periodMs = 3000;        // breathing / cycle / wave speed
    int intensity = 100;        // %
};
struct LightSettings {
    std::map<int, LightSetting> zones;  // by zone index
    bool perKeyOn = false;               // paint keys one by one (0x8081)
    uint32_t perKeyBase = 0xFFFFFF;      // keys that weren't painted
    std::map<int, uint32_t> keys;        // key light id -> colour
    int brightness = -1;                 // -1 = leave alone
    bool touched() const;                // Plume controls something here
};
const char* effectName(int fx);
std::string zoneName(int location);

// ----- what a specific mouse model can do (remembered so it can be edited while unplugged) -----
struct DpiRange {
    int from = 100, to = 25600, step = 50;  // a fixed value has from == to
};
struct ExtraButton {
    int id = BTN_DPI;
    std::string name;
    Binding stock;  // what "Default" does for this button
};
struct MouseModel {
    std::string key;      // model name shown in Plume, e.g. "SUPERLIGHT 2"
    std::string rawName;  // name the mouse reports itself (not saved; used to move old settings)
    std::string hwId;     // hardware identity "UUUUUUUU-PPPP": HID++ unit ID + first model product ID (saved, may be
                          // empty for mice seen by older Plume). The same on the cable and on any receiver.
    std::string altKey;   // another key this same mouse was saved under before (e.g. a name read through the
                          // receiver's product ID when the mouse didn't report one); merged into `key` (not saved)
    std::vector<DpiRange> dpi{{100, 25600, 50}};
    std::vector<int> rates{125, 250, 500, 1000};
    std::vector<ExtraButton> buttons;  // buttons besides left/right/middle/back/forward
    std::string nameBack, nameForward; // e.g. "G4 (back)" on a G502 (empty = "Back (side button)")
    bool hasBattery = true;            // false: a cable-only mouse (no battery to show)
    LightCaps light;
    int dpiMin() const;
    int dpiMax() const;
    int snapDpi(int v) const;              // nearest DPI the mouse supports
    int stepDpi(int v, int dir) const;     // next supported DPI up (+1) or down (-1)
    int bestRate() const;                  // default polling rate for a new mouse
    const ExtraButton* button(int id) const;
};
MouseModel genericModel();
// G-series "mouse button spy" (HID++ 0x8110): which button slots Plume handles and the remap table to
// write (slot -> mouse button number Windows gets, 0 = only Plume sees it). mapping = the mouse's table.
struct SpyPlan {
    std::vector<uint8_t> table;
    std::vector<ExtraButton> buttons;
    std::vector<std::pair<int, int>> slots;  // (slot, button id)
    std::string nameBack, nameForward;
};
SpyPlan planSpy(const std::string& modelKey, const std::vector<uint8_t>& mapping);
// Friendly model name from the product IDs the mouse reports (wireless WPID / USB PID),
// falling back to the name the mouse gives itself. Superlight models drop the "PRO X" prefix.
std::string modelNameFor(const std::vector<uint16_t>& pids, const std::string& reportedName);
std::string tidyModelKey(const std::string& key);  // trims and collapses spaces, then maps older names to model names
// HID++ DPI list (0x2201 / 0x2202): big-endian words, 0xE000|step = range up to the next word, 0 = end
std::vector<DpiRange> parseDpiStream(const std::vector<uint8_t>& bytes);
bool streamTerminated(const std::vector<uint8_t>& bytes);

// ----- per profile, per mouse settings -----
struct MouseSettings {
    std::vector<int> stages{400, 800, 1600, 3200};
    int defaultStage = 1;
    int shiftDpi = 400;
    int pollHz = 1000;
    std::map<int, Binding> bind;  // missing = Default
    LightSettings light;
    Binding get(int id) const {
        auto it = bind.find(id);
        return it == bind.end() ? Binding{} : it->second;
    }
};

// ----- keyboards -----
enum { KEY_G_BASE = 10000, KEY_M_BASE = 10100, KEY_MR = 10200, WHEEL_BTN_BASE = 20000, WHEEL_BTN_END = 20128 };
struct KeyboardModel {
    std::string key;            // shown name, e.g. "G915 TKL"
    std::string family;         // picture: "full", "tkl", "compact", "slim" (MX), "g910"
    int gkeys = 0, mkeys = 0;   // G1..Gn, M1..Mn keys
    bool mr = false;            // macro record key
    bool fnInvert = false;      // F-keys can be swapped with media keys
    bool hasBattery = false;
    std::vector<int> rates;     // polling rates (empty = fixed)
    LightCaps light;
    // HID++ device type. 0 = keyboard. Anything else is another Logitech device with RGB that Plume only
    // lights (8 headset, 14 speaker, 15 microphone, 16 light, POWERPLAY ...); it lives in this list too.
    int devType = 0;
    bool lightOnly() const { return devType != 0; }
};
struct KeyboardSettings {
    std::map<int, Binding> bind;  // KEY_G_BASE + n (G1 = n 1), KEY_M_BASE + n, KEY_MR
    bool winLock = false;         // Windows key does nothing while this profile is active (games)
    int fnInvert = -1;            // -1 leave, 1 F1-F12 first, 0 media keys first
    int pollHz = 0;               // 0 = leave
    LightSettings light;
    Binding get(int id) const {
        auto it = bind.find(id);
        return it == bind.end() ? Binding{} : it->second;
    }
};

// ----- racing wheels -----
struct WheelModel {
    std::string key;           // "G29", "G923 (Xbox / PC)"
    std::string family;        // picture: "g29", "g920", "g27", "g25", "dfgt", "momo", "pro", "df"
    int minRange = 40, maxRange = 900;
    bool range = false, autocenter = false, leds = false, gain = false;
    int buttons = 0, axes = 0; // as Windows reports them
};
struct WheelSettings {
    int range = 900;            // degrees lock to lock
    int autocenter = -1;        // -1 leave, 0 off .. 100 % centering spring
    int gain = 100;             // overall force feedback strength %
    int leds = 0;               // rev LEDs: 0 off, 1 follow the steering, 2 all on
    std::map<int, Binding> bind;  // WHEEL_BTN_BASE + button index (0 based)
    Binding get(int id) const {
        auto it = bind.find(id);
        return it == bind.end() ? Binding{} : it->second;
    }
};

struct Profile {
    int id = 0;
    std::string name;
    std::vector<std::string> exes;  // lowercase exe file names, e.g. "valorant-win64-shipping.exe"
    std::map<std::string, MouseSettings> mice;  // by MouseModel::key ("" = template for unknown mice)
    std::map<std::string, KeyboardSettings> keyboards;  // by KeyboardModel::key
    std::map<std::string, WheelSettings> wheels;        // by WheelModel::key
};

enum class MacroMode : uint8_t { Once = 0, WhileHeld, Toggle };
enum class StepKind : uint8_t { KeyDown = 0, KeyUp, MouseDown, MouseUp, Delay, COUNT };

struct Step {
    StepKind kind = StepKind::Delay;
    int value = 20;  // vk, mouse button, or milliseconds
};

// Simple macro types are edited with a few fields; their steps are generated (buildSteps).
enum class MacroKind : uint8_t { Custom = 0, Clicker, KeySpam, Combo };

struct Macro {
    int id = 0;
    std::string name;
    MacroMode mode = MacroMode::Once;
    std::vector<Step> steps;
    int repeatGapMs = 0;  // extra wait between repetitions
    MacroKind kind = MacroKind::Custom;
    int clickButton = MBT_LEFT;  // Clicker
    int perSecond = 10;          // Clicker / KeySpam
    int keyVk = 0, keyMods = 0;  // KeySpam / Combo
    int hotkeyVk = 0, hotkeyMods = 0;  // keyboard key that starts/stops it (works everywhere)
    bool enabled = true;   // off: its key and mouse buttons do nothing
    bool builtIn = false;  // the ready-made gacha dialogue skipper: can't be deleted
};
void buildSteps(Macro& m);
Macro makeDialogueSkipper(int id);
Macro makeTemplate(MacroKind kind, int id);
std::string hotkeyName(int vk, int mods);

struct Settings {
    bool startWithWindows = true;
    bool startMinimized = false;  // opening Plume by hand also goes straight to the tray
    bool runAsAdmin = false;
    bool autoSwitch = true;
    bool restoreOnboard = true;
    bool osd = true;
    bool closeToTray = true;
    bool trayBattery = true;  // tray icon shows the battery % instead of the app icon
    bool autoUpdate = true;   // install new GitHub releases automatically (only outside games)
    int theme = 2;              // theme::Mode: 2 dark, 3 OLED (JSON "theme": "dark"; old "system"/"light" load as dark)
    uint32_t accent = 0x7389A9;  // accent colour 0xRRGGBB (JSON "accent": "#7389A9"; steel blue since 1.9)
    int glass = 0;               // theme::Glass: 0 Liquid Glass, 1 Frosted, 2 Solid (JSON "glass": "liquid")
    int glowDark = 0;            // Liquid Glass light behind the glass, % (0..140), Dark theme (JSON "glowDark")
    int glowOled = 25;           // the same for OLED, 0..100 (JSON "glowOled")
    int strengthDark = 100;      // Liquid Glass strength %, Dark (0..150; JSON "strengthDark")
    int strengthOled = 20;       // the same for OLED (JSON "strengthOled")
    int zoom = 100;              // the main window's zoom, % (67..150: 67 75 80 90 100 110 125 150; JSON "zoom")
};

struct Config {
    std::vector<Profile> profiles;
    std::vector<Macro> macros;
    std::vector<MouseModel> models;  // every mouse seen so far
    std::vector<KeyboardModel> keyboards;  // every keyboard seen so far
    std::vector<WheelModel> wheels;        // every racing wheel seen so far
    std::string lastMouse;           // key of the last connected mouse
    bool addedSkipper = false;       // the "Skip dialogues" macro was added once
    std::string lastVersion;         // Plume version that last ran (shows "What's new" after an update)
    Settings s;
    int nextId = 100;

    const MouseModel* model(const std::string& key) const;
    // Moves everything saved for mouse `from` to mouse `to` (one physical mouse saved twice): settings in every
    // profile, its model entry and lastMouse. Where both have settings in a profile, `to` keeps its own, unless
    // `fromWins` (e.g. `from` is the mouse used last, so its settings are the newest).
    void mergeMouse(const std::string& from, const std::string& to, bool fromWins = false);
    // One entry per physical mouse: tidies model keys (spaces, older names like "PRO X SUPERLIGHT 2") and merges
    // entries that are the same mouse (same key ignoring case/spacing, or same hardware ID). The merged entry takes
    // the model's proper name; the settings of the last connected mouse win where both have some. Returns how many keys it changed (0 = already clean).
    int dedupeMice(const std::string& prefer = {});  // `prefer`: keeper when it is one of the duplicates
    // Settings of `p` for mouse `key`, created (adapted from the profile's other mice) if missing.
    MouseSettings& mouseSettings(Profile& p, const std::string& key);
    const KeyboardModel* keyboard(const std::string& key) const;
    const WheelModel* wheel(const std::string& key) const;
    // created from the Desktop profile's settings (or defaults) when missing
    KeyboardSettings& keyboardSettings(Profile& p, const std::string& key);
    WheelSettings& wheelSettings(Profile& p, const std::string& key);
};

Config defaultConfig();
// false = no config.json yet (first run). If the file exists but can't be read (locked by another program,
// a short read), loadConfig retries for a moment; if it still can't, it returns true with defaults and
// sets configUnreadable, and saveConfig then refuses to write so the user's real settings aren't replaced.
bool loadConfig(Config& c);
bool saveConfig(const Config& c);
extern bool configUnreadable;
std::wstring configDir();

// Helpers
const char* actName(Act a);
const char* mouseBtnName(int b);
const char* stepKindName(StepKind k);
std::string vkName(int vk);
std::string bindingSummary(const Binding& b, const Config& c);
std::string buttonName(int id, const MouseModel* m);
std::string keyName(int id);  // G1 / M2 / MR / "Wheel button 3"
std::string toUtf8(const std::wstring& w);
std::wstring toWide(const std::string& s);
