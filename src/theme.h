// Plume's colour themes: Dark (neutral charcoal glass) and OLED (true black with dark glass), plus one accent colour.
// Every window (main window, tray flyout, OSD popup) reads its colours from one Palette, so switching
// the theme only swaps these values; nothing is rebuilt. Colours are 0xRRGGBB.
#pragma once
#include <cstdint>
#include <string>

namespace theme {

// The numbers are kept from older versions (0 and 1 were System and Light, removed in 1.9); config.json stores
// the names, and "system" / "light" from an older config load as Dark.
enum Mode : int { Dark = 2, Oled = 3 };
constexpr uint32_t kDefaultAccent = 0x7389A9;  // steel blue
constexpr uint32_t kLegacyAccent = 0x7C5CFF;   // Plume violet, the default up to 1.8.x (still offered as a preset)
constexpr int kDefaultMode = Dark;

// How glass surfaces are drawn (Settings > Appearance > Glass). Liquid: the GPU Liquid Glass pass (refraction, blur,
// specular rims); Frosted: layered translucent fills (no GPU pass); Solid: opaque surfaces with crisp edges, also
// used whenever Windows' "Transparency effects" are off.
enum Glass : int { Liquid = 0, Frosted = 1, Solid = 2 };
constexpr int kDefaultGlass = Liquid;
// Glow: strength of the coloured light behind Liquid Glass, in percent of the designed strength (0 = off).
// Kept separately for Dark and OLED; both start at 0 (no light), and each theme keeps its own once set.
// OLED is kept OLED-friendly: its canvas stays #000000 and the light is only a thin, faint halo at the panels'
// edges (no wide lit areas), with a lower range.
constexpr int kGlowMax = 140, kGlowMaxOled = 100;
constexpr int kDefaultGlowDark = 0, kDefaultGlowOled = 25;  // Dark: off until turned up; OLED: a thin light at the edges
inline int glowMax(int mode) { return mode == Oled ? kGlowMaxOled : kGlowMax; }
// Glass strength: the whole Liquid Glass effect (blur, bending, colour boost, bevels and rims) in percent of the
// designed strength, per theme. 0 leaves plain smoked panels with a hairline; the smoke itself never changes, so
// text contrast doesn't depend on it.
constexpr int kStrengthMax = 150, kStrengthMaxOled = 120;  // OLED: no bright static rims at the top of the range
constexpr int kDefaultStrength = 100, kDefaultStrengthOled = 20;  // 100 = the designed look (Dark)
inline int strengthMax(int mode) { return mode == Oled ? kStrengthMaxOled : kStrengthMax; }
inline int strengthDefault(int mode) { return mode == Oled ? kDefaultStrengthOled : kDefaultStrength; }

struct Palette {
    int mode = Dark;     // Dark or Oled
    int glass = Liquid;  // Glass style in effect (Solid when Windows' transparency effects are off)

    // Layers, back to front: canvas (bg, shaded from bgTop at the top of the window), recessed wells and elevated
    // cards, then frosted glass (navigation, popups, dialogs, floating bars).
    uint32_t bg, bgTop, sidebar, card, cardHi, popup, well;  // well = recessed area (code boxes, picture stages)
    uint32_t border, divider, frame, frameHover, frameActive;
    uint32_t button, buttonHover, buttonActive, buttonDim;
    uint32_t scroll, scrollHover, scrollActive;
    uint32_t toggleOff, toggleOffHover, badge, badgeLine;
    uint32_t hoverOverlay;  // drawn with a low alpha over a surface on hover (white)
    int hoverAlpha;
    float dimAlpha;      // modal backdrop
    int shadowAlpha;     // soft diffused shadow under raised glass (0 = none, e.g. OLED where it can't show)

