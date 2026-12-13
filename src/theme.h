// Plume's colour themes: Dark (frosted midnight glass) and OLED (true black), plus a custom accent colour.
// Every window (main window, tray flyout, OSD popup) reads its colours from one Palette, so switching
// the theme only swaps these values; nothing is rebuilt. Colours are 0xRRGGBB.
#pragma once
#include <cstdint>
#include <string>

namespace theme {

// The numbers are kept from older versions (0 and 1 were System and Light, removed in 1.9); config.json stores
// the names, and "system" / "light" from an older config load as Dark.
enum Mode : int { Dark = 2, Oled = 3 };
constexpr uint32_t kDefaultAccent = 0x7389A9;  // steel / periwinkle blue (Frosted theme, 1.9)
constexpr uint32_t kLegacyAccent = 0x7C5CFF;   // Plume violet, the default up to 1.8.x (still offered as a preset)
constexpr int kDefaultMode = Dark;

struct Palette {
    int mode = Dark;     // Dark or Oled

    // surfaces
    uint32_t bg, sidebar, card, cardHi, popup, well;  // well = recessed area (code boxes, picture stages)
    uint32_t border, divider, frame, frameHover, frameActive;
    uint32_t button, buttonHover, buttonActive, buttonDim;
    uint32_t scroll, scrollHover, scrollActive;
    uint32_t toggleOff, toggleOffHover, badge, badgeLine;
    uint32_t hoverOverlay;  // drawn with a low alpha over a surface on hover (white)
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
    int sheenAlpha;          // vertical glass sheen: how much lighter the top of a glass surface is (fades out by mid-height)
    int rimAlpha;            // soft accent rim glow around glass surfaces (OLED: the glass edge catches the accent light)

    // Frosted chrome (1.9): a warm ambient glow behind the content (Dark only), the window header strip, the
    // sidebar edge and translucent pill controls. Alphas are 0..255; colours are drawn at that alpha over the
    // surface underneath, so controls pick up the glass and the glow behind them.
    uint32_t header;         // window header strip (seamless with the chrome)
    uint32_t warm, warmMid;  // ambient glow: centre colour, and the colour it fades through on its way out
    int warmAlpha, warmMidAlpha;  // 0 = no ambient glow (OLED)
    int sideEdgeAlpha;       // hairline between the sidebar and the content (white / black at this alpha)
    uint32_t tint;           // colour of translucent fills (white)
    int navAlpha;            // active navigation capsule
    int fieldAlpha, fieldHoverAlpha, fieldActiveAlpha;  // recessed inputs, selects, segmented tracks
    int ctlAlpha, ctlHoverAlpha, ctlActiveAlpha;        // secondary (utility) pill buttons
    int ctlEdgeAlpha;        // their 1px border
    uint32_t ctlText;        // their text
    int pillFillAlpha, pillEdgeAlpha;  // semantic status pills: fill and border, tinted with the status colour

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
    bool accentEdge;        // accent fill is too close to the card colour: outline accent buttons
};

// Build a palette. Any mode other than Oled builds Dark.
Palette build(int mode, uint32_t accent);

// Current palette, shared by every thread. set() rebuilds it and bumps generation().
void set(int mode, uint32_t accent);
Palette current();          // copy (thread-safe)
uint32_t generation();      // changes whenever current() changes
bool motionEnabled();       // Windows "Show animations" (Settings > Accessibility > Visual effects); false = reduce motion

// A palette part-way from `a` to `b` (t = 0..1): colours are mixed and alphas interpolated, so a theme switch can
// cross-fade over a few frames instead of snapping. Flags (mode, accentEdge) are taken from `b`.
Palette blend(const Palette& a, const Palette& b, float t);

// Colour a glass surface actually shows: `fill` at `alpha` (0..255) over `under`.
uint32_t over(uint32_t fill, int alpha, uint32_t under);

// helpers
double luminance(uint32_t rgb);            // WCAG relative luminance 0..1
double contrast(uint32_t a, uint32_t b);   // WCAG contrast ratio 1..21
uint32_t mix(uint32_t a, uint32_t b, float t);
uint32_t rotateHue(uint32_t rgb, float degrees);
const char* modeName(int mode);            // "dark" / "oled"
int modeFromName(const std::string& s);    // "oled" -> Oled; anything else (incl. old "light"/"system") -> Dark
std::string toHex(uint32_t rgb);           // "#RRGGBB"
bool parseHex(const std::string& s, uint32_t* rgb);  // accepts "#RGB", "#RRGGBB", with or without '#'

}  // namespace theme
