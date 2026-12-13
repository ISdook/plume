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
Palette build(int mode, uint32_t accent, bool sysLight) {
    if (mode == System) mode = sysLight ? Light : Dark;
    if (mode != Light && mode != Oled) mode = Dark;
    accent &= 0xFFFFFF;
    Palette p;
    p.mode = mode;
    p.light = mode == Light;

    if (mode == Light) {
        p.bg = 0xF0F2F5; p.sidebar = 0xF7F8FA; p.card = 0xFFFFFF; p.cardHi = 0xF6F7F9; p.popup = 0xFFFFFF; p.well = 0xEFF1F4;
        p.border = 0xDCDFE5; p.divider = 0xE1E4E9; p.frame = 0xEDEFF3; p.frameHover = 0xE3E6EB; p.frameActive = 0xD9DDE4;
        p.button = 0xE9EBEF; p.buttonHover = 0xDFE2E8; p.buttonActive = 0xD4D8DF; p.buttonDim = 0xEEF0F3;
        p.scroll = 0xC9CDD5; p.scrollHover = 0xB3B8C2; p.scrollActive = 0x9DA3AF;
        p.toggleOff = 0xC9CDD5; p.toggleOffHover = 0xB8BDC7; p.badge = 0xE3E6EB; p.badgeLine = 0xC3C8D1;
        p.hoverOverlay = 0x000000; p.hoverAlpha = 12; p.dimAlpha = 0.32f; p.shadowAlpha = 16;
        p.glassAlpha = 224; p.sidebarAlpha = 196; p.popupAlpha = 250;
        p.hairline = 0x0F172A; p.hairlineAlpha = 22; p.specular = 0xFFFFFF; p.specularAlpha = 255; p.glowAlpha = 30;
        p.sheenAlpha = 0; p.rimAlpha = 0;  // light glass is already white at the top
        p.text = 0x15171C; p.textSoft = 0x343944; p.textNav = 0x464C58; p.muted = 0x5F6673; p.dim = 0x8A909C; p.iconLine = 0x5F6673;
        p.green = 0x047857; p.amber = 0xB45309; p.red = 0xC81E1E; p.cyan = 0x0E7490;
        p.dangerBg = 0xFDE7E7; p.dangerHover = 0xFAD2D2; p.dangerText = 0xB91C1C;
        p.artBody = 0x5A606C; p.artBodyOff = 0xA4AAB5; p.artDark = 0xE4E7EC; p.artPad = 0x2A2E3A;
    } else if (mode == Oled) {
        // pure black canvas with smoked glass floating on it: the cards, menus and popups are dark translucent
        // glass (visibly lifted off the black), lit by crisp hairlines, a top-edge highlight and an accent rim
        p.bg = 0x000000; p.sidebar = 0x000000; p.card = 0x17171D; p.cardHi = 0x202028; p.popup = 0x15151A; p.well = 0x060607;
        // controls float on the glass as slightly brighter smoked pills
        p.border = 0x2C2C34; p.divider = 0x1F1F25; p.frame = 0x1D1D23; p.frameHover = 0x25252C; p.frameActive = 0x2E2E36;
        p.button = 0x212128; p.buttonHover = 0x2A2A32; p.buttonActive = 0x34343D; p.buttonDim = 0x18181D;
        p.scroll = 0x2A2A31; p.scrollHover = 0x36363E; p.scrollActive = 0x42424B;
        p.toggleOff = 0x313139; p.toggleOffHover = 0x3B3B44; p.badge = 0x232329; p.badgeLine = 0x34343C;
        p.hoverOverlay = 0xFFFFFF; p.hoverAlpha = 12; p.dimAlpha = 0.7f; p.shadowAlpha = 0;
        // the canvas stays true black: no backdrop glows and no grey shadows. The glass reads through its smoked
        // fill, a vertical sheen, luminous hairlines (white at ~14%), a bright top edge and a faint accent rim.
        p.glassAlpha = 200; p.sidebarAlpha = 255; p.popupAlpha = 246;
        p.hairline = 0xFFFFFF; p.hairlineAlpha = 36; p.specular = 0xFFFFFF; p.specularAlpha = 96; p.glowAlpha = 0;
        p.sheenAlpha = 16; p.rimAlpha = 22;
        p.text = 0xF2F2F5; p.textSoft = 0xCFD0D6; p.textNav = 0xB9BAC1; p.muted = 0x8E9099; p.dim = 0x5E6068; p.iconLine = 0xA9ABB3;
        p.green = 0x34D399; p.amber = 0xFBBF24; p.red = 0xF87171; p.cyan = 0x22D3EE;
        p.dangerBg = 0x2A1015; p.dangerHover = 0x40161E; p.dangerText = 0xFCA5A5;
        p.artBody = 0xD6D9E4; p.artBodyOff = 0x6E7280; p.artDark = 0x202226; p.artPad = 0x141518;
    } else {
        // deep charcoal / slate base with layered glass on top
        p.bg = 0x0C0D11; p.sidebar = 0x13141A; p.card = 0x1A1C23; p.cardHi = 0x22242D; p.popup = 0x1B1D24; p.well = 0x101116;
        p.border = 0x2C2E38; p.divider = 0x23252D; p.frame = 0x22242C; p.frameHover = 0x2A2C35; p.frameActive = 0x33353F;
        p.button = 0x262830; p.buttonHover = 0x2F313B; p.buttonActive = 0x383A45; p.buttonDim = 0x1D1F26;
        p.scroll = 0x2E3039; p.scrollHover = 0x3A3C46; p.scrollActive = 0x474955;
        p.toggleOff = 0x353741; p.toggleOffHover = 0x40424D; p.badge = 0x282A33; p.badgeLine = 0x3C3E49;
        p.hoverOverlay = 0xFFFFFF; p.hoverAlpha = 10; p.dimAlpha = 0.6f; p.shadowAlpha = 70;
        p.glassAlpha = 214; p.sidebarAlpha = 210; p.popupAlpha = 250;
        p.hairline = 0xFFFFFF; p.hairlineAlpha = 28; p.specular = 0xFFFFFF; p.specularAlpha = 64; p.glowAlpha = 34;
        p.sheenAlpha = 12; p.rimAlpha = 0;
        p.text = 0xECEDF0; p.textSoft = 0xC8CAD1; p.textNav = 0xB3B6BE; p.muted = 0x9295A0; p.dim = 0x63666F; p.iconLine = 0xAEB0B8;
        p.green = 0x34D399; p.amber = 0xFBBF24; p.red = 0xF87171; p.cyan = 0x22D3EE;
        p.dangerBg = 0x3A1F23; p.dangerHover = 0x55262D; p.dangerText = 0xFCA5A5;
        p.artBody = 0xD6D9E4; p.artBodyOff = 0x8A8FA0; p.artDark = 0x2A2E3A; p.artPad = 0x1C1F2A;
    }

    // accent tokens
    p.accent = accent;
    // white text on the accent while it stays clearly readable (semibold button text, >= 4:1), else near-black
    p.onAccent = contrast(0xFFFFFF, accent) >= 4.0 || contrast(0xFFFFFF, accent) >= contrast(0x101114, accent) ? 0xFFFFFF : 0x101114;
    // hover / pressed shades: lighter on dark themes, darker on light ones, unless that would make
    // the text on top hard to read; then they move the other way
    auto shade = [&](float amount, bool lighter) {
        uint32_t want = mix(accent, lighter ? 0xFFFFFF : 0x000000, amount);
        if (contrast(p.onAccent, want) >= 4.0 || contrast(p.onAccent, want) >= contrast(p.onAccent, accent)) return want;
        return mix(accent, lighter ? 0x000000 : 0xFFFFFF, amount);
    };
    // on dark themes hover goes lighter, except for accents that are already very bright (yellow, cyan...)
    p.accentHover = shade(p.light ? 0.10f : 0.15f, !p.light && luminance(accent) < 0.55);
    p.accentActive = shade(p.light ? 0.20f : 0.15f, false);
    // accent as text / icons / outlines: darkened on light themes, lightened on dark ones, until readable
    uint32_t glassCard = over(p.card, p.glassAlpha, p.bg), glassSide = over(p.sidebar, p.sidebarAlpha, p.bg);
    p.accentText = readableOn(accent, p.light ? 0x000000 : 0xFFFFFF, 4.5, {p.bg, p.card, p.sidebar, glassCard, glassSide});
    p.accentSubtle = mix(p.card, accent, p.light ? 0.12f : 0.18f);
    p.accentBorder = mix(p.card, p.accentText, 0.55f);
    p.focus = p.accentText;
    p.accent2 = rotateHue(accent, -65.f);
    if (accent == kDefaultAccent) p.accent2 = 0x22D3EE;  // Plume's violet -> cyan glow
    p.accentEdge = contrast(accent, p.card) < 1.6 || contrast(accent, p.bg) < 1.6;
    return p;
}

