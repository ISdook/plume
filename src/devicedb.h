// What Plume knows about Logitech devices that the devices can't tell it themselves:
// which picture to draw, and how racing wheels are driven.
#pragma once
#include <cstdint>
#include <string>

enum class DevKind : uint8_t { Mouse = 0, Keyboard = 1, Wheel = 2 };

// Racing wheels (USB game controllers, PID on Logitech's vendor ID 046D)
enum class WheelProto : uint8_t {
    None,    // shown and tested, settings not supported
    Lg4ff,   // classic Logitech wheel commands (G25, G27, DFGT, G29, G923 PlayStation / PC)
    Hidpp,   // HID++ force feedback feature 0x8123 (G920, G923 Xbox / PC)
    Compat,  // a wheel in compatibility mode: switch it to its full mode first
};
struct WheelInfo {
    uint16_t pid;
    const char* name;
    const char* family;  // picture
    WheelProto proto;
    int minRange, maxRange;
    bool autocenter, leds;
};
const WheelInfo* wheelInfo(uint16_t pid);
// A G29 / G27 / DFGT / G25 that started in "Driving Force" compatibility mode (PID c294) tells
// what it really is through its USB release number. Returns the real wheel, or null.
const WheelInfo* realWheelInCompat(uint16_t pid, uint16_t bcdDevice);

// Picture family from a mouse / keyboard name, e.g. "G502 X PLUS" -> "g502"
std::string mouseFamily(const std::string& name);
std::string keyboardFamily(const std::string& name);
