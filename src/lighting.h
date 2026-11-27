// Lighting on HID++ 2.0 devices (G keyboards and RGB mice):
//   0x8070 Color LED effects (older devices)  /  0x8071 RGB effects (newer devices)
//   0x8081 Per-key lighting v2                /  0x8040 Brightness control
// Plume only takes the lighting over when the user picked something; otherwise the device keeps
// its own (onboard) lighting.
#pragma once
#include "config.h"
#include "hidpp.h"

namespace lighting {

constexpr uint16_t F_BRIGHTNESS = 0x8040;
constexpr uint16_t F_COLOR_LED_EFFECTS = 0x8070;
constexpr uint16_t F_RGB_EFFECTS = 0x8071;
constexpr uint16_t F_PER_KEY_LIGHTING_V2 = 0x8081;

LightCaps read(hidpp::Device& d);

struct State {
    bool claimed = false;    // Plume has the LEDs (software control)
    bool hostSet = false;    // Plume switched onboard profiles off to get them
    bool perKeySent = false; // first per-key frame after taking control is sent twice
    std::string lastSent;    // what was applied last (skip identical writes)
};
// Applies `s` (claims the LEDs only when needed). Safe to call often.
void apply(hidpp::Device& d, const LightCaps& caps, const LightSettings& s, State& st);
// Hands the LEDs back to the device's own lighting.
void release(hidpp::Device& d, const LightCaps& caps, State& st);

// effect parameters as the device expects them (10 bytes)
std::vector<uint8_t> effectParams(int fx, const LightSetting& s);

}  // namespace lighting
