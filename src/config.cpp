#include "config.h"
#include "theme.h"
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
static bool knownModelName(const std::string& n) {
    for (auto& k : known)
        if (n == k.name) return true;
    return false;
}

std::string modelNameFor(const std::vector<uint16_t>& pids, const std::string& reported) {
    for (uint16_t pid : pids)
        for (auto& k : known)
            if (k.pid == pid) return k.name;
    // unknown product: tidy up the reported name
    std::string n = reported, up = reported;
    for (auto& ch : up) ch = (char)toupper((unsigned char)ch);
    if (up == "PRO X 2" || up == "PRO X 2 LIGHTSPEED") return "SUPERLIGHT 2";
    size_t sl = up.find("SUPERLIGHT");
    // "PRO X SUPERLIGHT 2" -> "SUPERLIGHT 2" (only PRO names: a new "G305 X SUPERLIGHT" is not a SUPERLIGHT)
    if (sl != std::string::npos && up.rfind("PRO", 0) == 0) return n.substr(sl);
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

std::string tidyModelKey(const std::string& key) {
    std::string t;
    for (char ch : key) {
        bool sp = ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == 0;
        if (sp) {
            if (!t.empty() && t.back() != ' ') t += ' ';
        } else {
            t += ch;
        }
    }
    while (!t.empty() && t.back() == ' ') t.pop_back();
    // older Plume saved some mice under the name they report ("PRO X SUPERLIGHT 2", "PRO X 2"): map only those
    // onto their model name, never other names that merely contain a model name (e.g. "G305 X SUPERLIGHT")
    std::string up = t;
    for (auto& ch : up) ch = (char)toupper((unsigned char)ch);
    if (!knownModelName(t) && up.rfind("PRO X", 0) == 0) {
        std::string m = modelNameFor({}, t);
        if (knownModelName(m)) return m;
    }
    return t;
}
static std::string foldKey(const std::string& k) {
    std::string u = tidyModelKey(k);
    for (auto& ch : u) ch = (char)toupper((unsigned char)ch);
    return u;
}

void Config::mergeMouse(const std::string& from, const std::string& to, bool fromWins) {
    if (from == to) return;
    for (auto& p : profiles) {
        auto it = p.mice.find(from);
        if (it == p.mice.end()) continue;
        if (fromWins || !p.mice.count(to)) p.mice[to] = it->second;  // the saved settings move over
        p.mice.erase(from);
    }
    // the model entry: keep `to`'s (newest read of the mouse); take over what only `from` knows
    int fi = -1, ti = -1;
    for (int i = 0; i < (int)models.size(); ++i) {
        if (models[i].key == from && fi < 0) fi = i;
        if (models[i].key == to && ti < 0) ti = i;
    }
    if (fi >= 0) {
        if (ti < 0) {
            models[fi].key = to;
        } else {
            if (models[ti].hwId.empty()) models[ti].hwId = models[fi].hwId;
            models.erase(models.begin() + fi);
        }
    }
    if (lastMouse == from) lastMouse = to;
}

int Config::dedupeMice(const std::string& prefer) {
    int merged = 0;
    // 1. tidy every key (models and every profile's settings), merging the ones that become the same
    std::vector<std::string> keys;
    for (auto& m : models) keys.push_back(m.key);
    for (auto& p : profiles)
        for (auto& kv : p.mice)
            if (!kv.first.empty()) keys.push_back(kv.first);
    for (auto& k : keys) {
        std::string t = tidyModelKey(k);
        if (!t.empty() && t != k) {
            mergeMouse(k, t, k == lastMouse);
            ++merged;
        }
    }
    // 2. same mouse under keys that differ only by case, or with the same hardware ID: merge into one entry.
    // The keeper is the last connected mouse's entry if it is one of them, else the first one seen.
    for (size_t i = 0; i < models.size(); ++i) {
        for (size_t j = i + 1; j < models.size();) {
            const MouseModel &a = models[i], &b = models[j];
            bool same = foldKey(a.key) == foldKey(b.key) || (!a.hwId.empty() && a.hwId == b.hwId);
            if (!same) {
                ++j;
                continue;
            }
            // name: the connected mouse's own key, else a proper model name, else the last used, else the first
            std::string keep = a.key;
            if (!prefer.empty() && (a.key == prefer || b.key == prefer)) keep = prefer;
            else if (knownModelName(a.key) != knownModelName(b.key)) keep = knownModelName(a.key) ? a.key : b.key;
            else if (b.key == lastMouse) keep = b.key;
            std::string drop = keep == a.key ? b.key : a.key;
            if (keep == drop) {  // the very same key twice: just drop the second entry
                if (models[i].hwId.empty()) models[i].hwId = models[j].hwId;
                models.erase(models.begin() + j);
            } else {
                mergeMouse(drop, keep, drop == lastMouse);  // the settings of the mouse used last are the newest
            }
            ++merged;
            j = i + 1;  // the list changed: look again from just after i
        }
    }
    // 3. settings saved under a key that differs from its model's only by case
    for (auto& p : profiles) {
        std::vector<std::pair<std::string, std::string>> moves;
        for (auto& kv : p.mice) {
            if (kv.first.empty() || model(kv.first)) continue;
            for (auto& m : models)
                if (foldKey(m.key) == foldKey(kv.first)) moves.push_back({kv.first, m.key});
        }
        for (auto& mv : moves) {
            auto it = p.mice.find(mv.first);
            if (it == p.mice.end()) continue;
            if (!p.mice.count(mv.second)) p.mice[mv.second] = it->second;
            p.mice.erase(it);
        }
    }
    if (!lastMouse.empty()) {
        for (auto& m : models)
            if (foldKey(m.key) == foldKey(lastMouse) && m.key != lastMouse) lastMouse = m.key, ++merged;
    }
    return merged;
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

const KeyboardModel* Config::keyboard(const std::string& key) const {
    for (auto& k : keyboards)
        if (k.key == key) return &k;
    return nullptr;
}
const WheelModel* Config::wheel(const std::string& key) const {
    for (auto& w : wheels)
        if (w.key == key) return &w;
    return nullptr;
}
KeyboardSettings& Config::keyboardSettings(Profile& p, const std::string& key) {
    auto it = p.keyboards.find(key);
    if (it != p.keyboards.end()) return it->second;
    KeyboardSettings ks;
    if (!profiles.empty() && &profiles[0] != &p) {  // a new game profile starts like Desktop
        auto d = profiles[0].keyboards.find(key);
        if (d != profiles[0].keyboards.end()) ks = d->second;
    }
    return p.keyboards[key] = ks;
}
WheelSettings& Config::wheelSettings(Profile& p, const std::string& key) {
    auto it = p.wheels.find(key);
    if (it != p.wheels.end()) return it->second;
    WheelSettings ws;
    if (!profiles.empty() && &profiles[0] != &p) {
        auto d = profiles[0].wheels.find(key);
        if (d != profiles[0].wheels.end()) ws = d->second;
    }
    if (const WheelModel* w = wheel(key)) ws.range = std::clamp(ws.range, w->minRange, w->maxRange);
    return p.wheels[key] = ws;
}

bool LightSettings::touched() const {
    if (perKeyOn || brightness >= 0) return true;
    for (auto& kv : zones)
        if (kv.second.effect >= 0) return true;
    return false;
}

const char* effectName(int fx) {
    switch (fx) {
        case FX_OFF: return "Off";
        case FX_STATIC: return "Fixed colour";
        case FX_PULSE: return "Pulse";
        case FX_CYCLE: return "Colour cycle";
        case FX_WAVE: return "Colour wave";
        case FX_BREATHE: return "Breathing";
        case FX_RIPPLE: return "Ripple";
        case 8: return "Startup effect";
        case 9: return "Demo";
        default: return "Effect";
    }
}

std::string zoneName(int location) {
    switch (location) {
        case 1: return "Main lighting";
        case 2: return "Logo";
        case 3: return "Left side";
        case 4: return "Right side";
        case 5: return "Combined";
        case 6: return "Primary 1";
        case 7: return "Primary 2";
        case 8: return "Primary 3";
        case 9: return "Primary 4";
        case 10: return "Primary 5";
        case 11: return "Primary 6";
        default: return "Zone " + std::to_string(location);
    }
}

std::string keyName(int id) {
    if (id >= KEY_G_BASE && id < KEY_M_BASE) return "G" + std::to_string(id - KEY_G_BASE);
    if (id >= KEY_M_BASE && id < KEY_MR) return "M" + std::to_string(id - KEY_M_BASE);
    if (id == KEY_MR) return "MR (macro record)";
    if (id >= WHEEL_BTN_BASE && id < WHEEL_BTN_END) return "Button " + std::to_string(id - WHEEL_BTN_BASE + 1);
    return "Key";
}


SpyPlan planSpy(const std::string& modelKey, const std::vector<uint8_t>& mapping) {
    SpyPlan out;
    std::vector<uint8_t> table = mapping;
    int count = (int)mapping.size();
    Binding none{};
    auto extra = [&](int slot, int id, const std::string& name, Binding stock) {
        if (slot >= count) return;
        out.buttons.push_back({id, name, stock});
        out.slots.push_back({slot, id});
        table[slot] = 0;
    };
    auto native = [&](int slot, int number) {
        if (slot < count) table[slot] = (uint8_t)number;
    };
    Binding tiltL{Act::Mouse}, tiltR{Act::Mouse};
    tiltL.mouse = MBT_WHEEL_LEFT;
    tiltR.mouse = MBT_WHEEL_RIGHT;
    std::string up = modelKey;
    for (auto& ch : up) ch = (char)toupper((unsigned char)ch);
    if (up.find("G502") != std::string::npos && count >= 11) {
        // G502 / G502 HERO / LIGHTSPEED / X / X PLUS (measured on a G502 X LIGHTSPEED)
        native(2, 3);
        native(3, 4);
        native(5, 5);
        out.nameBack = "G4 (back)";
        out.nameForward = "G5 (forward)";
        extra(4, BTN_SLOT_BASE + 4, "G6 (sniper)", Binding{Act::DpiShift});
        extra(6, BTN_SLOT_BASE + 6, "Wheel tilt left", tiltL);
        extra(7, BTN_SLOT_BASE + 7, "Wheel tilt right", tiltR);
        extra(8, BTN_SLOT_BASE + 8, "G9 (behind the wheel)", Binding{Act::DpiCycle});
        extra(9, BTN_SLOT_BASE + 9, "G8 (DPI up)", Binding{Act::DpiUp});
        extra(10, BTN_SLOT_BASE + 10, "G7 (DPI down)", Binding{Act::DpiDown});
    } else if (up.find("G903") != std::string::npos && count >= 11) {
        Binding b{Act::Mouse};
        b.mouse = MBT_BACK;
        extra(5, BTN_SLOT_BASE + 5, "G6 (right side back)", b);
        b.mouse = MBT_FORWARD;
        extra(6, BTN_SLOT_BASE + 6, "G7 (right side forward)", b);
        extra(7, BTN_SLOT_BASE + 7, "G8 (DPI down)", Binding{Act::DpiDown});
        extra(8, BTN_SLOT_BASE + 8, "G9 (DPI up)", Binding{Act::DpiUp});
        extra(9, BTN_SLOT_BASE + 9, "Wheel tilt left", tiltL);
        extra(10, BTN_SLOT_BASE + 10, "Wheel tilt right", tiltR);
    } else {
        // any other mouse: buttons Windows understands (middle / back / forward) stay as they are,
        // everything else is an extra button
        std::vector<int> ex;
        for (int i = 2; i < count; ++i)
            if (mapping[i] < 3 || mapping[i] > 5) ex.push_back(i);
        if (ex.size() == 1) {
            // PRO / G305 / G703 ...: the one extra button is the DPI button
            extra(ex[0], BTN_DPI, "DPI button", Binding{Act::DpiCycle});
        } else {
            for (int sl : ex) extra(sl, BTN_SLOT_BASE + sl, "Button " + std::to_string(sl + 1), none);
        }
    }
    out.table = table;
    return out;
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
            m.name = "Repeat a key";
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
static json bindsToJ(const std::map<int, Binding>& m) {
    json jb = json::array();
    for (auto& kv : m)
        if (kv.second.act != Act::Default) {
            json b = toJ(kv.second);
            b["id"] = kv.first;
            jb.push_back(b);
        }
    return jb;
}
static void bindsFromJ(const json& jb, std::map<int, Binding>& out) {
    if (!jb.is_array()) return;
    for (auto& x : jb) {
        Binding b = bindFromJ(x);
        int id = x.value("id", -1);
        if (id >= 0 && b.act != Act::Default) out[id] = b;
    }
}
static json toJ(const LightCaps& c) {
    json z = json::array();
    for (auto& zn : c.zones) z.push_back({{"i", zn.index}, {"loc", zn.location}, {"fx", zn.effects}});
    return json{{"f", c.feature}, {"zones", z}, {"perKey", c.perKey}, {"keyIds", c.keyIds}, {"bmax", c.brightnessMax}, {"bmin", c.brightnessMin}};
}
static LightCaps capsFromJ(const json& j) {
    LightCaps c;
    if (!j.is_object()) return c;
    c.feature = j.value("f", 0);
    for (auto& z : j.value("zones", json::array())) {
        LightZone zn;
        zn.index = z.value("i", 0);
        zn.location = z.value("loc", 1);
        zn.effects = z.value("fx", std::vector<int>{});
        c.zones.push_back(zn);
    }
    c.perKey = j.value("perKey", false);
    c.keyIds = j.value("keyIds", std::vector<int>{});
    c.brightnessMax = j.value("bmax", 0);
    c.brightnessMin = j.value("bmin", 0);
    return c;
}
static json toJ(const LightSettings& l) {
    json z = json::array(), k = json::array();
    for (auto& kv : l.zones)
        z.push_back({{"i", kv.first}, {"fx", kv.second.effect}, {"c", kv.second.color}, {"p", kv.second.periodMs}, {"n", kv.second.intensity}});
    for (auto& kv : l.keys) k.push_back({kv.first, kv.second});
    return json{{"zones", z}, {"perKeyOn", l.perKeyOn}, {"base", l.perKeyBase}, {"keys", k}, {"bright", l.brightness}};
}
static LightSettings lightFromJ(const json& j) {
    LightSettings l;
    if (!j.is_object()) return l;
    for (auto& z : j.value("zones", json::array())) {
        LightSetting s;
        s.effect = z.value("fx", -1);
        s.color = z.value("c", 0x7C5CFFu);
        s.periodMs = std::clamp(z.value("p", 3000), 500, 20000);
        s.intensity = std::clamp(z.value("n", 100), 1, 100);
        l.zones[z.value("i", 0)] = s;
    }
    l.perKeyOn = j.value("perKeyOn", false);
    l.perKeyBase = j.value("base", 0xFFFFFFu);
    for (auto& k : j.value("keys", json::array()))
        if (k.is_array() && k.size() == 2 && k[0].is_number_integer() && k[1].is_number_unsigned()) l.keys[k[0].get<int>()] = k[1].get<uint32_t>();
    l.brightness = j.value("bright", -1);
    return l;
}
static json toJ(const MouseSettings& s) {
    return json{{"stages", s.stages}, {"defaultStage", s.defaultStage}, {"shiftDpi", s.shiftDpi}, {"pollHz", s.pollHz},
                {"bind", bindsToJ(s.bind)}, {"light", toJ(s.light)}};
}
static json toJ(const KeyboardSettings& s) {
    return json{{"bind", bindsToJ(s.bind)}, {"winLock", s.winLock}, {"fnInvert", s.fnInvert}, {"pollHz", s.pollHz}, {"light", toJ(s.light)}};
}
static KeyboardSettings kbFromJ(const json& j) {
    KeyboardSettings s;
    bindsFromJ(j.value("bind", json::array()), s.bind);
    s.winLock = j.value("winLock", false);
    s.fnInvert = j.value("fnInvert", -1);
    s.pollHz = j.value("pollHz", 0);
    s.light = lightFromJ(j.value("light", json::object()));
    return s;
}
static json toJ(const WheelSettings& s) {
    return json{{"bind", bindsToJ(s.bind)}, {"range", s.range}, {"autocenter", s.autocenter}, {"gain", s.gain}, {"leds", s.leds}};
}
static WheelSettings wheelFromJ(const json& j) {
    WheelSettings s;
    bindsFromJ(j.value("bind", json::array()), s.bind);
    s.range = std::clamp(j.value("range", 900), 40, 2700);
    s.autocenter = std::clamp(j.value("autocenter", -1), -1, 100);
    s.gain = std::clamp(j.value("gain", 100), 0, 100);
    s.leds = std::clamp(j.value("leds", 0), 0, 2);
    return s;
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
    s.light = lightFromJ(j.value("light", json::object()));
    return s;
}

bool configUnreadable = false;

bool saveConfig(const Config& c) {
    if (configUnreadable) return false;  // never write defaults over a config.json we couldn't read
    json j;
    j["version"] = 2;
    j["nextId"] = c.nextId;
    j["lastMouse"] = c.lastMouse;
    j["addedSkipper"] = c.addedSkipper;
    j["lastVersion"] = c.lastVersion;
    j["settings"] = {{"startWithWindows", c.s.startWithWindows}, {"runAsAdmin", c.s.runAsAdmin},
                     {"startMinimized", c.s.startMinimized},
                     {"autoSwitch", c.s.autoSwitch},             {"restoreOnboard", c.s.restoreOnboard},
                     {"osd", c.s.osd},                           {"closeToTray", c.s.closeToTray},
                     {"trayBattery", c.s.trayBattery},           {"autoUpdate", c.s.autoUpdate},
                     {"theme", theme::modeName(c.s.theme)},     {"accent", theme::toHex(c.s.accent)},
                     {"accentV2", true},                         {"glass", theme::glassName(c.s.glass)},
                     {"glowDark", c.s.glowDark},                 {"glowOled", c.s.glowOled},
                     {"glowV2", true},                           {"oledLookV3", true},
                     {"strengthDark", c.s.strengthDark},         {"strengthOled", c.s.strengthOled},
                     {"zoom", c.s.zoom}};
    j["profiles"] = json::array();
    for (auto& p : c.profiles) {
        json mice = json::object();
        for (auto& kv : p.mice) mice[kv.first] = toJ(kv.second);
        json kbs = json::object(), whs = json::object();
        for (auto& kv : p.keyboards) kbs[kv.first] = toJ(kv.second);
        for (auto& kv : p.wheels) whs[kv.first] = toJ(kv.second);
        j["profiles"].push_back({{"id", p.id}, {"name", p.name}, {"exes", p.exes}, {"mice", mice}, {"keyboards", kbs}, {"wheels", whs}});
    }
    j["models"] = json::array();
    for (auto& m : c.models) {
        json dpi = json::array(), btns = json::array();
        for (auto& r : m.dpi) dpi.push_back({r.from, r.to, r.step});
        for (auto& b : m.buttons) btns.push_back({{"id", b.id}, {"name", b.name}, {"stock", toJ(b.stock)}});
        j["models"].push_back({{"key", m.key}, {"hwid", m.hwId}, {"dpi", dpi}, {"rates", m.rates}, {"buttons", btns}, {"nameBack", m.nameBack},
                               {"nameForward", m.nameForward}, {"battery", m.hasBattery}, {"light", toJ(m.light)}});
    }
    j["keyboardModels"] = json::array();
    for (auto& k : c.keyboards)
        j["keyboardModels"].push_back({{"key", k.key}, {"family", k.family}, {"gkeys", k.gkeys}, {"mkeys", k.mkeys}, {"mr", k.mr},
                                       {"fnInvert", k.fnInvert}, {"battery", k.hasBattery}, {"rates", k.rates}, {"light", toJ(k.light)}, {"devType", k.devType}});
    j["wheelModels"] = json::array();
    for (auto& w : c.wheels)
        j["wheelModels"].push_back({{"key", w.key}, {"family", w.family}, {"min", w.minRange}, {"max", w.maxRange}, {"range", w.range},
                                    {"autocenter", w.autocenter}, {"leds", w.leds}, {"gain", w.gain}, {"buttons", w.buttons}, {"axes", w.axes}});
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
    configUnreadable = false;
    // A sync or antivirus tool can hold the file for a moment: retry for up to ~2 s before giving up.
    for (int attempt = 0;; ++attempt) {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            DWORD e = GetLastError();
            if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) {  // first run
                c = defaultConfig();
                return false;
            }
        } else {
            LARGE_INTEGER sz{};
            bool ok = GetFileSizeEx(f, &sz) && sz.QuadPart <= (16 << 20);
            if (ok) {
                data.resize((size_t)sz.QuadPart);
                DWORD r = 0;
                ok = ReadFile(f, data.data(), (DWORD)data.size(), &r, nullptr) && r == data.size();
            }
            CloseHandle(f);
            if (ok) break;
        }
        if (attempt >= 20) {
            // it exists but stays unreadable: run on defaults and don't save over it this session
            configUnreadable = true;
            c = defaultConfig();
            return true;
        }
        Sleep(100);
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
            n.s.startMinimized = s.value("startMinimized", false);
            n.s.autoSwitch = s.value("autoSwitch", true);
            n.s.restoreOnboard = s.value("restoreOnboard", true);
            n.s.osd = s.value("osd", true);
            n.s.closeToTray = s.value("closeToTray", true);
            n.s.trayBattery = s.value("trayBattery", true);
            n.s.autoUpdate = s.value("autoUpdate", true);
            n.s.theme = theme::modeFromName(s.value("theme", std::string(theme::modeName(theme::kDefaultMode))));
            if (!s.contains("accent") || !s["accent"].is_string() || !theme::parseHex(s["accent"].get<std::string>(), &n.s.accent))
                n.s.accent = theme::kDefaultAccent;
            // 1.9 moved the default accent from Plume violet to the Frosted steel blue. A config saved before that
            // (no "accentV2") that still has the old default was never customised: give it the new default. A
            // violet picked again afterwards is saved with "accentV2" and stays.
            if (!s.value("accentV2", false) && n.s.accent == theme::kLegacyAccent) n.s.accent = theme::kDefaultAccent;
            n.s.glass = s.contains("glass") && s["glass"].is_string() ? theme::glassFromName(s["glass"].get<std::string>())
                                                                      : theme::kDefaultGlass;
            auto pct = [&](const char* k, int def, int mx) {
                return s.contains(k) && s[k].is_number_integer() ? std::clamp(s[k].get<int>(), 0, mx) : def;
            };
            n.s.glowDark = pct("glowDark", theme::kDefaultGlowDark, theme::kGlowMax);
            n.s.glowOled = pct("glowOled", theme::kDefaultGlowOled, theme::kGlowMaxOled);
            // Glow now starts at 0%. A config saved before that (no "glowV2") that still has the old starting values
            // (Dark 100%, OLED 50%) was never moved: give it the new start. A Glow the user picked stays.
            if (!s.value("glowV2", false)) {
                if (n.s.glowDark == 100) n.s.glowDark = theme::kDefaultGlowDark;
                if (n.s.glowOled == 50) n.s.glowOled = theme::kDefaultGlowOled;
            }
            n.s.strengthDark = pct("strengthDark", theme::kDefaultStrength, theme::kStrengthMax);
            n.s.strengthOled = pct("strengthOled", theme::kDefaultStrengthOled, theme::kStrengthMaxOled);
            // 2.1 changed OLED's starting look (Glow 0% -> 25%, Glass strength 100% -> 20%). A config saved before
            // that (no "oledLookV3") that still has an old starting value gets the new one, once.
            if (!s.value("oledLookV3", false)) {
                if (n.s.glowOled == 0) n.s.glowOled = theme::kDefaultGlowOled;
                if (n.s.strengthOled == theme::kDefaultStrength) n.s.strengthOled = theme::kDefaultStrengthOled;
            }
            if (s.contains("zoom") && s["zoom"].is_number_integer())  // 67..150 (the window snaps it to a zoom step)
                n.s.zoom = std::clamp(s["zoom"].get<int>(), 67, 150);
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
            if (jp.contains("keyboards") && jp["keyboards"].is_object())
                for (auto& kv : jp["keyboards"].items()) p.keyboards[kv.key()] = kbFromJ(kv.value());
            if (jp.contains("wheels") && jp["wheels"].is_object())
                for (auto& kv : jp["wheels"].items()) p.wheels[kv.key()] = wheelFromJ(kv.value());
            n.profiles.push_back(p);
        }
        for (auto& jm : j.value("models", json::array())) {
            MouseModel m;
            m.key = jm.value("key", "");
            m.dpi.clear();
            for (auto& r : jm.value("dpi", json::array()))
                if (r.is_array() && r.size() == 3 && r[0].is_number_integer() && r[1].is_number_integer() && r[2].is_number_integer()) m.dpi.push_back({r[0].get<int>(), r[1].get<int>(), std::max(1, r[2].get<int>())});
            if (m.dpi.empty()) m.dpi = {{100, 25600, 50}};
            m.rates = jm.value("rates", std::vector<int>{125, 250, 500, 1000});
            for (auto& jb : jm.value("buttons", json::array()))
                m.buttons.push_back({jb.value("id", 0), jb.value("name", std::string("Button")), bindFromJ(jb.value("stock", json::object()))});
            m.nameBack = jm.value("nameBack", "");
            m.nameForward = jm.value("nameForward", "");
            m.hasBattery = jm.value("battery", true);
            m.light = capsFromJ(jm.value("light", json::object()));
            m.hwId = jm.contains("hwid") && jm["hwid"].is_string() ? jm["hwid"].get<std::string>() : std::string();
            if (!m.key.empty()) n.models.push_back(m);
        }
        for (auto& jk : j.value("keyboardModels", json::array())) {
            KeyboardModel k;
            k.key = jk.value("key", "");
            k.family = jk.value("family", "full");
            k.gkeys = std::clamp(jk.value("gkeys", 0), 0, 32);
            k.mkeys = std::clamp(jk.value("mkeys", 0), 0, 8);
            k.mr = jk.value("mr", false);
            k.fnInvert = jk.value("fnInvert", false);
            k.hasBattery = jk.value("battery", false);
            k.rates = jk.value("rates", std::vector<int>{});
            k.devType = std::clamp(jk.value("devType", 0), 0, 255);
            k.light = capsFromJ(jk.value("light", json::object()));
            if (!k.key.empty()) n.keyboards.push_back(k);
        }
        for (auto& jw : j.value("wheelModels", json::array())) {
            WheelModel w;
            w.key = jw.value("key", "");
            w.family = jw.value("family", "g29");
            w.minRange = jw.value("min", 40);
            w.maxRange = jw.value("max", 900);
            w.range = jw.value("range", false);
            w.autocenter = jw.value("autocenter", false);
            w.leds = jw.value("leds", false);
            w.gain = jw.value("gain", false);
            w.buttons = jw.value("buttons", 0);
            w.axes = jw.value("axes", 0);
            if (!w.key.empty()) n.wheels.push_back(w);
        }
        for (auto& jm : j.value("macros", json::array())) {
            Macro m;
            m.id = jm.value("id", 0);
            m.name = jm.value("name", "Macro");
            int mode = jm.value("mode", 0);
            m.mode = (mode >= 0 && mode <= 2) ? (MacroMode)mode : MacroMode::Once;
            m.repeatGapMs = jm.value("gap", 0);
            for (auto& js : jm.value("steps", json::array())) {
                // skip a malformed step instead of failing the whole file (which would reset every setting)
                if (!js.is_array() || js.size() < 2 || !js[0].is_number_integer() || !js[1].is_number_integer()) continue;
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
    static const char* n[] = {"Left click", "Right click", "Middle click", "Back", "Forward", "Scroll up", "Scroll down", "Scroll left", "Scroll right"};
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
        case BTN_BACK: return m && !m->nameBack.empty() ? m->nameBack : "Back (side button)";
        case BTN_FORWARD: return m && !m->nameForward.empty() ? m->nameForward : "Forward (side button)";
    }
    if (m)
        if (auto* b = m->button(id)) return b->name;
    if (id == BTN_DPI) return "DPI button";
    if (id >= BTN_CID_BASE) return "Button " + std::to_string(id - BTN_CID_BASE);
    if (id >= BTN_SLOT_BASE) return "G" + std::to_string(id - BTN_SLOT_BASE + 1);
    return "Button";
}
