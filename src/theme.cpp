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
        // Pure black (Frosted OLED): canvas, sidebar and card interiors are all #000000 so OLED pixels stay off.
        // Hierarchy comes from crisp 1px white hairlines (11%) and faint white pill fills (7%), never from grey slabs.
        p.bg = 0x000000; p.sidebar = 0x000000; p.card = 0x000000; p.cardHi = 0x0B0C0F; p.popup = 0x000000; p.well = 0x000000;
        p.border = 0x1C1C1C; p.divider = 0x161616; p.frame = 0x121212; p.frameHover = 0x1A1A1A; p.frameActive = 0x222222;
        p.button = 0x121212; p.buttonHover = 0x1C1C1C; p.buttonActive = 0x262626; p.buttonDim = 0x0A0A0A;
        p.scroll = 0x262626; p.scrollHover = 0x333333; p.scrollActive = 0x404040;
        p.toggleOff = 0x2A2A2E; p.toggleOffHover = 0x34343A; p.badge = 0x141414; p.badgeLine = 0x262626;
        p.hoverOverlay = 0xFFFFFF; p.hoverAlpha = 12; p.dimAlpha = 0.72f; p.shadowAlpha = 0;
        p.glassAlpha = 255; p.sidebarAlpha = 255; p.popupAlpha = 255;
        p.hairline = 0xFFFFFF; p.hairlineAlpha = 28; p.specular = 0xFFFFFF; p.specularAlpha = 0;
        p.sheenAlpha = 0; p.rimAlpha = 0;
        p.header = 0x000000; p.warm = 0x000000; p.warmMid = 0x000000; p.warmAlpha = 0; p.warmMidAlpha = 0;
        p.sideEdgeAlpha = 28; p.tint = 0xFFFFFF; p.navAlpha = 18;
        p.fieldAlpha = 18; p.fieldHoverAlpha = 24; p.fieldActiveAlpha = 30;
        p.ctlAlpha = 18; p.ctlHoverAlpha = 28; p.ctlActiveAlpha = 38; p.ctlEdgeAlpha = 31; p.ctlText = 0xECEFF4;
        p.pillFillAlpha = 31; p.pillEdgeAlpha = 71;
        p.text = 0xF3F5F8; p.textSoft = 0xC9CED8; p.textNav = 0xBFC5D0; p.muted = 0x9BA3B4; p.dim = 0x6E7687; p.iconLine = 0xAEB4C0;
        p.green = 0x52C99A; p.amber = 0xEAB354; p.red = 0xF07178; p.cyan = 0x67D4EA;
        p.dangerBg = 0x1E0E0F; p.dangerHover = 0x2E1416; p.dangerText = 0xF07178;
        p.artBody = 0xD6D9E4; p.artBodyOff = 0x6E7280; p.artDark = 0x202226; p.artPad = 0x141518;
    } else {
        // Frosted Dark: deep midnight-navy canvas, a darker sidebar, translucent frosted cards (72%) that pick up a
        // soft warm amber glow behind the right side of the content, and 8% white hairlines.
        p.bg = 0x0A0C12; p.sidebar = 0x080A0F; p.card = 0x11141D; p.cardHi = 0x181C28; p.popup = 0x11141D; p.well = 0x080A0F;
        p.border = 0x22252D; p.divider = 0x191B21; p.frame = 0x131620; p.frameHover = 0x181B26; p.frameActive = 0x1E222E;
        p.button = 0x1A1D26; p.buttonHover = 0x22252F; p.buttonActive = 0x2A2D37; p.buttonDim = 0x14171F;
        p.scroll = 0x2A2D36; p.scrollHover = 0x363943; p.scrollActive = 0x43464F;
        p.toggleOff = 0x2A2E3A; p.toggleOffHover = 0x333845; p.badge = 0x1F222B; p.badgeLine = 0x2C2F38;
        p.hoverOverlay = 0xFFFFFF; p.hoverAlpha = 10; p.dimAlpha = 0.62f; p.shadowAlpha = 56;
        p.glassAlpha = 184; p.sidebarAlpha = 255; p.popupAlpha = 246;
        p.hairline = 0xFFFFFF; p.hairlineAlpha = 20; p.specular = 0xFFFFFF; p.specularAlpha = 18;
        p.sheenAlpha = 5; p.rimAlpha = 0;
        p.header = 0x11141D; p.warm = 0xA55C26; p.warmMid = 0x5F3A23; p.warmAlpha = 56; p.warmMidAlpha = 26;
        p.sideEdgeAlpha = 15; p.tint = 0xFFFFFF; p.navAlpha = 20;
        p.fieldAlpha = 10; p.fieldHoverAlpha = 16; p.fieldActiveAlpha = 22;
        p.ctlAlpha = 15; p.ctlHoverAlpha = 24; p.ctlActiveAlpha = 34; p.ctlEdgeAlpha = 31; p.ctlText = 0xECEFF4;
        p.pillFillAlpha = 31; p.pillEdgeAlpha = 71;
        p.text = 0xF3F5F8; p.textSoft = 0xC9CED8; p.textNav = 0xBFC5D0; p.muted = 0x9BA3B4; p.dim = 0x6E7687; p.iconLine = 0xAEB4C0;
        p.green = 0x52C99A; p.amber = 0xEAB354; p.red = 0xF07178; p.cyan = 0x67D4EA;
        p.dangerBg = 0x2A171B; p.dangerHover = 0x3A1D22; p.dangerText = 0xF07178;
        p.artBody = 0xD6D9E4; p.artBodyOff = 0x8A8FA0; p.artDark = 0x2A2E3A; p.artPad = 0x1C1F2A;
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
    PL_COL(bg) PL_COL(sidebar) PL_COL(card) PL_COL(cardHi) PL_COL(popup) PL_COL(well)
    PL_COL(border) PL_COL(divider) PL_COL(frame) PL_COL(frameHover) PL_COL(frameActive)
    PL_COL(button) PL_COL(buttonHover) PL_COL(buttonActive) PL_COL(buttonDim)
    PL_COL(scroll) PL_COL(scrollHover) PL_COL(scrollActive)
    PL_COL(toggleOff) PL_COL(toggleOffHover) PL_COL(badge) PL_COL(badgeLine) PL_COL(hoverOverlay)
    PL_INT(hoverAlpha) PL_INT(shadowAlpha) PL_INT(glassAlpha) PL_INT(sidebarAlpha) PL_INT(popupAlpha)
    PL_COL(hairline) PL_INT(hairlineAlpha) PL_COL(specular) PL_INT(specularAlpha) PL_INT(sheenAlpha) PL_INT(rimAlpha)
    PL_COL(header) PL_COL(warm) PL_COL(warmMid) PL_INT(warmAlpha) PL_INT(warmMidAlpha) PL_INT(sideEdgeAlpha) PL_COL(tint)
    PL_INT(navAlpha) PL_INT(fieldAlpha) PL_INT(fieldHoverAlpha) PL_INT(fieldActiveAlpha)
    PL_INT(ctlAlpha) PL_INT(ctlHoverAlpha) PL_INT(ctlActiveAlpha) PL_INT(ctlEdgeAlpha) PL_COL(ctlText) PL_INT(pillFillAlpha) PL_INT(pillEdgeAlpha)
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
