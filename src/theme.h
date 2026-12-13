// Plume's colour themes: System / Light / Dark / OLED plus a custom accent colour.
// Every window (main window, tray flyout, OSD popup) reads its colours from one Palette, so switching
// the theme only swaps these values; nothing is rebuilt. Colours are 0xRRGGBB.
#pragma once
#include <cstdint>
#include <string>

namespace theme {

enum Mode : int { System = 0, Light = 1, Dark = 2, Oled = 3 };
constexpr uint32_t kDefaultAccent = 0x7C5CFF;
constexpr int kDefaultMode = Dark;

struct Palette {
    bool light = false;  // the theme in effect is light
    int mode = Dark;     // the theme in effect (never System)

    // surfaces
    uint32_t bg, sidebar, card, cardHi, popup, well;  // well = recessed area (code boxes, picture stages)
    uint32_t border, divider, frame, frameHover, frameActive;
    uint32_t button, buttonHover, buttonActive, buttonDim;
    uint32_t scroll, scrollHover, scrollActive;
    uint32_t toggleOff, toggleOffHover, badge, badgeLine;
    uint32_t hoverOverlay;  // drawn with a low alpha over a surface on hover (white on dark, black on light)
    int hoverAlpha;
    float dimAlpha;      // modal backdrop
    int shadowAlpha;     // soft ambient shadow under glass surfaces (0 = none, e.g. OLED where it can't show)

    // Cinematic Glass: translucent surfaces over an ambient backdrop. Dear ImGui has no backdrop blur, so glass is
    // drawn as a semi-opaque fill (the "fallback" look) over soft accent glows, with a hairline border and a
    // specular highlight along the top edge. Alphas are 0..255.
    int glassAlpha;          // card / panel fill opacity (card colour drawn at this alpha over the backdrop)
    int sidebarAlpha;        // sidebar panel opacity
    int popupAlpha;          // menus, combos, tooltips, dialogs (kept high so text over busy content stays readable)
    uint32_t hairline;       // 1px glass border colour
    int hairlineAlpha;
    uint32_t specular;       // inner highlight along the top edge of glass
    int specularAlpha;
    int glowAlpha;           // ambient accent glows behind the content (0 = flat background, e.g. OLED)
    int sheenAlpha;          // vertical glass sheen: how much lighter the top of a glass surface is (fades out by mid-height)
    int rimAlpha;            // soft accent rim glow around glass surfaces (OLED: the glass edge catches the accent light)

    // text
    uint32_t text, textSoft, textNav, muted, dim, iconLine;

    // status colours, tuned to stay readable on this theme's surfaces
    uint32_t green, amber, red, cyan;
    uint32_t dangerBg, dangerHover, dangerText;

    // device drawings that are not real-device colours
    uint32_t artBody, artBodyOff, artDark, artPad;

    // accent, all derived from the one chosen colour
    uint32_t accent;        // fills: primary buttons, sliders, selected items
    uint32_t accentHover;
    uint32_t accentActive;
    uint32_t onAccent;      // text / icons drawn on top of an accent fill (black or white, by contrast)
    uint32_t accentText;    // accent used as text, icons, outlines on this theme's surfaces (contrast >= 4.5)
    uint32_t accentSubtle;  // tinted background for selected rows
    uint32_t accentBorder;  // outline of tinted / selected things
    uint32_t focus;         // keyboard focus ring
    uint32_t accent2;       // second colour of the accent glow
    bool accentEdge;        // accent fill is too close to the card colour: outline accent buttons
};

// Build a palette. `systemLight` is only used when mode == System.
Palette build(int mode, uint32_t accent, bool systemLight);

// Current palette, shared by every thread. set() and systemChanged() rebuild it and bump generation().
void set(int mode, uint32_t accent);
void systemChanged();       // Windows switched between light and dark apps
Palette current();          // copy (thread-safe)
uint32_t generation();      // changes whenever current() changes
bool systemLight();         // Windows "apps use light theme"
bool motionEnabled();       // Windows "Show animations" (Settings > Accessibility > Visual effects); false = reduce motion

// Colour a glass surface actually shows: `fill` at `alpha` (0..255) over `under`.
uint32_t over(uint32_t fill, int alpha, uint32_t under);

// helpers
double luminance(uint32_t rgb);            // WCAG relative luminance 0..1
double contrast(uint32_t a, uint32_t b);   // WCAG contrast ratio 1..21
uint32_t mix(uint32_t a, uint32_t b, float t);
uint32_t rotateHue(uint32_t rgb, float degrees);
const char* modeName(int mode);            // "system" / "light" / "dark" / "oled"
int modeFromName(const std::string& s);    // unknown -> kDefaultMode
std::string toHex(uint32_t rgb);           // "#RRGGBB"
bool parseHex(const std::string& s, uint32_t* rgb);  // accepts "#RGB", "#RRGGBB", with or without '#'

}  // namespace theme
