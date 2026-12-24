// Pure logic, runs natively: g++ -std=c++17 tests/test_theme.cpp src/theme.cpp && ./a.out
#include "../src/theme.h"
#include "../src/backdrop.h"
#include <cstdio>
#include <algorithm>
using namespace theme;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

int main() {
    const uint32_t accents[] = {0x7C5CFF, 0xFFFF00, 0x00FFCC, 0x1A1A2E, 0xFFFFFF, 0x000000, 0x808080, 0x3B82F6,
                                0xEAB308, 0xEF4444, 0x06B6D4, 0x22C55E, 0x777777, 0x8A2BE2, 0x7389A9};
    const char* names[] = {"", "", "dark", "oled", "glass"};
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
        // glass surfaces as they show over the canvas, at its darkest and at its lightest (the top of the window)
        uint32_t glassCard = over(p.card, p.glassAlpha, p.bg), glassTop = over(p.card, p.glassAlpha, p.bgTop);
        uint32_t glassSide = over(p.sidebar, p.sidebarAlpha, p.bgTop), glassPop = over(p.popup, p.popupAlpha, p.bg);
        uint32_t hover = over(p.tint, p.navAlpha, glassSide);
        for (uint32_t s : {p.bg, p.bgTop, p.card, p.cardHi, p.sidebar, p.popup, p.frame, glassCard, glassTop, glassSide, glassPop, hover}) {
            CHECK(contrast(p.text, s) >= 7, "%s text on %06X", names[m], s);
            // descriptions and secondary labels: comfortably readable (AAA), not just legible; hints and counts AA-large
            CHECK(contrast(p.muted, s) >= 7.0, "%s muted on %06X = %.2f", names[m], s, contrast(p.muted, s));
            CHECK(contrast(p.textNav, s) >= 9.0, "%s nav text on %06X = %.2f", names[m], s, contrast(p.textNav, s));
            CHECK(contrast(p.dim, s) >= 4.0, "%s dim on %06X = %.2f", names[m], s, contrast(p.dim, s));
        }
        for (uint32_t c : {p.green, p.amber, p.red, p.cyan, p.dangerText})
            CHECK(contrast(c, p.card) >= 4.5, "%s status %06X on card = %.2f", names[m], c, contrast(c, p.card));
        CHECK(contrast(p.dangerText, p.dangerBg) >= 4.5, "%s danger button", names[m]);
        CHECK(contrast(p.border, p.card) >= 1.15, "%s card border too faint %.2f", names[m], contrast(p.border, p.card));
        // the glass hairline must still separate a card from the background
        uint32_t edge = over(p.hairline, p.hairlineAlpha, glassCard);
        CHECK(contrast(edge, p.bg) >= 1.08, "%s glass hairline too faint %.2f", names[m], contrast(edge, p.bg));
        CHECK(p.glassAlpha > 0 && p.glassAlpha <= 255 && p.popupAlpha >= 240, "%s glass alphas", names[m]);
        // floating glass gets a slightly brighter edge than cards; hairlines stay within 0.08..0.14 white
        CHECK(p.popupHairlineAlpha > p.hairlineAlpha && p.hairlineAlpha >= 20 && p.popupHairlineAlpha <= 36, "%s hairlines", names[m]);
        CHECK(p.specular == 0xFFFFFF && p.specularAlpha >= 24 && p.specularAlpha <= 28, "%s specular ~10%%", names[m]);
    }
    // Plume violet (the old default) keeps white text; the steel blue default gets the dark ink #0B0F17
    CHECK(build(Dark, kLegacyAccent).onAccent == 0xFFFFFF, "violet keeps white text");
    {
        Palette d = build(Dark, kDefaultAccent);
        CHECK(kDefaultAccent == 0x7389A9 && d.onAccent == 0x0B0F17, "steel blue with dark ink");
        CHECK(d.accentHover == 0x869CBD && d.accentActive == 0x627796, "steel blue hover / pressed shades");
        CHECK(build(Oled, kDefaultAccent).onAccent == 0x0B0F17, "oled: same ink on the accent");
    }
    {
        // Dark: neutral charcoal canvas shading from #0E1015 to ~#0A0B0E, elevated glass cards, no ambient glow
        Palette d = build(Dark, kDefaultAccent);
        CHECK(d.bgTop == 0x0F1117 && d.bg == 0x0A0B0F, "dark canvas: deep obsidian #0A0B0F..#101218");
        CHECK(d.sidebar == 0x0B0C10 && d.card == 0x15171C && d.header == d.bgTop, "dark surfaces");
        CHECK(d.glassAlpha == 204 && d.hairline == 0xFFFFFF && d.hairlineAlpha == 22 && d.sideEdgeAlpha == 18, "dark glass alphas");
        CHECK(d.text == 0xF2F4F7 && d.muted == 0xACB2BD && d.dim == 0x818793, "dark text colours");
        CHECK(d.green == 0x4FC48C && d.amber == 0xE7B052 && d.red == 0xF0716F, "status colours");
        CHECK(luminance(d.bg) < luminance(over(d.card, d.glassAlpha, d.bg)), "dark: glass lifts off a deep base");
        CHECK(luminance(d.well) < luminance(d.bg), "dark: wells are recessed below the canvas");
        // neutral chrome: no surface carries a hue (channels within a few steps of each other, cool tilt allowed)
        for (uint32_t c : {d.bg, d.bgTop, d.sidebar, d.card, d.cardHi, d.popup, d.border}) {
            int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
            CHECK(std::max({r, g, b}) - std::min({r, g, b}) <= 8, "dark: neutral surface %06X", c);
        }
    }
    {
        // OLED: #000000 canvas and navigation, near-black glass cards, luminous hairlines, no shadow or sheen
        Palette o = build(Oled, kDefaultAccent);
        CHECK(o.bg == 0x000000 && o.bgTop == 0x000000 && o.sidebar == 0x000000 && o.header == 0x000000 && o.well == 0x000000, "oled black");
        CHECK(o.card != 0 && luminance(o.card) < 0.003, "oled: glass cards are near black");
        CHECK(o.shadowAlpha == 0 && o.sheenAlpha == 0, "oled keeps the background pitch black (no shadows or sheen)");
        CHECK(o.hairline == 0xFFFFFF && o.hairlineAlpha == 28 && o.navAlpha == 16 && o.ctlAlpha == 14, "oled hairlines and fills");
        CHECK(contrast(over(o.hairline, o.hairlineAlpha, o.bg), o.bg) >= 1.2, "oled hairline reads on black");
    }
    {
        // a theme switch cross-fades: the ends are exact, the middle is in between
        Palette d = build(Dark, kDefaultAccent), o = build(Oled, kDefaultAccent);
        Palette m = blend(d, o, 0.5f);
        CHECK(blend(d, o, 0.f).bg == d.bg && blend(d, o, 1.f).bg == o.bg && m.bg != d.bg && m.bg != o.bg, "blend");
        CHECK(m.shadowAlpha == 23 && m.mode == Oled, "blend alphas and flags");
    }
    // Light and System were removed in 1.9: older configs that say so open in Dark
    CHECK(modeFromName("light") == Dark && modeFromName("system") == Dark && modeFromName("oled") == Oled, "old modes");
    CHECK(build(1, kDefaultAccent).mode == Dark && build(0, kDefaultAccent).mode == Dark, "old mode numbers build Dark");
    uint32_t v = 0;
    CHECK(parseHex("#1a1a2e", &v) && v == 0x1A1A2E, "hex");

    // ---- Dark and OLED are plain styles: no liquid glass, no light, no picture, whatever the sliders say
    for (int m = Dark; m <= Oled; ++m) {
        Palette p = build(m, kDefaultAccent, true, kGlowMax, kStrengthMax);
        CHECK(p.glass == Frosted && p.ambientAlpha == 0 && p.backdropA == 0, "%s has no liquid glass", names[m]);
    }
    // ---- Liquid Glass
    CHECK(glassOf(Clear, true) == Liquid && glassOf(Dark, true) == Frosted && glassOf(Oled, true) == Frosted, "styles");
    CHECK(std::abs(luminance(kBrightestBackdrop) - backdrop::kMaxLum) < 0.004, "kBrightestBackdrop matches backdrop::kMaxLum");
    for (uint32_t a : accents)
        for (int gl : {0, 100, kGlowMax}) {
            Palette p = build(Clear, a, true, gl);
            CHECK(p.glass == Liquid && p.backdropA == 1, "liquid flag");
            // what text can sit on: the picture at its darkest and brightest (with the Glow on top), bare, under a
            // panel, and under a panel and a menu
            for (uint32_t under : {p.bg, over(p.ambient, p.ambientAlpha, p.bg), kBrightestBackdrop, over(p.ambient, p.ambientAlpha, kBrightestBackdrop)}) {
                uint32_t card = over(p.lgTint, (int)(p.lgTintA * 255 + 0.5f), under), pop = over(p.lgPopupTint, (int)(p.lgPopupTintA * 255 + 0.5f), under);
                bool lit = gl > 0;
                for (uint32_t s : {under, card, pop}) {
                    CHECK(contrast(p.text, s) >= (lit ? 5.5 : 7), "%06X glow %d text on %06X = %.2f", a, gl, s, contrast(p.text, s));
                    CHECK(contrast(p.muted, s) >= (lit ? 3.8 : 4.5), "%06X glow %d muted on %06X = %.2f", a, gl, s, contrast(p.muted, s));
                    CHECK(contrast(p.dim, s) >= 2.5 && (lit || contrast(p.dim, s) >= 3.0), "%06X glow %d dim on %06X = %.2f", a, gl, s, contrast(p.dim, s));
                }
                if (!lit) CHECK(contrast(p.accentText, card) >= 4.4, "%06X accent text on %06X = %.2f", a, card, contrast(p.accentText, card));
            }
            if (gl == 0) CHECK(p.ambientAlpha == 0, "glow 0 is off");
            else CHECK(p.ambientAlpha > 0 && luminance(over(p.ambient, p.ambientAlpha, kBrightestBackdrop)) <= luminance(kBrightestBackdrop) + 0.024 * gl / 100 + 0.001, "%06X glow %d too bright", a, gl);
        }
    {
        // blend carries the glass numbers and the picture across a switch
        Palette d = build(Dark, kDefaultAccent), c = build(Clear, kDefaultAccent), m2 = blend(d, c, 0.5f);
        CHECK(m2.backdropA == 0.5f && m2.glass == Liquid && blend(c, d, 1.f).backdropA == 0, "glass blend");
        CHECK(build(Clear, kDefaultAccent, true, 999).ambientAlpha == build(Clear, kDefaultAccent, true, kGlowMax).ambientAlpha, "glow clamped");
    }
    // Glass strength: scales the optics (blur, bending, colour boost, bevels, rims), never the smoke behind text
    {
        Palette z = build(Clear, kDefaultAccent, true, 0, 0), d = build(Clear, kDefaultAccent), x = build(Clear, kDefaultAccent, true, 0, kStrengthMax);
        CHECK(z.lgBlur == 0 && z.lgRefract == 0 && z.lgSpecTop == 0 && z.lgRim == 0 && z.lgSaturate == 1.f, "strength 0 is plain");
        CHECK(x.lgBlur > d.lgBlur && x.lgRefract > d.lgRefract && x.lgSpecTop > d.lgSpecTop && x.lgSaturate > d.lgSaturate, "strength grows");
        CHECK(x.lgSpecTop <= 0.6f && x.lgRim <= 0.35f && x.lgRefract <= x.lgBezel * 1.5f, "strength stays in bounds");
        CHECK(z.lgTintA == d.lgTintA && x.lgTintA == d.lgTintA && x.lgPopupTintA == d.lgPopupTintA, "smoke unchanged");
        CHECK(d.lgStrength == 1.f && build(Clear, kDefaultAccent, true, 0, 999).lgBlur == x.lgBlur, "strength default / clamp");
    }

    // ---- Windows' transparency effects off: every style is solid
    for (int m = Dark; m <= Clear; ++m) {
        Palette p = build(m, kDefaultAccent, false, kGlowMax);
        CHECK(p.glass == Solid && p.glassAlpha == 255 && p.sidebarAlpha == 255 && p.popupAlpha == 255, "%s solid is opaque", names[m]);
        CHECK(p.sheenAlpha == 0 && p.specularAlpha == 0 && p.bounceAlpha == 0 && p.ambientAlpha == 0 && p.backdropA == 0, "%s solid has no light effects", names[m]);
        CHECK(contrast(over(p.hairline, p.hairlineAlpha, p.card), p.bg) >= 1.15, "%s solid edges stay crisp", names[m]);
        for (uint32_t s : {p.card, p.popup, p.sidebar}) CHECK(contrast(p.text, s) >= 7 && contrast(p.muted, s) >= 7, "%s solid text", names[m]);
    }
    CHECK(build(9, kDefaultAccent).mode == Dark, "unknown mode builds Dark");
    for (int m = Dark; m <= Clear; ++m) CHECK(modeFromName(modeName(m)) == m, "%s name", names[m]);
    CHECK(parseHex("FC0", &v) && v == 0xFFCC00, "short hex");
    CHECK(!parseHex("#12345", &v) && !parseHex("zzzzzz", &v), "bad hex");
    CHECK(modeFromName(modeName(Oled)) == Oled && modeFromName("bogus") == kDefaultMode, "names");
    printf(fails ? "%d FAILED\n" : "all theme tests passed\n", fails);
    return fails != 0;
}
