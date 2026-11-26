// Logic tests (run under Wine): DPI parsing/snapping and per-mouse settings carry-over.
#include "../src/config.h"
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
    printf("\n%s (%d failures)\n", fails ? "FAILED" : "ALL PASSED", fails);
    return fails;
}
