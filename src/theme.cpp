#include "theme.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <mutex>
#ifdef _WIN32
#include <windows.h>
#endif

namespace theme {

// ---------------------------------------------------------------- colour maths
static double lin(int c) {
    double v = c / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}
double luminance(uint32_t c) {
    return 0.2126 * lin((c >> 16) & 255) + 0.7152 * lin((c >> 8) & 255) + 0.0722 * lin(c & 255);
}
double contrast(uint32_t a, uint32_t b) {
    double la = luminance(a), lb = luminance(b);
    if (la < lb) std::swap(la, lb);
    return (la + 0.05) / (lb + 0.05);
}
uint32_t mix(uint32_t a, uint32_t b, float t) {
    t = std::clamp(t, 0.f, 1.f);
    auto ch = [&](int sh) {
        return (uint32_t)std::lround(((a >> sh) & 255) * (1 - t) + ((b >> sh) & 255) * t) << sh;
    };
    return ch(16) | ch(8) | ch(0);
}
uint32_t over(uint32_t fill, int alpha, uint32_t under) { return mix(under, fill, std::clamp(alpha, 0, 255) / 255.f); }
uint32_t rotateHue(uint32_t c, float deg) {
    float r = ((c >> 16) & 255) / 255.f, g = ((c >> 8) & 255) / 255.f, b = (c & 255) / 255.f;
    float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn, h = 0;
    if (d > 0) {
        if (mx == r) h = std::fmod((g - b) / d, 6.f);
        else if (mx == g) h = (b - r) / d + 2;
        else h = (r - g) / d + 4;
        h *= 60;
    }
    float sat = mx > 0 ? d / mx : 0, v = mx;
    h = std::fmod(h + deg + 720.f, 360.f);
    float cc = v * sat, x = cc * (1 - std::fabs(std::fmod(h / 60.f, 2.f) - 1)), m = v - cc;
    float rr = 0, gg = 0, bb = 0;
    if (h < 60) rr = cc, gg = x;
    else if (h < 120) rr = x, gg = cc;
    else if (h < 180) gg = cc, bb = x;
    else if (h < 240) gg = x, bb = cc;
    else if (h < 300) rr = x, bb = cc;
    else rr = cc, bb = x;
    auto q = [](float f) { return (uint32_t)std::lround(std::clamp(f, 0.f, 1.f) * 255); };
    return q(rr + m) << 16 | q(gg + m) << 8 | q(bb + m);
}

// Move `c` toward `to` until it reaches `ratio` contrast against every surface given.
static uint32_t readableOn(uint32_t c, uint32_t to, double ratio, std::initializer_list<uint32_t> surfaces) {
    for (int i = 0; i <= 40; ++i) {
        uint32_t m = mix(c, to, i / 40.f);
        bool ok = true;
        for (uint32_t s : surfaces) ok = ok && contrast(m, s) >= ratio;
        if (ok) return m;
    }
    return to;
}

// ---------------------------------------------------------------- palettes
Palette build(int mode, uint32_t accent) {
    if (mode != Oled) mode = Dark;
    accent &= 0xFFFFFF;
    Palette p;
    p.mode = mode;

    if (mode == Oled) {
        // True OLED: the canvas and the navigation are #000000 so those pixels stay off. Cards and floating glass are
        // near-black dark glass, separated by luminous white hairlines and a white specular line along the top edge.
        // Nothing glows, and no shadows (they can't show on black).
        p.bg = 0x000000; p.bgTop = 0x000000; p.sidebar = 0x000000; p.card = 0x060709; p.cardHi = 0x0D0E11; p.popup = 0x08090B;
        p.well = 0x000000;
        p.border = 0x1E1F22; p.divider = 0x151618; p.frame = 0x111214; p.frameHover = 0x18191C; p.frameActive = 0x202124;
        p.button = 0x111214; p.buttonHover = 0x1A1B1E; p.buttonActive = 0x232427; p.buttonDim = 0x0A0A0B;
        p.scroll = 0x2A2B2E; p.scrollHover = 0x38393D; p.scrollActive = 0x46474B;
        p.toggleOff = 0x2A2B30; p.toggleOffHover = 0x34353B; p.badge = 0x141416; p.badgeLine = 0x29292C;
        p.hoverOverlay = 0xFFFFFF; p.hoverAlpha = 12; p.dimAlpha = 0.74f; p.shadowAlpha = 0;
        p.glassAlpha = 255; p.sidebarAlpha = 255; p.popupAlpha = 252;
        p.hairline = 0xFFFFFF; p.hairlineAlpha = 28; p.popupHairlineAlpha = 36;
        p.specular = 0xFFFFFF; p.specularAlpha = 26; p.sheenAlpha = 0;
        p.header = 0x000000; p.sideEdgeAlpha = 26; p.tint = 0xFFFFFF; p.navAlpha = 16;
        p.fieldAlpha = 14; p.fieldHoverAlpha = 20; p.fieldActiveAlpha = 26;
        p.ctlAlpha = 14; p.ctlHoverAlpha = 22; p.ctlActiveAlpha = 30; p.ctlEdgeAlpha = 30; p.ctlText = 0xECEEF2;
        p.statusEdgeAlpha = 70;
        p.text = 0xF2F3F6; p.textSoft = 0xC6CAD2; p.textNav = 0xB8BDC6; p.muted = 0x949BA8; p.dim = 0x6A707C; p.iconLine = 0xAAAFB9;
        p.green = 0x4FC48C; p.amber = 0xE7B052; p.red = 0xF0716F; p.cyan = 0x67D4EA;
        p.dangerBg = 0x1B0D0D; p.dangerHover = 0x2A1314; p.dangerText = 0xF0716F;
        p.artBody = 0xD4D7DE; p.artBodyOff = 0x6C707A; p.artDark = 0x1E1F23; p.artPad = 0x121316;
    } else {
        // Dark: a neutral charcoal canvas (#0E1015 at the top of the window shading down to #090A0D), a recessed
        // navigation panel, elevated glass cards (~80%) with 8.6% white hairlines and a 10% specular top edge, and
        // soft diffused shadows. No colour in the chrome: the accent is kept for active and primary things.
        p.bg = 0x0A0B0E; p.bgTop = 0x0E1015; p.sidebar = 0x0B0C10; p.card = 0x15171C; p.cardHi = 0x1B1D23; p.popup = 0x17191E;
        p.well = 0x08090B;
        p.border = 0x25272D; p.divider = 0x1C1E23; p.frame = 0x14161A; p.frameHover = 0x191B20; p.frameActive = 0x1F2127;
        p.button = 0x1B1D22; p.buttonHover = 0x22242A; p.buttonActive = 0x2A2C32; p.buttonDim = 0x15171B;
        p.scroll = 0x2C2E34; p.scrollHover = 0x383A41; p.scrollActive = 0x45474E;
        p.toggleOff = 0x2B2D33; p.toggleOffHover = 0x34363D; p.badge = 0x1E2025; p.badgeLine = 0x2D2F35;
        p.hoverOverlay = 0xFFFFFF; p.hoverAlpha = 10; p.dimAlpha = 0.60f; p.shadowAlpha = 46;
        p.glassAlpha = 204; p.sidebarAlpha = 255; p.popupAlpha = 248;
        p.hairline = 0xFFFFFF; p.hairlineAlpha = 22; p.popupHairlineAlpha = 32;
        p.specular = 0xFFFFFF; p.specularAlpha = 26; p.sheenAlpha = 4;
        p.header = 0x0E1015; p.sideEdgeAlpha = 18; p.tint = 0xFFFFFF; p.navAlpha = 14;
        p.fieldAlpha = 9; p.fieldHoverAlpha = 14; p.fieldActiveAlpha = 19;
        p.ctlAlpha = 12; p.ctlHoverAlpha = 19; p.ctlActiveAlpha = 27; p.ctlEdgeAlpha = 28; p.ctlText = 0xECEEF2;
        p.statusEdgeAlpha = 70;
        p.text = 0xF0F2F5; p.textSoft = 0xC6CAD2; p.textNav = 0xB8BDC6; p.muted = 0x969DAA; p.dim = 0x6A707C; p.iconLine = 0xAAAFB9;
        p.green = 0x4FC48C; p.amber = 0xE7B052; p.red = 0xF0716F; p.cyan = 0x67D4EA;
        p.dangerBg = 0x2A1617; p.dangerHover = 0x381C1E; p.dangerText = 0xF0716F;
        p.artBody = 0xD4D7DE; p.artBodyOff = 0x868B96; p.artDark = 0x2A2C32; p.artPad = 0x1C1E23;
    }

    // accent tokens
    p.accent = accent;
    // white text on the accent while it stays clearly readable (semibold button text, >= 4:1), else the dark ink #0B0F17
    p.onAccent = contrast(0xFFFFFF, accent) >= 4.0 || contrast(0xFFFFFF, accent) >= contrast(0x0B0F17, accent) ? 0xFFFFFF : 0x0B0F17;
    // hover / pressed shades: hover lighter, pressed darker, unless that would make the text on top hard to read;
    // then they move the other way
    auto shade = [&](float amount, bool lighter) {
        uint32_t want = mix(accent, lighter ? 0xFFFFFF : 0x000000, amount);
        if (contrast(p.onAccent, want) >= 4.0 || contrast(p.onAccent, want) >= contrast(p.onAccent, accent)) return want;
        return mix(accent, lighter ? 0x000000 : 0xFFFFFF, amount);
    };
    // hover goes lighter, except for accents that are already very bright (yellow, cyan...)
    p.accentHover = shade(0.15f, luminance(accent) < 0.55);
    p.accentActive = shade(0.15f, false);
    if (accent == kDefaultAccent) p.accentHover = 0x869CBD, p.accentActive = 0x627796;  // the design's own shades
    // accent as text / icons / outlines: lightened until readable on every surface
    uint32_t glassCard = over(p.card, p.glassAlpha, p.bg), glassSide = over(p.sidebar, p.sidebarAlpha, p.bg);
    p.accentText = readableOn(accent, 0xFFFFFF, 4.5, {p.bg, p.card, p.sidebar, glassCard, glassSide});
    p.accentSubtle = mix(p.card, accent, 0.18f);
    p.accentBorder = mix(p.card, p.accentText, 0.55f);
    p.focus = p.accentText;
    p.accentEdge = contrast(accent, p.card) < 1.6 || contrast(accent, p.bg) < 1.6;
    return p;
}

Palette blend(const Palette& a, const Palette& b, float t) {
    t = std::clamp(t, 0.f, 1.f);
    if (t >= 1.f) return b;
    Palette p = b;
    auto ci = [&](int x, int y) { return (int)std::lround(x + (y - x) * t); };
#define PL_COL(f) p.f = mix(a.f, b.f, t);
#define PL_INT(f) p.f = ci(a.f, b.f);
    PL_COL(bg) PL_COL(bgTop) PL_COL(sidebar) PL_COL(card) PL_COL(cardHi) PL_COL(popup) PL_COL(well)
    PL_COL(border) PL_COL(divider) PL_COL(frame) PL_COL(frameHover) PL_COL(frameActive)
    PL_COL(button) PL_COL(buttonHover) PL_COL(buttonActive) PL_COL(buttonDim)
    PL_COL(scroll) PL_COL(scrollHover) PL_COL(scrollActive)
    PL_COL(toggleOff) PL_COL(toggleOffHover) PL_COL(badge) PL_COL(badgeLine) PL_COL(hoverOverlay)
    PL_INT(hoverAlpha) PL_INT(shadowAlpha) PL_INT(glassAlpha) PL_INT(sidebarAlpha) PL_INT(popupAlpha)
    PL_COL(hairline) PL_INT(hairlineAlpha) PL_INT(popupHairlineAlpha) PL_COL(specular) PL_INT(specularAlpha) PL_INT(sheenAlpha)
    PL_COL(header) PL_INT(sideEdgeAlpha) PL_COL(tint)
    PL_INT(navAlpha) PL_INT(fieldAlpha) PL_INT(fieldHoverAlpha) PL_INT(fieldActiveAlpha)
    PL_INT(ctlAlpha) PL_INT(ctlHoverAlpha) PL_INT(ctlActiveAlpha) PL_INT(ctlEdgeAlpha) PL_COL(ctlText) PL_INT(statusEdgeAlpha)
    PL_COL(text) PL_COL(textSoft) PL_COL(textNav) PL_COL(muted) PL_COL(dim) PL_COL(iconLine)
    PL_COL(green) PL_COL(amber) PL_COL(red) PL_COL(cyan) PL_COL(dangerBg) PL_COL(dangerHover) PL_COL(dangerText)
    PL_COL(artBody) PL_COL(artBodyOff) PL_COL(artDark) PL_COL(artPad)
    PL_COL(accent) PL_COL(accentHover) PL_COL(accentActive) PL_COL(onAccent) PL_COL(accentText) PL_COL(accentSubtle)
    PL_COL(accentBorder) PL_COL(focus)
#undef PL_COL
#undef PL_INT
    p.dimAlpha = a.dimAlpha + (b.dimAlpha - a.dimAlpha) * t;
    return p;
}

// ---------------------------------------------------------------- shared state
static std::mutex g_mx;
static Palette g_cur = build(kDefaultMode, kDefaultAccent);
static int g_mode = kDefaultMode;
static uint32_t g_accent = kDefaultAccent;
static std::atomic<uint32_t> g_gen{1};

bool motionEnabled() {
#ifdef _WIN32
    BOOL on = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return on != FALSE;
#endif
    return true;
}

static void rebuild() {
    Palette p = build(g_mode, g_accent);
    g_cur = p;
    g_gen.fetch_add(1);
}

void set(int mode, uint32_t accent) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_mode = mode == Oled ? Oled : Dark;
    g_accent = accent & 0xFFFFFF;
    rebuild();
}
Palette current() {
    std::lock_guard<std::mutex> lk(g_mx);
    return g_cur;
}
uint32_t generation() { return g_gen.load(); }

// ---------------------------------------------------------------- names
const char* modeName(int m) {
    return m == Oled ? "oled" : "dark";
}
int modeFromName(const std::string& s) {
    return s == "oled" ? Oled : Dark;  // older configs may say "system" or "light": both open in Dark now
}
std::string toHex(uint32_t c) {
    char b[8];
    snprintf(b, sizeof b, "#%06X", c & 0xFFFFFF);
    return b;
}
bool parseHex(const std::string& in, uint32_t* out) {
    std::string s;
    for (char ch : in)
        if (!std::isspace((unsigned char)ch)) s += ch;
    if (!s.empty() && s[0] == '#') s.erase(0, 1);
    if (s.size() != 3 && s.size() != 6) return false;
    for (char ch : s)
        if (!std::isxdigit((unsigned char)ch)) return false;
    if (s.size() == 3) s = {s[0], s[0], s[1], s[1], s[2], s[2]};
    *out = (uint32_t)std::stoul(s, nullptr, 16);
    return true;
}

}  // namespace theme