    // Glass. Dear ImGui has no backdrop blur, so glass is a translucent fill over the canvas with a 1px white hairline,
    // a white specular line along the inside of the top edge and a faint sheen fading out by mid-height. Alphas 0..255.
    int glassAlpha;          // card / panel fill opacity
    int sidebarAlpha;        // navigation panel opacity
    int popupAlpha;          // menus, combos, tooltips, dialogs (kept high so text over busy content stays readable)
    uint32_t hairline;       // 1px glass border colour
    int hairlineAlpha;       // on cards and panels (0.08..0.11)
    int popupHairlineAlpha;  // on floating glass: popups, dialogs, tooltips (0.12..0.14)
    uint32_t specular;       // inner highlight along the top edge of glass
    int specularAlpha;
    int sheenAlpha;          // vertical sheen: how much lighter the top of a glass surface is
    int bounceAlpha;         // softer white rim along the inside of the bottom edge (glass thickness)

    // Liquid Glass material (the GPU pass, liquidglass.h). Opacities 0..1.
    uint32_t lgTint;         // smoked crystal fill of panels and cards
    float lgTintA;
    uint32_t lgPopupTint;    // menus, dialogs, tooltips: a denser smoke so text over busy content stays readable
    float lgPopupTintA;
    uint32_t lgPillTint;     // clear controls on top of glass (sliding pills, droplets, glass buttons)
    float lgPillTintA;
    float lgSpecTop, lgSpecBottom, lgRim;   // top-left specular bevel, bottom bounce rim, Fresnel rim
    float lgAccentRim;       // accent-tinted edge reflection
    float lgBlur, lgSaturate, lgRefract, lgBezel;  // backdrop blur (px), colour boost, rim refraction (px), rim width (px)
    float lgStrength;        // Glass strength in effect, 0..1.5 (already applied to the lg* numbers above)
    int ambientAlpha;        // static accent-tinted glow on the canvas behind the floating glass (0..255 at its centre)
    uint32_t ambient;        // its colour: the accent's hue, made vivid so the light reads as colour, not grey

    uint32_t header;         // window header strip (seamless with the chrome)
    int sideEdgeAlpha;       // hairline between the sidebar and the content (white at this alpha)
    uint32_t tint;           // colour of translucent fills (white)
    int navAlpha;            // selected navigation row
    int fieldAlpha, fieldHoverAlpha, fieldActiveAlpha;  // recessed inputs, selects, segmented tracks
    int ctlAlpha, ctlHoverAlpha, ctlActiveAlpha;        // secondary (glass) buttons
    int ctlEdgeAlpha;        // their 1px border
    uint32_t ctlText;        // their text
    int statusEdgeAlpha;     // hairline tinted with a status colour (danger zone, destructive buttons)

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

// Build a palette. Any mode other than Oled builds Dark. `glass` is the style in effect (see effectiveGlass()).
// glow -1: the mode's default; strength in % (kDefaultStrength = the designed look)
Palette build(int mode, uint32_t accent, int glass = kDefaultGlass, int glow = -1, int strength = kDefaultStrength);

// Current palette, shared by every thread. set() rebuilds it and bumps generation(). The two-argument form keeps
// the glass style; the style passed in is the user's choice, and the palette gets effectiveGlass() of it.
void set(int mode, uint32_t accent);
void set(int mode, uint32_t accent, int glass);
int glassChoice();          // the style the user chose (before Windows' transparency setting is applied)
void setGlow(int dark, int oled);  // glow strength per mode (0..kGlowMax %); rebuilds the palette if it changed
void setStrength(int dark, int oled);  // Glass strength per mode (0..kStrengthMax %); rebuilds if it changed
// The style to draw: Solid when Windows' "Transparency effects" are off, else the choice.
int effectiveGlass(int choice, bool transparencyOn);
bool transparencyEnabled(); // Windows "Transparency effects" (Settings > Personalization > Colors); true off Windows
void refreshSystem();       // re-reads transparencyEnabled() and rebuilds the palette if it changed
const char* glassName(int glass);            // "liquid" / "frosted" / "solid"
int glassFromName(const std::string& s);     // anything unknown -> Liquid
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
uint32_t vivid(uint32_t rgb);              // same hue, strong saturation and brightness (greys stay grey)
const char* modeName(int mode);            // "dark" / "oled"
int modeFromName(const std::string& s);    // "oled" -> Oled; anything else (incl. old "light"/"system") -> Dark
std::string toHex(uint32_t rgb);           // "#RRGGBB"
bool parseHex(const std::string& s, uint32_t* rgb);  // accepts "#RGB", "#RRGGBB", with or without '#'

}  // namespace theme
