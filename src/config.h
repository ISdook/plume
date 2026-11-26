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
enum MouseBtn : uint8_t { MBT_LEFT = 0, MBT_RIGHT, MBT_MIDDLE, MBT_BACK, MBT_FORWARD, MBT_WHEEL_UP, MBT_WHEEL_DOWN, MBT_COUNT };

struct Binding {
    Act act = Act::Default;
    uint8_t vk = 0;
    uint8_t mods = 0;
    uint8_t mouse = 0;
    int macro = -1;
};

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
    std::vector<DpiRange> dpi{{100, 25600, 50}};
    std::vector<int> rates{125, 250, 500, 1000};
    std::vector<ExtraButton> buttons;  // buttons besides left/right/middle/back/forward
    int dpiMin() const;
    int dpiMax() const;
    int snapDpi(int v) const;              // nearest DPI the mouse supports
    int stepDpi(int v, int dir) const;     // next supported DPI up (+1) or down (-1)
    int bestRate() const;                  // default polling rate for a new mouse
    const ExtraButton* button(int id) const;
};
MouseModel genericModel();
// Friendly model name from the product IDs the mouse reports (wireless WPID / USB PID),
// falling back to the name the mouse gives itself. Superlight models drop the "PRO X" prefix.
std::string modelNameFor(const std::vector<uint16_t>& pids, const std::string& reportedName);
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
    bool runAsAdmin = false;
    bool autoSwitch = true;
    bool restoreOnboard = true;
    bool osd = true;
    bool closeToTray = true;
    bool trayBattery = true;  // tray icon shows the battery % instead of the app icon
    bool autoUpdate = true;   // install new GitHub releases automatically (only outside games)
};

struct Config {
    std::vector<Profile> profiles;
    std::vector<Macro> macros;
    std::vector<MouseModel> models;  // every mouse seen so far
    std::string lastMouse;           // key of the last connected mouse
    bool addedSkipper = false;       // the "Skip dialogues" macro was added once
    std::string lastVersion;         // Plume version that last ran (shows "What's new" after an update)
    Settings s;
    int nextId = 100;

    const MouseModel* model(const std::string& key) const;
    // Settings of `p` for mouse `key`, created (adapted from the profile's other mice) if missing.
    MouseSettings& mouseSettings(Profile& p, const std::string& key);
};

Config defaultConfig();
bool loadConfig(Config& c);
bool saveConfig(const Config& c);
std::wstring configDir();

// Helpers
const char* actName(Act a);
const char* mouseBtnName(int b);
const char* stepKindName(StepKind k);
std::string vkName(int vk);
std::string bindingSummary(const Binding& b, const Config& c);
std::string buttonName(int id, const MouseModel* m);
std::string toUtf8(const std::wstring& w);
std::wstring toWide(const std::string& s);