// ---------------------------------------------------------------- shared state
static std::mutex g_mx;
static Palette g_cur = build(kDefaultMode, kDefaultAccent, false);
static int g_mode = kDefaultMode;
static uint32_t g_accent = kDefaultAccent;
static std::atomic<uint32_t> g_gen{1};

bool systemLight() {
#ifdef _WIN32
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        return v != 0;
#endif
    return false;
}

bool motionEnabled() {
#ifdef _WIN32
    BOOL on = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return on != FALSE;
#endif
    return true;
}

static void rebuild() {
    Palette p = build(g_mode, g_accent, g_mode == System && systemLight());
    g_cur = p;
    g_gen.fetch_add(1);
}

void set(int mode, uint32_t accent) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_mode = std::clamp(mode, 0, 3);
    g_accent = accent & 0xFFFFFF;
    rebuild();
}
void systemChanged() {
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_mode != System) return;
    bool was = g_cur.light;
    if (systemLight() != was) rebuild();
}
Palette current() {
    std::lock_guard<std::mutex> lk(g_mx);
    return g_cur;
}
uint32_t generation() { return g_gen.load(); }

// ---------------------------------------------------------------- names
const char* modeName(int m) {
    switch (m) {
        case System: return "system";
        case Light: return "light";
        case Oled: return "oled";
        default: return "dark";
    }
}
int modeFromName(const std::string& s) {
    if (s == "system") return System;
    if (s == "light") return Light;
    if (s == "dark") return Dark;
    if (s == "oled") return Oled;
    return kDefaultMode;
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
