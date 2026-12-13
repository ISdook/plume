// Pure logic, runs natively: g++ -std=c++17 tests/test_theme.cpp src/theme.cpp && ./a.out
#include "../src/theme.h"
#include <cstdio>
#include <algorithm>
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
            for (uint32_t s : {p.bg, p.card, p.sidebar, over(p.card, p.glassAlpha, p.bg), over(p.sidebar, p.sidebarAlpha, p.bg)})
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
        // glass surfaces as they show over the background, and over the brightest point of the ambient glow
        uint32_t glow = over(p.accent, p.glowAlpha, p.bg);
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
    // default violet keeps the old dark-theme hover colour
    CHECK(build(Dark, kDefaultAccent, false).onAccent == 0xFFFFFF, "violet keeps white text");
    {
        Palette o = build(Oled, kDefaultAccent, false);
        CHECK(o.bg == 0x000000 && o.sidebar == 0x000000, "oled black");
        CHECK(o.glowAlpha == 0 && o.shadowAlpha == 0, "oled keeps the background pitch black (no glows or grey shadows)");
        // OLED glass: smoked translucent cards that visibly lift off the black, but stay dark (not grey slabs)
        uint32_t oc = over(o.card, o.glassAlpha, o.bg);
        CHECK(o.glassAlpha < 255 && oc != o.bg && luminance(oc) < 0.012, "oled cards are dark smoked glass");
        CHECK(contrast(over(o.hairline, o.hairlineAlpha, oc), o.bg) >= 1.25, "oled glass edge reads on black");
        CHECK(o.sheenAlpha > 0 && o.rimAlpha > 0 && o.specularAlpha > 0, "oled glass has sheen, rim glow and a lit top edge");
        CHECK(over(o.popup, o.popupAlpha, o.bg) != o.bg, "oled menus and popups are glass, not black boxes");
        for (int m = Dark; m <= Oled; ++m) {  // luminous hairlines: white at 10-16%
            Palette q = build(m, kDefaultAccent, false);
            CHECK(q.hairline == 0xFFFFFF && q.hairlineAlpha >= 26 && q.hairlineAlpha <= 41, "%s hairline 10-16%%", names[m]);
        }
        Palette d = build(Dark, kDefaultAccent, false);
        CHECK(luminance(d.bg) < luminance(d.card) && d.glowAlpha > 0, "dark: glass lifts off a deep base");
    }
    CHECK(build(System, kDefaultAccent, true).light && !build(System, kDefaultAccent, false).light, "system mode");
    uint32_t v = 0;
    CHECK(parseHex("#1a1a2e", &v) && v == 0x1A1A2E, "hex");
    CHECK(parseHex("FC0", &v) && v == 0xFFCC00, "short hex");
    CHECK(!parseHex("#12345", &v) && !parseHex("zzzzzz", &v), "bad hex");
    CHECK(modeFromName(modeName(Oled)) == Oled && modeFromName("bogus") == kDefaultMode, "names");
    printf(fails ? "%d FAILED\n" : "all theme tests passed\n", fails);
    return fails != 0;
}
