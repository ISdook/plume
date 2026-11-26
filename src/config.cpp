#include "config.h"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include "../third_party/json.hpp"

using json = nlohmann::json;

std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::wstring configDir() {
    wchar_t* p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) {
        dir = std::wstring(p) + L"\\Plume";
        CoTaskMemFree(p);
    } else {
        dir = L".\\Plume";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

// ---------- model names ----------
// Product IDs from Logitech's own model IDs (wireless WPID and USB PID), as published by OpenLogi / libratbag.
std::string modelNameFor(const std::vector<uint16_t>& pids, const std::string& reported) {
    static const struct {
        uint16_t pid;
        const char* name;
    } known[] = {
        {0x4093, "SUPERLIGHT"},         {0xC094, "SUPERLIGHT"},           // PRO X SUPERLIGHT (v1)
        {0x40A9, "SUPERLIGHT 2"},       {0xC09B, "SUPERLIGHT 2"},         // PRO X SUPERLIGHT 2
        {0x40B8, "SUPERLIGHT 2 DEX"},   {0xC0A0, "SUPERLIGHT 2 DEX"},
        {0x40B7, "SUPERLIGHT 2c"},      {0xC09F, "SUPERLIGHT 2c"},
        {0x40BD, "SUPERSTRIKE"},        {0xC0A8, "SUPERSTRIKE"},          // PRO X2 SUPERSTRIKE
        {0x4079, "PRO Wireless"},       {0xC088, "PRO Wireless"},
        {0x409F, "G502 X LIGHTSPEED"},  {0xC098, "G502 X LIGHTSPEED"},
        {0x4099, "G502 X PLUS"},        {0xC095, "G502 X PLUS"},
        {0xC099, "G502 X"},             {0x407F, "G502 LIGHTSPEED"},      {0xC08B, "G502 HERO"},
        {0x40BB, "G305 X SUPERLIGHT"},  {0xC0A4, "G305 X SUPERLIGHT"},    {0x4074, "G305"},
        {0x40BC, "G304 X LIGHTSPEED"},  {0xC0A7, "G304 X LIGHTSPEED"},
        {0x40B1, "G309 LIGHTSPEED"},    {0x409D, "G705"},                 {0xC096, "G705"},
        {0x4086, "G703 LIGHTSPEED"},    {0x4070, "G703"},                 {0x4087, "G903 LIGHTSPEED"},
        {0x4067, "G903"},               {0x406C, "G603"},                 {0x405D, "G403"},
    };
    for (uint16_t pid : pids)
        for (auto& k : known)
            if (k.pid == pid) return k.name;
    // unknown product: tidy up the reported name
    std::string n = reported, up = reported;
    for (auto& ch : up) ch = (char)toupper((unsigned char)ch);
    if (up == "PRO X 2" || up == "PRO X 2 LIGHTSPEED") return "SUPERLIGHT 2";
    size_t sl = up.find("SUPERLIGHT");
    if (sl != std::string::npos) return n.substr(sl);  // "PRO X SUPERLIGHT 2" -> "SUPERLIGHT 2"
    return n;
}

// ---------- mouse models ----------
// DPI description stream: big-endian words; a word >= 0xE000 is "range with step (word & 0x1FFF)
// up to the next word", 0x0000 ends the list.
std::vector<DpiRange> parseDpiStream(const std::vector<uint8_t>& b) {
    std::vector<DpiRange> out;
    int pending = -1;
    bool pendingIsEnd = false;
    size_t i = 0;
    while (i + 1 < b.size()) {
        int v = (b[i] << 8) | b[i + 1];
        if (!v) break;
        if (v >= 0xE000) {
            int step = v & 0x1FFF;
            if (pending < 0 || i + 3 >= b.size() || !step) break;
            int to = (b[i + 2] << 8) | b[i + 3];
            if (to < pending || to >= 0xE000) break;
            if (!pendingIsEnd && !out.empty() && out.back().from == pending && out.back().to == pending) out.pop_back();
            out.push_back({pending, to, step});
            pending = to;
            pendingIsEnd = true;
            i += 4;
        } else {
            out.push_back({v, v, 1});
            pending = v;
            pendingIsEnd = false;
            i += 2;
        }
    }
    return out;
}
bool streamTerminated(const std::vector<uint8_t>& b) {
    for (size_t i = 0; i + 1 < b.size(); i += 2) {
        int v = (b[i] << 8) | b[i + 1];
        if (!v) return true;
        if (v >= 0xE000) i += 2;  // skip the range's upper bound
    }
    return false;
}


MouseModel genericModel() {
    MouseModel m;
    m.key = "";
    m.dpi = {{100, 25600, 50}};
    m.rates = {125, 250, 500, 1000};
    m.buttons = {{BTN_DPI, "DPI button", Binding{Act::DpiCycle}}};
    return m;
}

int MouseModel::dpiMin() const {
    int v = 1 << 30;
    for (auto& r : dpi) v = std::min(v, r.from);
    return dpi.empty() ? 100 : v;
}
int MouseModel::dpiMax() const {
    int v = 0;
    for (auto& r : dpi) v = std::max(v, r.to);
    return dpi.empty() ? 25600 : v;
}
int MouseModel::snapDpi(int v) const {
    if (dpi.empty()) return std::clamp(v, 100, 25600);
    int best = dpi[0].from, bestD = 1 << 30;
    for (auto& r : dpi) {
        int c;
        if (v <= r.from) c = r.from;
        else if (v >= r.to) c = r.to;
        else {
            int st = std::max(1, r.step);
            c = r.from + ((v - r.from + st / 2) / st) * st;
            c = std::min(c, r.to);
        }
        int d = std::abs(c - v);
        if (d < bestD || (d == bestD && c < best)) best = c, bestD = d;
    }
    return best;
}
int MouseModel::stepDpi(int v, int dir) const {
    int best = v;
    int bestD = 1 << 30;
    for (auto& r : dpi) {
        int st = std::max(1, r.step), c;
        if (dir > 0) {
            if (v < r.from) c = r.from;
            else if (v >= r.to) continue;
            else c = std::min(r.to, r.from + ((v - r.from) / st + 1) * st);
        } else {
            if (v > r.to) c = r.to;
            else if (v <= r.from) continue;
            else c = std::max(r.from, r.from + ((v - r.from - 1) / st) * st);
        }
        int d = std::abs(c - v);
        if (d > 0 && d < bestD) best = c, bestD = d;
    }
    return best;
}
int MouseModel::bestRate() const {
    int best = 0;
    for (int r : rates)
        if (r <= 2000) best = std::max(best, r);
    if (!best && !rates.empty()) best = *std::min_element(rates.begin(), rates.end());
    return best ? best : 1000;
}
const ExtraButton* MouseModel::button(int id) const {
    for (auto& b : buttons)
        if (b.id == id) return &b;
    return nullptr;
}

const MouseModel* Config::model(const std::string& key) const {
    for (auto& m : models)
        if (m.key == key) return &m;
    return nullptr;
}

MouseSettings& Config::mouseSettings(Profile& p, const std::string& key) {
    auto it = p.mice.find(key);
    if (it != p.mice.end()) return it->second;
    MouseModel gm = genericModel();
    const MouseModel* m = model(key);
    if (!m) m = &gm;

    // start from this profile's settings for another mouse, so DPI stages and button choices carry over
    const MouseSettings* src = nullptr;
    if (!lastMouse.empty() && lastMouse != key && p.mice.count(lastMouse)) src = &p.mice[lastMouse];
    else if (p.mice.count("")) src = &p.mice[""];
    else if (!p.mice.empty()) src = &p.mice.begin()->second;

    MouseSettings ms;
    ms.bind[BTN_DPI] = Binding{};
    if (src) {
        ms.stages = src->stages;
        ms.defaultStage = src->defaultStage;
        ms.shiftDpi = src->shiftDpi;
        for (int id = 0; id <= BTN_DPI; ++id) {
            auto b = src->bind.find(id);
            if (b != src->bind.end()) ms.bind[id] = b->second;
        }
    }
    // fit everything to what this mouse supports
    for (auto& s : ms.stages) s = m->snapDpi(s);
    if (ms.stages.empty()) ms.stages = {m->snapDpi(800)};
    ms.defaultStage = std::clamp(ms.defaultStage, 0, (int)ms.stages.size() - 1);
    ms.shiftDpi = m->snapDpi(ms.shiftDpi);
    ms.pollHz = m->bestRate();
    if (!m->button(BTN_DPI)) ms.bind.erase(BTN_DPI);
    for (auto b = ms.bind.begin(); b != ms.bind.end();)
        b = (b->second.act == Act::Default) ? ms.bind.erase(b) : std::next(b);
    return p.mice[key] = ms;
}

Config defaultConfig() {
    Config c;
    Profile d;
    d.id = 1;
    d.name = "Desktop";
    c.profiles.push_back(d);

    c.macros.push_back(makeDialogueSkipper(2));
    c.addedSkipper = true;
    c.nextId = 100;
    return c;
}

// ---------- macro templates ----------
void buildSteps(Macro& m) {
    int ps = std::clamp(m.perSecond, 1, 50);
    int period = 1000 / ps;
    int hold = std::min(15, period / 2);
    static const int modVk[4] = {VK_LCONTROL, VK_LSHIFT, VK_LMENU, VK_LWIN};
    switch (m.kind) {
        case MacroKind::Clicker:
            m.steps = {{StepKind::MouseDown, m.clickButton}, {StepKind::Delay, hold}, {StepKind::MouseUp, m.clickButton}};
            m.repeatGapMs = std::max(1, period - hold);
            break;
        case MacroKind::KeySpam:
            m.steps = {{StepKind::KeyDown, m.keyVk}, {StepKind::Delay, hold}, {StepKind::KeyUp, m.keyVk}};
            m.repeatGapMs = std::max(1, period - hold);
            break;
        case MacroKind::Combo:
            m.steps.clear();
            for (int i = 0; i < 4; ++i)
                if (m.keyMods & (1 << i)) m.steps.push_back({StepKind::KeyDown, modVk[i]}), m.steps.push_back({StepKind::Delay, 10});
            m.steps.push_back({StepKind::KeyDown, m.keyVk});
            m.steps.push_back({StepKind::Delay, 30});
            m.steps.push_back({StepKind::KeyUp, m.keyVk});
            for (int i = 3; i >= 0; --i)
                if (m.keyMods & (1 << i)) m.steps.push_back({StepKind::Delay, 10}), m.steps.push_back({StepKind::KeyUp, modVk[i]});
            break;
        default: break;
    }
}

Macro makeTemplate(MacroKind kind, int id) {
    Macro m;
    m.id = id;
    m.kind = kind;
    switch (kind) {
        case MacroKind::Clicker:
            m.name = "Auto-clicker";
            m.mode = MacroMode::Toggle;
            m.perSecond = 10;
            break;
        case MacroKind::KeySpam:
            m.name = "Spam a key";
            m.mode = MacroMode::Toggle;
            m.keyVk = 'F';
            m.perSecond = 8;
            break;
        case MacroKind::Combo:
            m.name = "Key combo";
            m.mode = MacroMode::Once;
            m.keyVk = 'C';
            m.keyMods = MOD_CTRL_;
            break;
        default:
            m.name = "My macro";
            m.mode = MacroMode::Once;
            break;
    }
    buildSteps(m);
    return m;
}

// Spams left clicks to get through dialogue in games without a skip button. F8 starts/stops it.
Macro makeDialogueSkipper(int id) {
    Macro m = makeTemplate(MacroKind::Clicker, id);
    m.name = "Skip dialogues (gacha)";
    m.perSecond = 10;
    m.builtIn = true;
    m.hotkeyVk = VK_F8;
    buildSteps(m);
    return m;
}

std::string hotkeyName(int vk, int mods) {
    if (!vk) return "None";
    std::string s;
    if (mods & MOD_CTRL_) s += "Ctrl + ";
    if (mods & MOD_SHIFT_) s += "Shift + ";
    if (mods & MOD_ALT_) s += "Alt + ";
    if (mods & MOD_WIN_) s += "Win + ";
    return s + vkName(vk);
}

// ---------- JSON ----------
static json toJ(const Binding& b) {
    return json{{"act", (int)b.act}, {"vk", b.vk}, {"mods", b.mods}, {"mouse", b.mouse}, {"macro", b.macro}};
}
static Binding bindFromJ(const json& j) {
    Binding b;
    if (!j.is_object()) return b;
    int a = j.value("act", 0);
    b.act = (a >= 0 && a < (int)Act::COUNT) ? (Act)a : Act::Default;
    b.vk = (uint8_t)j.value("vk", 0);
    b.mods = (uint8_t)j.value("mods", 0);
    b.mouse = (uint8_t)j.value("mouse", 0);
    b.macro = j.value("macro", -1);
    return b;
}
static json toJ(const MouseSettings& s) {
    json jb = json::array();
    for (auto& kv : s.bind)
        if (kv.second.act != Act::Default) {
            json b = toJ(kv.second);
            b["id"] = kv.first;
            jb.push_back(b);
        }
    return json{{"stages", s.stages}, {"defaultStage", s.defaultStage}, {"shiftDpi", s.shiftDpi}, {"pollHz", s.pollHz}, {"bind", jb}};
}
static MouseSettings settingsFromJ(const json& j, bool oldFormat) {
    MouseSettings s;
    s.stages = j.value("stages", std::vector<int>{800});
    if (s.stages.empty()) s.stages = {800};
    if (s.stages.size() > 5) s.stages.resize(5);
    s.defaultStage = std::clamp(j.value("defaultStage", 0), 0, (int)s.stages.size() - 1);
    s.shiftDpi = j.value("shiftDpi", 400);
    s.pollHz = j.value("pollHz", 1000);
    auto jb = j.value("bind", json::array());
    for (size_t i = 0; i < jb.size(); ++i) {
        Binding b = bindFromJ(jb[i]);
        int id = oldFormat ? (int)i : jb[i].value("id", -1);  // v1 stored [middle, back, forward, dpi]
        if (id >= 0 && b.act != Act::Default) s.bind[id] = b;
    }
    return s;
}

bool saveConfig(const Config& c) {
    json j;
    j["version"] = 2;
    j["nextId"] = c.nextId;
    j["lastMouse"] = c.lastMouse;
    j["addedSkipper"] = c.addedSkipper;
    j["lastVersion"] = c.lastVersion;
    j["settings"] = {{"startWithWindows", c.s.startWithWindows}, {"runAsAdmin", c.s.runAsAdmin},
                     {"autoSwitch", c.s.autoSwitch},             {"restoreOnboard", c.s.restoreOnboard},
                     {"osd", c.s.osd},                           {"closeToTray", c.s.closeToTray},
                     {"trayBattery", c.s.trayBattery},           {"autoUpdate", c.s.autoUpdate}};
    j["profiles"] = json::array();
    for (auto& p : c.profiles) {
        json mice = json::object();
        for (auto& kv : p.mice) mice[kv.first] = toJ(kv.second);
        j["profiles"].push_back({{"id", p.id}, {"name", p.name}, {"exes", p.exes}, {"mice", mice}});
    }
    j["models"] = json::array();
    for (auto& m : c.models) {
        json dpi = json::array(), btns = json::array();
        for (auto& r : m.dpi) dpi.push_back({r.from, r.to, r.step});
        for (auto& b : m.buttons) btns.push_back({{"id", b.id}, {"name", b.name}, {"stock", toJ(b.stock)}});
        j["models"].push_back({{"key", m.key}, {"dpi", dpi}, {"rates", m.rates}, {"buttons", btns}});
    }
    j["macros"] = json::array();
    for (auto& m : c.macros) {
        json js = json::array();
        for (auto& s : m.steps) js.push_back({(int)s.kind, s.value});
        j["macros"].push_back({{"id", m.id}, {"name", m.name}, {"mode", (int)m.mode}, {"gap", m.repeatGapMs}, {"steps", js},
                               {"kind", (int)m.kind}, {"click", m.clickButton}, {"perSecond", m.perSecond},
                               {"key", m.keyVk}, {"keyMods", m.keyMods}, {"hotkey", m.hotkeyVk}, {"hotkeyMods", m.hotkeyMods},
                               {"enabled", m.enabled}, {"builtIn", m.builtIn}});
    }
    std::wstring dir = configDir();
    std::wstring tmp = dir + L"\\config.json.tmp", dst = dir + L"\\config.json";
    {
        std::string data = j.dump(2);
        HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return false;
        DWORD w = 0;
        BOOL ok = WriteFile(f, data.data(), (DWORD)data.size(), &w, nullptr) && w == data.size();
        FlushFileBuffers(f);
        CloseHandle(f);
        if (!ok) return false;
    }
    return MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

bool loadConfig(Config& c) {
    std::wstring path = configDir() + L"\\config.json";
    std::string data;
    {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            c = defaultConfig();
            return false;
        }
        LARGE_INTEGER sz{};
        GetFileSizeEx(f, &sz);
        data.resize((size_t)std::min<LONGLONG>(sz.QuadPart, 16 << 20));
        DWORD r = 0;
        ReadFile(f, data.data(), (DWORD)data.size(), &r, nullptr);
        data.resize(r);
        CloseHandle(f);
    }
    try {
        json j = json::parse(data);
        Config n;
        n.nextId = j.value("nextId", 100);
        n.lastMouse = j.value("lastMouse", "");
        n.addedSkipper = j.value("addedSkipper", false);
        n.lastVersion = j.value("lastVersion", "");
        if (j.contains("settings")) {
            auto& s = j["settings"];
            n.s.startWithWindows = s.value("startWithWindows", true);
            n.s.runAsAdmin = s.value("runAsAdmin", false);
            n.s.autoSwitch = s.value("autoSwitch", true);
            n.s.restoreOnboard = s.value("restoreOnboard", true);
            n.s.osd = s.value("osd", true);
            n.s.closeToTray = s.value("closeToTray", true);
            n.s.trayBattery = s.value("trayBattery", true);
            n.s.autoUpdate = s.value("autoUpdate", true);
        }
        for (auto& jp : j.value("profiles", json::array())) {
            Profile p;
            p.id = jp.value("id", 0);
            p.name = jp.value("name", "Profile");
            p.exes = jp.value("exes", std::vector<std::string>{});
            if (jp.contains("mice")) {
                for (auto& kv : jp["mice"].items()) p.mice[kv.key()] = settingsFromJ(kv.value(), false);
            } else if (jp.contains("stages")) {
                p.mice[""] = settingsFromJ(jp, true);  // version 1 file: becomes the template for any mouse
            }
            n.profiles.push_back(p);
        }
        for (auto& jm : j.value("models", json::array())) {
            MouseModel m;
            m.key = jm.value("key", "");
            m.dpi.clear();
            for (auto& r : jm.value("dpi", json::array()))
                if (r.is_array() && r.size() == 3) m.dpi.push_back({r[0].get<int>(), r[1].get<int>(), std::max(1, r[2].get<int>())});
            if (m.dpi.empty()) m.dpi = {{100, 25600, 50}};
            m.rates = jm.value("rates", std::vector<int>{125, 250, 500, 1000});
            for (auto& jb : jm.value("buttons", json::array()))
                m.buttons.push_back({jb.value("id", 0), jb.value("name", std::string("Button")), bindFromJ(jb.value("stock", json::object()))});
            if (!m.key.empty()) n.models.push_back(m);
        }
        for (auto& jm : j.value("macros", json::array())) {
            Macro m;
            m.id = jm.value("id", 0);
            m.name = jm.value("name", "Macro");
            int mode = jm.value("mode", 0);
            m.mode = (mode >= 0 && mode <= 2) ? (MacroMode)mode : MacroMode::Once;
            m.repeatGapMs = jm.value("gap", 0);
            for (auto& js : jm.value("steps", json::array())) {
                if (!js.is_array() || js.size() < 2) continue;
                int k = js[0].get<int>();
                if (k < 0 || k >= (int)StepKind::COUNT) continue;
                m.steps.push_back({(StepKind)k, js[1].get<int>()});
            }
            int kind = jm.value("kind", 0);
            m.kind = (kind >= 0 && kind <= 3) ? (MacroKind)kind : MacroKind::Custom;
            m.clickButton = jm.value("click", (int)MBT_LEFT);
            m.perSecond = jm.value("perSecond", 10);
            m.keyVk = jm.value("key", 0);
            m.keyMods = jm.value("keyMods", 0);
            m.hotkeyVk = jm.value("hotkey", 0);
            m.hotkeyMods = jm.value("hotkeyMods", 0);
            m.enabled = jm.value("enabled", true);
            m.builtIn = jm.value("builtIn", false);
            if (m.kind != MacroKind::Custom) buildSteps(m);
            n.macros.push_back(m);
        }
        if (n.profiles.empty()) n.profiles = defaultConfig().profiles;
        // the gacha dialogue skipper is built in: make sure there is exactly one, first in the list
        {
            auto isB = [](const Macro& x) { return x.builtIn; };
            auto it = std::find_if(n.macros.begin(), n.macros.end(), isB);
            if (it == n.macros.end())  // 1.4.x: adopt the one we added before (unchanged name), else add it again
                it = std::find_if(n.macros.begin(), n.macros.end(),
                                  [](const Macro& x) { return x.name == "Skip dialogues" && x.kind == MacroKind::Clicker; });
            if (it == n.macros.end()) {
                n.macros.insert(n.macros.begin(), makeDialogueSkipper(n.nextId++));
            } else {
                Macro b = *it;
                b.builtIn = true;
                if (b.name == "Skip dialogues") b.name = "Skip dialogues (gacha)";
                n.macros.erase(it);
                for (auto& x : n.macros) x.builtIn = false;
                n.macros.insert(n.macros.begin(), b);
            }
            n.addedSkipper = true;
        }
        c = n;
        return true;
    } catch (...) {
        // keep a copy of the broken file and start fresh
        CopyFileW(path.c_str(), (path + L".broken").c_str(), FALSE);
        c = defaultConfig();
        return false;
    }
}

// ---------- names ----------
const char* actName(Act a) {
    switch (a) {
        case Act::Default: return "Default";
        case Act::Disabled: return "Disabled";
        case Act::Key: return "Keyboard key";
        case Act::Mouse: return "Mouse button";
        case Act::Macro: return "Macro";
        case Act::DpiUp: return "DPI up";
        case Act::DpiDown: return "DPI down";
        case Act::DpiCycle: return "DPI cycle";
        case Act::DpiShift: return "DPI shift (sniper)";
        default: return "?";
    }
}
const char* mouseBtnName(int b) {
    static const char* n[] = {"Left click", "Right click", "Middle click", "Back", "Forward", "Scroll up", "Scroll down"};
    return (b >= 0 && b < MBT_COUNT) ? n[b] : "?";
}
const char* stepKindName(StepKind k) {
    switch (k) {
        case StepKind::KeyDown: return "Key down";
        case StepKind::KeyUp: return "Key up";
        case StepKind::MouseDown: return "Mouse down";
        case StepKind::MouseUp: return "Mouse up";
        case StepKind::Delay: return "Delay";
        default: return "?";
    }
}

std::string vkName(int vk) {
    switch (vk) {
        case 0: return "None";
        case VK_LCONTROL: return "Left Ctrl";
        case VK_RCONTROL: return "Right Ctrl";
        case VK_CONTROL: return "Ctrl";
        case VK_LSHIFT: return "Left Shift";
        case VK_RSHIFT: return "Right Shift";
        case VK_SHIFT: return "Shift";
        case VK_LMENU: return "Left Alt";
        case VK_RMENU: return "Right Alt";
        case VK_MENU: return "Alt";
        case VK_LWIN: return "Left Win";
        case VK_RWIN: return "Right Win";
        case VK_SPACE: return "Space";
        case VK_RETURN: return "Enter";
        case VK_ESCAPE: return "Esc";
        case VK_TAB: return "Tab";
        case VK_BACK: return "Backspace";
        case VK_CAPITAL: return "Caps Lock";
        case VK_UP: return "Up";
        case VK_DOWN: return "Down";
        case VK_LEFT: return "Left";
        case VK_RIGHT: return "Right";
        case VK_INSERT: return "Insert";
        case VK_DELETE: return "Delete";
        case VK_HOME: return "Home";
        case VK_END: return "End";
        case VK_PRIOR: return "Page Up";
        case VK_NEXT: return "Page Down";
        case VK_SNAPSHOT: return "Print Screen";
        case VK_PAUSE: return "Pause";
        case VK_SCROLL: return "Scroll Lock";
        case VK_NUMLOCK: return "Num Lock";
        case VK_MEDIA_PLAY_PAUSE: return "Play / Pause";
        case VK_MEDIA_NEXT_TRACK: return "Next track";
        case VK_MEDIA_PREV_TRACK: return "Previous track";
        case VK_MEDIA_STOP: return "Stop media";
        case VK_VOLUME_UP: return "Volume up";
        case VK_VOLUME_DOWN: return "Volume down";
        case VK_VOLUME_MUTE: return "Mute";
        case VK_BROWSER_BACK: return "Browser back";
        case VK_BROWSER_FORWARD: return "Browser forward";
        case VK_APPS: return "Menu";
        case VK_MULTIPLY: return "Num *";
        case VK_ADD: return "Num +";
        case VK_SUBTRACT: return "Num -";
        case VK_DECIMAL: return "Num .";
        case VK_DIVIDE: return "Num /";
        case VK_OEM_1: return ";";
        case VK_OEM_PLUS: return "=";
        case VK_OEM_COMMA: return ",";
        case VK_OEM_MINUS: return "-";
        case VK_OEM_PERIOD: return ".";
        case VK_OEM_2: return "/";
        case VK_OEM_3: return "`";
        case VK_OEM_4: return "[";
        case VK_OEM_5: return "\\";
        case VK_OEM_6: return "]";
        case VK_OEM_7: return "'";
    }
    if (vk >= 'A' && vk <= 'Z') return std::string(1, (char)vk);
    if (vk >= '0' && vk <= '9') return std::string(1, (char)vk);
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Num " + std::to_string(vk - VK_NUMPAD0);
    char buf[16];
    snprintf(buf, sizeof buf, "Key 0x%02X", vk);
    return buf;
}

std::string bindingSummary(const Binding& b, const Config& c) {
    switch (b.act) {
        case Act::Key: {
            std::string s;
            if (b.mods & MOD_CTRL_) s += "Ctrl + ";
            if (b.mods & MOD_SHIFT_) s += "Shift + ";
            if (b.mods & MOD_ALT_) s += "Alt + ";
            if (b.mods & MOD_WIN_) s += "Win + ";
            return s + vkName(b.vk);
        }
        case Act::Mouse: return mouseBtnName(b.mouse);
        case Act::Macro:
            for (auto& m : c.macros)
                if (m.id == b.macro) return "Macro: " + m.name;
            return "Macro: (missing)";
        default: return actName(b.act);
    }
}

std::string buttonName(int id, const MouseModel* m) {
    switch (id) {
        case BTN_MIDDLE: return "Middle click (wheel)";
        case BTN_BACK: return "Back (side button)";
        case BTN_FORWARD: return "Forward (side button)";
    }
    if (m)
        if (auto* b = m->button(id)) return b->name;
    if (id == BTN_DPI) return "DPI button";
    if (id >= BTN_CID_BASE) return "Button " + std::to_string(id - BTN_CID_BASE);
    if (id >= BTN_SLOT_BASE) return "G" + std::to_string(id - BTN_SLOT_BASE + 1);
    return "Button";
}
