// Logic tests (run under Wine): DPI parsing/snapping and per-mouse settings carry-over.
#include "../src/config.h"
#include "../src/lighting.h"
#include "../src/devicedb.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } else printf("ok   %s\n", #c); } while (0)
static std::vector<uint8_t> words(std::initializer_list<int> w) {
    std::vector<uint8_t> b;
    for (int v : w) { b.push_back((uint8_t)(v >> 8)); b.push_back((uint8_t)v); }
    return b;
}
int main() {
    // HERO 25K style: 100-25600 step 50
    auto r = parseDpiStream(words({100, 0xE032, 25600, 0}));
    CHECK(r.size() == 1 && r[0].from == 100 && r[0].to == 25600 && r[0].step == 50);
    // discrete list
    r = parseDpiStream(words({400, 800, 1600, 0}));
    CHECK(r.size() == 3 && r[1].from == 800 && r[1].to == 800);
    // two ranges with different steps
    r = parseDpiStream(words({100, 0xE00A, 1000, 0xE032, 25600, 0}));
    CHECK(r.size() == 2 && r[0].to == 1000 && r[0].step == 10 && r[1].from == 1000 && r[1].step == 50);
    CHECK(streamTerminated(words({100, 0xE032, 25600, 0})));
    CHECK(!streamTerminated(words({100, 0xE032, 25600, 300})));

    MouseModel v1; v1.key = "PRO X SUPERLIGHT"; v1.dpi = {{100, 25600, 50}}; v1.rates = {125, 250, 500, 1000};
    v1.buttons = {{BTN_DPI, "DPI button", Binding{Act::DpiCycle}}};
    MouseModel v2; v2.key = "PRO X SUPERLIGHT 2"; v2.dpi = {{100, 32000, 1}}; v2.rates = {125, 250, 500, 1000, 2000, 4000, 8000};
    v2.buttons = v1.buttons;
    CHECK(v1.snapDpi(1234) == 1250);
    CHECK(v2.snapDpi(1234) == 1234);
    CHECK(v1.snapDpi(99999) == 25600);
    CHECK(v1.stepDpi(1600, +1) == 1650 && v1.stepDpi(1600, -1) == 1550);
    MouseModel disc; disc.dpi = parseDpiStream(words({400, 800, 1600, 0}));
    CHECK(disc.stepDpi(800, +1) == 1600 && disc.stepDpi(800, -1) == 400 && disc.snapDpi(1000) == 800);
    CHECK(v1.bestRate() == 1000);
    CHECK(v2.bestRate() == 2000);

    Config c = defaultConfig();
    c.models = {v1, v2};
    Profile& p = c.profiles[0];
    c.lastMouse = "PRO X SUPERLIGHT";
    MouseSettings& s1 = c.mouseSettings(p, "PRO X SUPERLIGHT");
    s1.stages = {400, 800, 1600, 3200};
    s1.bind[BTN_BACK] = Binding{Act::DpiShift};
    CHECK(s1.pollHz == 1000);
    MouseSettings& s2 = c.mouseSettings(p, "PRO X SUPERLIGHT 2");
    CHECK(s2.pollHz == 2000);  // v2 gets its own polling rate
    CHECK(s2.stages == s1.stages);  // DPI stages carried over
    CHECK(s2.get(BTN_BACK).act == Act::DpiShift);  // button choices carried over
    s2.pollHz = 8000;
    CHECK(c.mouseSettings(p, "PRO X SUPERLIGHT").pollHz == 1000);  // independent per mouse
    // a mouse with a coarser DPI range gets snapped stages
    MouseModel g; g.key = "G305"; g.dpi = {{200, 12000, 50}}; g.rates = {125, 250, 500, 1000};
    c.models.push_back(g);
    s1.stages = {100, 25000};
    c.lastMouse = "PRO X SUPERLIGHT";
    MouseSettings& s3 = c.mouseSettings(p, "G305");
    CHECK(s3.stages.size() == 2 && s3.stages[0] == 200 && s3.stages[1] == 12000);
    CHECK(s3.get(BTN_DPI).act == Act::Default);  // G305 has no DPI button in this model

    // v1 config file migrates into the "any mouse" template
    std::wstring dir = configDir();
    const char* old = R"({"version":1,"nextId":100,"profiles":[{"id":1,"name":"Desktop","exes":[],"stages":[800,1600],"defaultStage":1,"shiftDpi":400,"pollHz":500,
      "bind":[{"act":0},{"act":8},{"act":0},{"act":7}]}],"macros":[]})";
    HANDLE f = CreateFileW((dir + L"\\config.json").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w; WriteFile(f, old, (DWORD)strlen(old), &w, nullptr); CloseHandle(f);
    Config l;
    CHECK(loadConfig(l));
    CHECK(l.profiles.size() == 1 && l.profiles[0].mice.count("") == 1);
    CHECK(l.profiles[0].mice[""].stages.size() == 2 && l.profiles[0].mice[""].get(BTN_BACK).act == Act::DpiShift);
    l.models = {v2};
    l.lastMouse = "";
    MouseSettings& ms = l.mouseSettings(l.profiles[0], "PRO X SUPERLIGHT 2");
    CHECK(ms.stages[1] == 1600 && ms.pollHz == 2000 && ms.get(BTN_BACK).act == Act::DpiShift);
    CHECK(saveConfig(l));
    Config l2;
    CHECK(loadConfig(l2) && l2.models.size() == 1 && l2.profiles[0].mice.count("PRO X SUPERLIGHT 2") == 1);
    CHECK(l2.profiles[0].mice["PRO X SUPERLIGHT 2"].get(BTN_BACK).act == Act::DpiShift);
    // the gacha dialogue skipper is built in, first, and always there
    CHECK(defaultConfig().macros.size() == 1 && defaultConfig().macros[0].builtIn && defaultConfig().macros[0].enabled);
    CHECK(l2.macros.size() == 1 && l2.macros[0].builtIn && l2.macros[0].hotkeyVk == VK_F8);
    auto writeCfg = [&](const char* txt) {
        HANDLE h = CreateFileW((dir + L"\\config.json").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD n; WriteFile(h, txt, (DWORD)strlen(txt), &n, nullptr); CloseHandle(h);
    };
    // 1.4.x file: the skipper is adopted (not duplicated), renamed and moved first
    writeCfg(R"({"version":2,"nextId":120,"addedSkipper":true,"profiles":[{"id":1,"name":"Desktop","exes":[]}],"macros":[
      {"id":101,"name":"Mine","kind":3,"key":67,"keyMods":2,"steps":[]},
      {"id":102,"name":"Skip dialogues","kind":1,"click":0,"perSecond":12,"hotkey":119,"mode":2,"steps":[]}]})");
    Config b;
    CHECK(loadConfig(b));
    CHECK(b.macros.size() == 2 && b.macros[0].id == 102 && b.macros[0].builtIn && b.macros[0].perSecond == 12);
    CHECK(b.macros[0].name == "Skip dialogues (gacha)" && !b.macros[1].builtIn);
    // deleted in 1.4.x: it comes back
    writeCfg(R"({"version":2,"nextId":120,"addedSkipper":true,"profiles":[{"id":1,"name":"Desktop","exes":[]}],"macros":[
      {"id":101,"name":"Mine","kind":3,"key":67,"keyMods":2,"steps":[]}]})");
    Config d;
    CHECK(loadConfig(d) && d.macros.size() == 2 && d.macros[0].builtIn && d.macros[0].id == 120 && d.nextId == 121);
    // on/off is saved
    d.macros[0].enabled = false;
    CHECK(saveConfig(d));
    Config e;
    CHECK(loadConfig(e) && e.macros.size() == 2 && e.macros[0].builtIn && !e.macros[0].enabled && e.macros[1].enabled);
    // theme + accent survive a save / load; older configs (no "theme") get the defaults
    CHECK(e.s.theme == 2 && e.s.accent == 0x7389A9);
    e.s.theme = 3;
    e.s.accent = 0x1A1A2E;
    CHECK(saveConfig(e));
    Config th;
    CHECK(loadConfig(th) && th.s.theme == 3 && th.s.accent == 0x1A1A2E);
    // a config.json another program holds open (antivirus, sync tool) is never replaced with defaults
    {
        HANDLE lock = CreateFileW((dir + L"\\config.json").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(lock != INVALID_HANDLE_VALUE);
        Config lk;
        CHECK(loadConfig(lk) && configUnreadable);
        CHECK(!saveConfig(lk));  // refuses to write over the user's settings
        CloseHandle(lock);
        Config back;
        CHECK(loadConfig(back) && !configUnreadable && back.s.theme == 3 && back.s.accent == 0x1A1A2E);
    }
    // 1.9: an older config with the old default accent (violet, no "accentV2") moves to steel blue; a custom accent
    // stays; violet chosen again after the update is kept
    writeCfg(R"({"version":2,"nextId":120,"addedSkipper":true,"settings":{"theme":"oled","accent":"#7C5CFF"},
      "profiles":[{"id":1,"name":"Desktop","exes":[]}]})");
    {
        Config a;
        CHECK(loadConfig(a) && a.s.theme == 3 && a.s.accent == 0x7389A9);
        a.s.accent = 0x7C5CFF;
        CHECK(saveConfig(a));
        Config b;
        CHECK(loadConfig(b) && b.s.accent == 0x7C5CFF);
    }
    writeCfg(R"({"version":2,"nextId":120,"addedSkipper":true,"settings":{"accent":"#22C55E"},
      "profiles":[{"id":1,"name":"Desktop","exes":[]}]})");
    {
        Config c;
        CHECK(loadConfig(c) && c.s.accent == 0x22C55E);
    }
    // Round 2: Glow starts at 0% in Dark. An older config with the old starting values (Dark 100, OLED 50, no "glowV2")
    // moves to today's start; a Glow the user picked stays; after a save, 100 is kept as the user's own choice
    writeCfg(R"({"version":2,"nextId":120,"addedSkipper":true,"settings":{"glowDark":100,"glowOled":50},
      "profiles":[{"id":1,"name":"Desktop","exes":[]}]})");
    {
        Config g;
        CHECK(loadConfig(g) && g.s.glowDark == 0 && g.s.glowOled == 25 && g.s.strengthOled == 20 && g.s.strengthDark == 100);
        g.s.glowDark = 100;
        CHECK(saveConfig(g));
        Config h;
        CHECK(loadConfig(h) && h.s.glowDark == 100 && h.s.glowOled == 25);
    }
    writeCfg(R"({"version":2,"nextId":120,"addedSkipper":true,"settings":{"glowDark":70,"glowOled":20},
      "profiles":[{"id":1,"name":"Desktop","exes":[]}]})");
    {
        Config g;
        CHECK(loadConfig(g) && g.s.glowDark == 70 && g.s.glowOled == 20);
    }
    {
        Config fresh;
        CHECK(fresh.s.glowDark == 0 && fresh.s.glowOled == 25 && fresh.s.strengthDark == 100 && fresh.s.strengthOled == 20);
    }
    // 2.1: OLED starts at Glow 25% and Glass strength 20%. Untouched old starting values move once; own values stay,
    // and after a save the old values can be picked again
    writeCfg(R"({"version":2,"nextId":120,"addedSkipper":true,"settings":{"glowOled":0,"strengthOled":100,"glowV2":true},
      "profiles":[{"id":1,"name":"Desktop","exes":[]}]})");
    {
        Config g;
        CHECK(loadConfig(g) && g.s.glowOled == 25 && g.s.strengthOled == 20);
        g.s.glowOled = 0, g.s.strengthOled = 100;
        CHECK(saveConfig(g));
        Config h;
        CHECK(loadConfig(h) && h.s.glowOled == 0 && h.s.strengthOled == 100);
    }
    writeCfg(R"({"version":2,"nextId":120,"addedSkipper":true,"settings":{"glowOled":60,"strengthOled":80,"glowV2":true},
      "profiles":[{"id":1,"name":"Desktop","exes":[]}]})");
    {
        Config g;
        CHECK(loadConfig(g) && g.s.glowOled == 60 && g.s.strengthOled == 80);
    }
    // a hand-edited macro step that isn't a pair of numbers is skipped, not a crash
    writeCfg(R"({"version":2,"nextId":120,"addedSkipper":true,"profiles":[{"id":1,"name":"Desktop","exes":[]}],"macros":[
      {"id":101,"name":"Mine","kind":0,"steps":[[1,65],"x",[2],[3,"b"],null,[4,40]]}]})");
    Config bad;
    CHECK(loadConfig(bad));
    {
        const Macro* mine = nullptr;
        for (auto& m : bad.macros) if (m.id == 101) mine = &m;
        CHECK(mine && mine->steps.size() == 2);
    }
    DeleteFileW((dir + L"\\config.json").c_str());
    // model names from product IDs: SUPERLIGHT v1 vs v2, no "PRO X"
    CHECK(modelNameFor({0x4093}, "PRO X Wireless") == "SUPERLIGHT");
    CHECK(modelNameFor({0xC094}, "") == "SUPERLIGHT");
    CHECK(modelNameFor({0x40A9, 0xC09B}, "PRO X 2") == "SUPERLIGHT 2");
    CHECK(modelNameFor({0xC09B}, "PRO X 2") == "SUPERLIGHT 2");
    CHECK(modelNameFor({}, "PRO X 2") == "SUPERLIGHT 2");                    // no IDs: name fallback
    CHECK(modelNameFor({}, "PRO X SUPERLIGHT") == "SUPERLIGHT");
    CHECK(modelNameFor({0x40B8}, "PRO X 2 DEX") == "SUPERLIGHT 2 DEX");
    CHECK(modelNameFor({0x409F}, "G502 X LS") == "G502 X LIGHTSPEED");
    CHECK(modelNameFor({0x1234}, "MX Master 3S") == "MX Master 3S");          // unknown: reported name
    CHECK(modelNameFor({}, "G305 X SUPERLIGHT") == "G305 X SUPERLIGHT");     // not every SUPERLIGHT is a PRO
    CHECK(tidyModelKey("  SUPERLIGHT   2 ") == "SUPERLIGHT 2" && tidyModelKey("PRO X SUPERLIGHT 2") == "SUPERLIGHT 2");
    CHECK(tidyModelKey("G305 X SUPERLIGHT") == "G305 X SUPERLIGHT" && tidyModelKey("MX Master 3S") == "MX Master 3S");

    // one physical mouse = one entry: duplicates saved by older versions merge, settings kept
    {
        Config dc = defaultConfig();
        Profile& dp = dc.profiles[0];
        MouseModel a; a.key = "SUPERLIGHT 2"; a.dpi = {{100, 32000, 1}};
        MouseModel a2 = a; a2.key = "superlight  2";                       // same mouse, other spelling
        MouseModel legacy = a; legacy.key = "PRO X SUPERLIGHT 2";           // name older Plume saved it under
        MouseModel g = a; g.key = "G502 X PLUS"; g.hwId = "1A2B3C4D-4099";
        MouseModel gOld = g; gOld.key = "Logitech mouse C547";                // same hardware, named after a receiver
        MouseModel other = a; other.key = "G305 X SUPERLIGHT";
        dc.models = {a, a2, legacy, g, gOld, other};
        MouseSettings mine; mine.stages = {400, 800, 1600, 3200}; mine.defaultStage = 2;
        mine.bind[BTN_BACK] = Binding{Act::DpiShift};
        MouseSettings stale; stale.stages = {800};
        dp.mice["superlight  2"] = mine;
        dp.mice["PRO X SUPERLIGHT 2"] = stale;
        dp.mice["Logitech mouse C547"] = mine;
        dc.lastMouse = "superlight  2";
        int changed = dc.dedupeMice();
        CHECK(changed > 0);
        CHECK(dc.models.size() == 3);  // SUPERLIGHT 2, G502 X PLUS, G305 X SUPERLIGHT
        int sl2 = 0, g502 = 0;
        for (auto& m : dc.models) sl2 += m.key == "SUPERLIGHT 2", g502 += m.hwId == "1A2B3C4D-4099";
        CHECK(sl2 == 1 && dc.model("G305 X SUPERLIGHT") && dc.lastMouse == "SUPERLIGHT 2");
        CHECK(g502 == 1);
        CHECK(dp.mice.count("SUPERLIGHT 2") == 1 && dp.mice.count("superlight  2") == 0 && dp.mice.count("PRO X SUPERLIGHT 2") == 0);
        CHECK(dp.mice["SUPERLIGHT 2"].stages.size() == 4 && dp.mice["SUPERLIGHT 2"].get(BTN_BACK).act == Act::DpiShift);
        const MouseModel* gk = nullptr;
        for (auto& m : dc.models) if (m.hwId == "1A2B3C4D-4099") gk = &m;
        CHECK(gk && dp.mice.count(gk->key) == 1 && dp.mice[gk->key].defaultStage == 2);
        CHECK(dc.dedupeMice() == 0);                                         // clean: nothing more to do
        // the connected mouse's key always survives, whichever spelling was saved first
        Config pc = defaultConfig();
        MouseModel x = a; x.key = "Logitech mouse 4099"; MouseModel y = a; y.key = "LOGITECH MOUSE 4099";
        pc.models = {x, y};
        pc.dedupeMice("LOGITECH MOUSE 4099");
        CHECK(pc.models.size() == 1 && pc.models[0].key == "LOGITECH MOUSE 4099");
        // mergeMouse: `to` keeps its own settings, takes the other's where it has none
        Config mc = defaultConfig();
        mc.models = {a, gOld};
        mc.profiles.push_back(mc.profiles[0]);
        mc.profiles[0].mice["Logitech mouse C547"] = mine;
        mc.profiles[1].mice["Logitech mouse C547"] = stale;
        mc.profiles[1].mice["SUPERLIGHT 2"] = mine;
        mc.lastMouse = "Logitech mouse C547";
        mc.mergeMouse("Logitech mouse C547", "SUPERLIGHT 2");
        CHECK(mc.models.size() == 1 && mc.models[0].hwId == "1A2B3C4D-4099" && mc.lastMouse == "SUPERLIGHT 2");
        CHECK(mc.profiles[0].mice["SUPERLIGHT 2"].stages.size() == 4 && mc.profiles[1].mice["SUPERLIGHT 2"].stages.size() == 4);
        CHECK(!mc.profiles[0].mice.count("Logitech mouse C547") && !mc.profiles[1].mice.count("Logitech mouse C547"));
        // the hardware ID is saved
        mc.models[0].key = "SUPERLIGHT 2";
        CHECK(saveConfig(mc));
        Config back;
        CHECK(loadConfig(back) && back.models.size() == 1 && back.models[0].hwId == "1A2B3C4D-4099");
        DeleteFileW((dir + L"\\config.json").c_str());
    }
    // G502 X: native slot order G4=4, G6 sniper=5, G5=6 ... -> sniper / G7 / G8 / G9 / tilts go to Plume,
    // G5 is moved to "forward" (5) so Windows sees it
    {
        std::vector<uint8_t> id11 = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
        SpyPlan g = planSpy("G502 X", id11);
        CHECK((g.table == std::vector<uint8_t>{1, 2, 3, 4, 0, 5, 0, 0, 0, 0, 0}));
        CHECK(g.buttons.size() == 6 && g.slots.size() == 6);
        CHECK(g.slots[0].first == 4 && g.slots[0].second == BTN_SLOT_BASE + 4 && g.buttons[0].stock.act == Act::DpiShift);
        CHECK(g.nameBack == "G4 (back)" && g.nameForward == "G5 (forward)");
        bool tilt = false;
        for (auto& b : g.buttons)
            if (b.name == "Wheel tilt left" && b.stock.act == Act::Mouse && b.stock.mouse == MBT_WHEEL_LEFT) tilt = true;
        CHECK(tilt);
        SpyPlan hero = planSpy("G502 HERO", id11);  // same layout for the whole G502 family
        CHECK(hero.table == g.table);
        // PRO / SUPERLIGHT-style mice: one extra button = DPI button, Windows buttons untouched
        SpyPlan pro = planSpy("PRO", {1, 2, 3, 4, 5, 6});
        CHECK(pro.buttons.size() == 1 && pro.buttons[0].id == BTN_DPI && (pro.table == std::vector<uint8_t>{1, 2, 3, 4, 5, 0}));
        SpyPlan sl = planSpy("SUPERLIGHT", {1, 2, 3, 4, 5});
        CHECK(sl.buttons.empty() && sl.slots.empty());
    }
    // lighting parameters
    {
        LightSetting ls;
        ls.color = 0x112233;
        ls.periodMs = 4000;
        ls.intensity = 80;
        auto st = lighting::effectParams(FX_STATIC, ls);
        CHECK(st.size() == 10 && st[0] == 0x11 && st[1] == 0x22 && st[2] == 0x33 && st[3] == 0);
        auto br = lighting::effectParams(FX_BREATHE, ls);
        CHECK(br[0] == 0x11 && br[3] == (4000 >> 8) && br[4] == (4000 & 0xFF) && br[6] == 80);
        auto cy = lighting::effectParams(FX_CYCLE, ls);
        CHECK(cy[0] == 0 && cy[5] == (4000 >> 8) && cy[6] == (4000 & 0xFF) && cy[7] == 80);
        LightSettings L;
        CHECK(!L.touched());
        L.zones[0].effect = FX_OFF;
        CHECK(L.touched());
    }
    // keyboards, wheels and lighting survive a save
    {
        Config c = defaultConfig();
        KeyboardModel k;
        k.key = "G915";
        k.family = "full";
        k.gkeys = 5;
        k.mkeys = 3;
        k.mr = true;
        k.light.feature = 0x8071;
        k.light.zones.push_back({0, 1, {0, 1, 3, 10}});
        k.light.perKey = true;
        k.light.keyIds = {1, 2, 3};
        c.keyboards.push_back(k);
        WheelModel w;
        w.key = "G29";
        w.family = "g29";
        w.range = w.autocenter = w.leds = true;
        c.wheels.push_back(w);
        KeyboardSettings& ks = c.keyboardSettings(c.profiles[0], "G915");
        ks.winLock = true;
        Binding kb{Act::Key};
        kb.vk = 'Q';
        ks.bind[KEY_G_BASE + 2] = kb;
        ks.light.zones[0] = {FX_BREATHE, 0xABCDEF, 2500, 60};
        ks.light.perKeyOn = true;
        ks.light.keys[23] = 0xFF0000;
        WheelSettings& ws = c.wheelSettings(c.profiles[0], "G29");
        ws.range = 540;
        ws.autocenter = 25;
        ws.leds = 1;
        Binding wb{Act::Macro};
        wb.macro = 2;
        ws.bind[WHEEL_BTN_BASE + 4] = wb;
        CHECK(saveConfig(c));
        Config r;
        CHECK(loadConfig(r));
        CHECK(r.keyboards.size() == 1 && r.keyboards[0].gkeys == 5 && r.keyboards[0].light.zones.size() == 1 &&
              r.keyboards[0].light.zones[0].effects.size() == 4 && r.keyboards[0].light.keyIds.size() == 3);
        CHECK(r.wheels.size() == 1 && r.wheels[0].leds);
        auto& rk = r.profiles[0].keyboards["G915"];
        CHECK(rk.winLock && rk.get(KEY_G_BASE + 2).vk == 'Q' && rk.light.zones[0].effect == FX_BREATHE &&
              rk.light.zones[0].color == 0xABCDEF && rk.light.zones[0].periodMs == 2500 && rk.light.keys[23] == 0xFF0000);
        auto& rw = r.profiles[0].wheels["G29"];
        CHECK(rw.range == 540 && rw.autocenter == 25 && rw.leds == 1 && rw.get(WHEEL_BTN_BASE + 4).macro == 2);
        // a new game profile starts with Desktop's keyboard settings
        Profile g;
        g.id = 7;
        r.profiles.push_back(g);
        CHECK(r.keyboardSettings(r.profiles.back(), "G915").winLock);
        DeleteFileW((dir + L"\\config.json").c_str());
    }
    // device database
    CHECK(wheelInfo(0xC24F) && std::string(wheelInfo(0xC24F)->name) == "G29" && wheelInfo(0xC24F)->proto == WheelProto::Lg4ff);
    CHECK(wheelInfo(0xC262) && wheelInfo(0xC262)->proto == WheelProto::Hidpp);
    CHECK(realWheelInCompat(0xC294, 0x1350) == wheelInfo(0xC24F));  // G29 in Driving Force mode
    CHECK(realWheelInCompat(0xC294, 0x1238) == wheelInfo(0xC29B));  // G27
    CHECK(realWheelInCompat(0xC294, 0x0000) == nullptr);           // a real Driving Force
    CHECK(mouseFamily("G502 X PLUS") == "g502" && mouseFamily("SUPERLIGHT 2") == "pro" && mouseFamily("MX Master 3S") == "mxmaster");
    CHECK(keyboardFamily("G915 TKL") == "tkl" && keyboardFamily("G915") == "full" && keyboardFamily("PRO X 60") == "sixty");
    printf("\n%s (%d failures)\n", fails ? "FAILED" : "ALL PASSED", fails);
    return fails;
}
