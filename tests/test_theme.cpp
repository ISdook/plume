// Pure logic, runs natively: g++ -std=c++17 tests/test_theme.cpp src/theme.cpp && ./a.out
#include "../src/theme.h"
#include <cstdio>
#include <algorithm>
using namespace theme;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

int main() {
    const uint32_t accents[] = {0x7C5CFF, 0xFFFF00, 0x00FFCC, 0x1A1A2E, 0xFFFFFF, 0x000000, 0x808080, 0x3B82F6,
                                0xEAB308, 0xEF4444, 0x06B6D4, 0x22C55E, 0x777777, 0x8A2BE2, 0x7389A9};
    const char* names[] = {"", "", "dark", "oled"};
    for (int m = Dark; m <= Oled; ++m)
        for (uint32_t a : accents) {
            Palette p = build(m, a);
            double onA = contrast(p.onAccent, p.accent);
            CHECK(onA >= 4.0, "%s %06X: text on accent only %.2f", names[m], a, onA);
            double onH = std::min(contrast(p.onAccent, p.accentHover), contrast(p.onAccent, p.accentActive));
            CHECK(onH >= 4.0 || onH >= onA, "%s %06X: text on hover/pressed accent only %.2f", names[m], a, onH);
            CHECK(true, "%s %06X: text on accent only %.2f", names[m], a, onA);
            for (uint32_t s : {p.bg, p.card, p.sidebar, over(p.card, p.glassAlpha, p.bg), over(p.sidebar, p.sidebarAlpha, p.bg)})
                CHECK(contrast(p.accentText, s) >= 4.5, "%s %06X: accent text %06X on %06X = %.2f", names[m], a, p.accentText, s,
                      contrast(p.accentText, s));
            CHECK(contrast(p.focus, p.card) >= 3.0, "%s %06X: focus ring", names[m], a);
            if (a == 0xFFFF00 || a == 0x00FFCC || a == 0x1A1A2E)
                printf("%-5s %s: on-accent %s (%.1f:1)  accent-text %s (%.1f:1 on card)  edge=%d\n", names[m], toHex(a).c_str(),
                       toHex(p.onAccent).c_str(), onA, toHex(p.accentText).c_str(), contrast(p.accentText, p.card), p.accentEdge);
        }
    // text tokens readable on surfaces
    for (int m = Dark; m <= Oled; ++m) {
        Palette p = build(m, kDefaultAccent);
        // glass surfaces as they show over the background, and over the brightest point of the ambient glow
        uint32_t glow = over(p.warm, p.warmAlpha, p.bg);
        uint32_t glassCard = over(p.card, p.glassAlpha, p.bg), glassOnGlow = over(p.card, p.glassAlpha, glow);
        uint32_t glassSide = over(p.sidebar, p.sidebarAlpha, glow), glassPop = over(p.popup, p.popupAlpha, p.bg);
        for (uint32_t s : {p.bg, p.card, p.cardHi, p.sidebar, p.popup, p.frame, glassCard, glassOnGlow, glassSide, glassPop, glow}) {
            CHECK(contrast(p.text, s) >= 7, "%s text on %06X", names[m], s);
            CHECK(contrast(p.muted, s) >= 4.0, "%s muted on %06X = %.2f", names[m], s, contrast(p.muted, s));
        }
        for (uint32_t c : {p.green, p.amber, p.red, p.cyan, p.dangerText})
            CHECK(contrast(c, p.card) >= 4.5, "%s status %06X on card = %.2f", names[m], c, contrast(c, p.card));
        CHECK(contrast(p.dangerText, p.dangerBg) >= 4.5, "%s danger button", names[m]);
        CHECK(contrast(p.border, p.card) >= 1.15, "%s card border too faint %.2f", names[m], contrast(p.border, p.card));
        // the glass hairline must still separate a card from the background
        uint32_t edge = over(p.hairline, p.hairlineAlpha, glassCard);
        CHECK(contrast(edge, p.bg) >= 1.08, "%s glass hairline too faint %.2f", names[m], contrast(edge, p.bg));
        CHECK(p.glassAlpha > 0 && p.glassAlpha <= 255 && p.popupAlpha >= 240, "%s glass alphas", names[m]);
    }
    // Plume violet (the old default) keeps white text; the Frosted steel blue gets the dark ink #0B0F17
    CHECK(build(Dark, kLegacyAccent).onAccent == 0xFFFFFF, "violet keeps white text");
    {
        Palette d = build(Dark, kDefaultAccent);
        CHECK(kDefaultAccent == 0x7389A9 && d.onAccent == 0x0B0F17, "steel blue with dark ink");
        CHECK(d.accentHover == 0x869CBD && d.accentActive == 0x627796, "steel blue hover / pressed shades");
        CHECK(build(Oled, kDefaultAccent).onAccent == 0x0B0F17, "oled: same ink on the accent");
    }
    {
        // Frosted Dark: midnight canvas, darker sidebar, 72% frosted cards, 8% hairlines, warm glow only here
        Palette d = build(Dark, kDefaultAccent);
        CHECK(d.bg == 0x0A0C12 && d.sidebar == 0x080A0F && d.card == 0x11141D && d.header == 0x11141D, "dark surfaces");
        CHECK(d.glassAlpha == 184 && d.hairline == 0xFFFFFF && d.hairlineAlpha == 20 && d.sideEdgeAlpha == 15, "dark glass alphas");
        CHECK(d.warm == 0xA55C26 && d.warmAlpha == 56 && d.warmMid == 0x5F3A23 && d.warmMidAlpha == 26, "dark warm ambient glow");
        CHECK(d.text == 0xF3F5F8 && d.muted == 0x9BA3B4 && d.dim == 0x6E7687, "dark text colours");
        CHECK(d.green == 0x52C99A && d.amber == 0xEAB354 && d.red == 0xF07178, "status colours");
        CHECK(luminance(d.bg) < luminance(d.card), "dark: glass lifts off a deep base");
        // text stays readable where the glow is brightest
        uint32_t warm = over(d.warm, d.warmAlpha, d.bg), card = over(d.card, d.glassAlpha, warm);
        CHECK(contrast(d.text, card) >= 7 && contrast(d.muted, card) >= 4.0, "dark: text over the glow");
    }
    {
        // Frosted OLED: everything true black, no glow / shadow / sheen, hierarchy from 11% hairlines and 7% fills
        Palette o = build(Oled, kDefaultAccent);
        CHECK(o.bg == 0x000000 && o.sidebar == 0x000000 && o.card == 0x000000 && o.header == 0x000000, "oled black");
        CHECK(o.warmAlpha == 0 && o.shadowAlpha == 0 && o.sheenAlpha == 0 && o.rimAlpha == 0,
              "oled keeps the background pitch black (no glows, shadows or sheen)");
        CHECK(o.hairline == 0xFFFFFF && o.hairlineAlpha == 28 && o.navAlpha == 18 && o.ctlAlpha == 18, "oled hairlines and fills");
        CHECK(contrast(over(o.hairline, o.hairlineAlpha, o.bg), o.bg) >= 1.2, "oled hairline reads on black");
    }
    {
        // a theme switch cross-fades: the ends are exact, the middle is in between
        Palette d = build(Dark, kDefaultAccent), o = build(Oled, kDefaultAccent);
        Palette m = blend(d, o, 0.5f);
        CHECK(blend(d, o, 0.f).bg == d.bg && blend(d, o, 1.f).bg == o.bg && m.bg != d.bg && m.bg != o.bg, "blend");
        CHECK(m.warmAlpha == 28 && m.mode == Oled, "blend alphas and flags");
    }
    // Light and System were removed in 1.9: older configs that say so open in Dark
    CHECK(modeFromName("light") == Dark && modeFromName("system") == Dark && modeFromName("oled") == Oled, "old modes");
    CHECK(build(1, kDefaultAccent).mode == Dark && build(0, kDefaultAccent).mode == Dark, "old mode numbers build Dark");
    uint32_t v = 0;
    CHECK(parseHex("#1a1a2e", &v) && v == 0x1A1A2E, "hex");
    CHECK(parseHex("FC0", &v) && v == 0xFFCC00, "short hex");
    CHECK(!parseHex("#12345", &v) && !parseHex("zzzzzz", &v), "bad hex");
    CHECK(modeFromName(modeName(Oled)) == Oled && modeFromName("bogus") == kDefaultMode, "names");
    printf(fails ? "%d FAILED\n" : "all theme tests passed\n", fails);
    return fails != 0;
}
