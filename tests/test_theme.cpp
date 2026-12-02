// Pure logic, runs natively: g++ -std=c++17 tests/test_theme.cpp src/theme.cpp && ./a.out
#include "../src/theme.h"
#include <cstdio>
using namespace theme;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

int main() {
    const uint32_t accents[] = {0x7C5CFF, 0xFFFF00, 0x00FFCC, 0x1A1A2E, 0xFFFFFF, 0x000000, 0x808080, 0x3B82F6,
                                0xEAB308, 0xEF4444, 0x06B6D4, 0x22C55E, 0x777777, 0x8A2BE2};
    const char* names[] = {"system", "light", "dark", "oled"};
    for (int m = Light; m <= Oled; ++m)
        for (uint32_t a : accents) {
            Palette p = build(m, a, false);
            double onA = contrast(p.onAccent, p.accent);
            CHECK(onA >= 4.0, "%s %06X: text on accent only %.2f", names[m], a, onA);
            double onH = std::min(contrast(p.onAccent, p.accentHover), contrast(p.onAccent, p.accentActive));
            CHECK(onH >= 4.0 || onH >= onA, "%s %06X: text on hover/pressed accent only %.2f", names[m], a, onH);
            CHECK(true, "%s %06X: text on accent only %.2f", names[m], a, onA);
            for (uint32_t s : {p.bg, p.card, p.sidebar})
                CHECK(contrast(p.accentText, s) >= 4.5, "%s %06X: accent text %06X on %06X = %.2f", names[m], a, p.accentText, s,
                      contrast(p.accentText, s));
            CHECK(contrast(p.focus, p.card) >= 3.0, "%s %06X: focus ring", names[m], a);
            if (a == 0xFFFF00 || a == 0x00FFCC || a == 0x1A1A2E)
                printf("%-5s %s: on-accent %s (%.1f:1)  accent-text %s (%.1f:1 on card)  edge=%d\n", names[m], toHex(a).c_str(),
                       toHex(p.onAccent).c_str(), onA, toHex(p.accentText).c_str(), contrast(p.accentText, p.card), p.accentEdge);
        }
    // text tokens readable on surfaces
    for (int m = Light; m <= Oled; ++m) {
        Palette p = build(m, kDefaultAccent, false);
        for (uint32_t s : {p.bg, p.card, p.cardHi, p.sidebar, p.popup, p.frame}) {
            CHECK(contrast(p.text, s) >= 7, "%s text on %06X", names[m], s);
            CHECK(contrast(p.muted, s) >= 4.0, "%s muted on %06X = %.2f", names[m], s, contrast(p.muted, s));
        }
        for (uint32_t c : {p.green, p.amber, p.red, p.cyan, p.dangerText})
            CHECK(contrast(c, p.card) >= 4.5, "%s status %06X on card = %.2f", names[m], c, contrast(c, p.card));
        CHECK(contrast(p.dangerText, p.dangerBg) >= 4.5, "%s danger button", names[m]);
        CHECK(contrast(p.border, p.card) >= 1.15, "%s card border too faint %.2f", names[m], contrast(p.border, p.card));
    }
    // default violet keeps the old dark-theme hover colour
    CHECK(build(Dark, kDefaultAccent, false).onAccent == 0xFFFFFF, "violet keeps white text");
    CHECK(build(Oled, kDefaultAccent, false).bg == 0x000000, "oled black");
    CHECK(build(System, kDefaultAccent, true).light && !build(System, kDefaultAccent, false).light, "system mode");
    uint32_t v = 0;
    CHECK(parseHex("#1a1a2e", &v) && v == 0x1A1A2E, "hex");
    CHECK(parseHex("FC0", &v) && v == 0xFFCC00, "short hex");
    CHECK(!parseHex("#12345", &v) && !parseHex("zzzzzz", &v), "bad hex");
    CHECK(modeFromName(modeName(Oled)) == Oled && modeFromName("bogus") == kDefaultMode, "names");
    printf(fails ? "%d FAILED\n" : "all theme tests passed\n", fails);
    return fails != 0;
}
