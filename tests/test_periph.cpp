// Peripheral allowlist / PC-part blocklist tests. Pure logic, builds anywhere:
//   g++ -std=c++17 tests/test_periph.cpp src/periph_rules.cpp src/devicedb.cpp -o test_periph && ./test_periph
#include "../src/periph.h"
#include <cstdio>
using namespace periph;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } else printf("ok   %s\n", #c); } while (0)

static Node usb(const char* id, const char* cls, const char* compat, const char* name = "") { return {id, cls, compat, name}; }
static Node hid(const char* id, const char* cls, uint16_t page, uint16_t usage) {
    char c[64];
    snprintf(c, sizeof c, "HID_DEVICE_UP:%04X_U:%04X;HID_DEVICE", page, usage);
    return {id, cls, c, ""};
}
static RawDevice dev(uint16_t vid, uint16_t pid, std::vector<Node> n) {
    RawDevice d;
    d.vid = vid, d.pid = pid, d.nodes = std::move(n);
    char k[32];
    snprintf(k, sizeof k, "vid_%04x&pid_%04x", vid, pid);
    d.key = k;
    return d;
}
static RawDevice hidDev(uint16_t vid, uint16_t pid, const char* name, bool mouse, bool kbd) {
    std::vector<Node> n = {usb("USB\\VID_X&PID_Y\\1", "USB", "USB\\COMPOSITE", name)};
    if (mouse) n.push_back(hid("HID\\VID_X&PID_Y&MI_00\\1", "Mouse", 1, 2));
    if (kbd) n.push_back(hid("HID\\VID_X&PID_Y&MI_01\\1", "Keyboard", 1, 6));
    n.push_back(hid("HID\\VID_X&PID_Y&MI_02\\1", "HIDClass", 0xFF00, 1));
    return dev(vid, pid, n);
}
static RawDevice audioDev(uint16_t vid, uint16_t pid, const char* name, bool telephony = false) {
    std::vector<Node> n = {usb("USB\\VID_X&PID_Y\\1", "USB", "USB\\COMPOSITE", name),
                           usb("USB\\VID_X&PID_Y&MI_00\\1", "MEDIA", "USB\\Class_01&SubClass_01&Prot_00;USB\\Class_01")};
    if (telephony) n.push_back(hid("HID\\VID_X&PID_Y&MI_03\\1", "HIDClass", 0x0B, 5));
    return dev(vid, pid, n);
}
static Kind kind(const RawDevice& d) { return classify(d).kind; }

int main() {
    // ---- Logitech
    auto rx = hidDev(0x046D, 0xC547, "USB Receiver", true, true);
    CHECK(kind(rx) == Kind::Receiver);
    CHECK(classify(rx).name == "Logitech USB Receiver");
    CHECK(kind(hidDev(0x046D, 0xC08B, "G502 HERO Gaming Mouse", true, true)) == Kind::Mouse);
    CHECK(kind(hidDev(0x046D, 0xC33E, "G915 Mechanical Gaming Keyboard", true, true)) == Kind::Keyboard);
    CHECK(kind(hidDev(0x046D, 0xC339, "PRO X TKL", false, true)) == Kind::Keyboard);
    auto cam = dev(0x046D, 0x082D, {usb("USB\\VID_046D&PID_082D\\1", "USB", "USB\\COMPOSITE", "HD Pro Webcam C920"),
                                    usb("USB\\VID_046D&PID_082D&MI_00\\1", "Camera", "USB\\Class_0E&SubClass_03"),
                                    usb("USB\\VID_046D&PID_082D&MI_02\\1", "MEDIA", "USB\\Class_01&SubClass_01")});
    CHECK(kind(cam) == Kind::Webcam);
    CHECK(classify(cam).name == "Logitech HD Pro Webcam C920");
    CHECK(kind(audioDev(0x046D, 0x0AB5, "G733 Gaming Headset", true)) == Kind::Headset);
    CHECK(kind(audioDev(0xB58E, 0x9E84, "Yeti Stereo Microphone")) == Kind::Mic);                    // Blue
    CHECK(kind(audioDev(0x9886, 0x002C, "ASTRO A50")) == Kind::Headset);                             // ASTRO
    auto g29 = dev(0x046D, 0xC24F, {usb("USB\\VID_046D&PID_C24F\\1", "HIDClass", "USB\\Class_03", "G29 Driving Force Racing Wheel"),
                                    hid("HID\\VID_046D&PID_C24F\\1", "HIDClass", 1, 4)});
    CHECK(kind(g29) == Kind::Wheel);
    auto g920x = dev(0x046D, 0xC261, {usb("USB\\VID_046D&PID_C261\\1", "XnaComposite", "USB\\Class_FF", ""),
                                      hid("HID\\VID_046D&PID_C261&IG_00\\1", "HIDClass", 1, 5)});
    CHECK(kind(g920x) == Kind::Wheel);
    auto pad = dev(0x046D, 0xC21D, {usb("USB\\VID_046D&PID_C21D\\1", "HIDClass", "USB\\Class_03", "Gamepad F310"),
                                    hid("HID\\VID_046D&PID_C21D\\1", "HIDClass", 1, 5)});
    CHECK(kind(pad) == Kind::None);  // gamepads are not in scope
    // ---- HyperX (Kingston and HP vendor IDs)
    CHECK(kind(audioDev(0x0951, 0x16DF, "HyperX QuadCast")) == Kind::Mic);
    CHECK(kind(audioDev(0x03F0, 0x0F8B, "HyperX QuadCast S")) == Kind::Mic);
    CHECK(kind(audioDev(0x0951, 0x16A4, "HyperX Cloud II")) == Kind::Headset);
    CHECK(kind(audioDev(0x03F0, 0x0696, "HyperX Cloud II Wireless", true)) == Kind::Headset);
    CHECK(kind(hidDev(0x03F0, 0x0591, "HyperX Alloy Origins", true, true)) == Kind::Keyboard);
    CHECK(kind(hidDev(0x0951, 0x16E1, "HyperX Pulsefire Haste", true, true)) == Kind::Mouse);
    CHECK(kind(hidDev(0x03F0, 0x0024, "HP USB Keyboard", false, true)) == Kind::None);   // HP, not HyperX
    auto hpcam = dev(0x03F0, 0x0A4E, {usb("USB\\VID_03F0&PID_0A4E\\1", "Camera", "USB\\Class_0E", "HP HD Camera")});
    CHECK(kind(hpcam) == Kind::None);
    // ---- Ajazz / Attack Shark (other companies' USB chips: by name, or by registry ID)
    CHECK(kind(hidDev(0x0C45, 0x8009, "AJAZZ AK820 Pro", true, true)) == Kind::Keyboard);
    CHECK(classify(hidDev(0x0C45, 0x8009, "AJAZZ AK820 Pro", true, true)).brand == Brand::Ajazz);
    CHECK(kind(hidDev(0x0C45, 0x8009, "USB Keyboard", true, true)) == Kind::None);  // unknown keyboard on that chip
    CHECK(kind(hidDev(0x1D57, 0xFA60, "ATTACK SHARK X3", true, true)) == Kind::Mouse);
    CHECK(kind(hidDev(0x1D57, 0xFA60, "Attack Shark R1 Keyboard", false, true)) == Kind::None);  // only mice for this brand
    setKnownIds({{0x0C45, 0x8009, Brand::Ajazz, Kind::Keyboard, "Ajazz AK820 Pro"},
                 {0x1D57, 0xFA61, Brand::AttackShark, Kind::Keyboard, "not allowed"},
                 {0x0951, 0x1666, Brand::HyperX, Kind::Mic, "fake"}});
    auto ak = classify(hidDev(0x0C45, 0x8009, "USB Keyboard", true, true));
    CHECK(ak.kind == Kind::Keyboard && ak.known && ak.name == "Ajazz AK820 Pro");
    CHECK(kind(hidDev(0x1D57, 0xFA61, "Gaming Mouse", true, false)) == Kind::None);  // registry can't add a kind
    // ---- PC parts and non-peripherals: never pass, whoever makes them
    auto stick = dev(0x0951, 0x1666, {usb("USB\\VID_0951&PID_1666\\1", "USB", "USB\\Class_08&SubClass_06&Prot_50", "DataTraveler 3.0")});
    CHECK(isBlocked(stick) && kind(stick) == Kind::None);  // even with a registry entry
    auto hxssd = dev(0x0951, 0x1700, {usb("USB\\VID_0951&PID_1700\\1", "DiskDrive", "USB\\Class_08", "HyperX Savage EXO")});
    CHECK(isBlocked(hxssd));
    auto ram = dev(0x0951, 0x1, {usb("PCI\\VEN_8086&DEV_A323\\3", "System", "", "HyperX FURY RGB")});
    CHECK(isBlocked(ram));
    CHECK(isBlocked(hidDev(0x0951, 0x2, "HyperX FURY RGB Memory", false, false)));
    auto snd = dev(0x046D, 0x3, {usb("HDAUDIO\\FUNC_01&VEN_10EC\\1", "MEDIA", "", "Realtek Audio")});
    CHECK(isBlocked(snd));
    auto pcisnd = dev(0x1102, 0x4, {usb("PCI\\VEN_1102&DEV_0012\\1", "MEDIA", "", "Sound Blaster Z")});
    CHECK(isBlocked(pcisnd));
    CHECK(isBlocked(hidDev(0x0C45, 0x5, "AJAZZ AIO Cooler", false, true)));
    CHECK(isBlocked(hidDev(0x046D, 0x6, "AURA LED Controller", false, false)));
    CHECK(isBlocked(hidDev(0x1D57, 0x7, "ATTACK SHARK RGB Fan Hub", true, false)));
    auto hub = dev(0x046D, 0x8, {usb("USB\\VID_046D&PID_0008\\1", "USB", "USB\\Class_09", "USB Hub")});
    CHECK(isBlocked(hub));
    auto bt = dev(0x8087, 0x0026, {usb("USB\\VID_8087&PID_0026\\1", "Bluetooth", "USB\\Class_E0&SubClass_01", "Intel Wireless Bluetooth")});
    CHECK(isBlocked(bt));
    auto nic = dev(0x0BDA, 0x8153, {usb("USB\\VID_0BDA&PID_8153\\1", "Net", "USB\\Class_FF", "USB 10/100/1000 LAN")});
    CHECK(isBlocked(nic));
    auto nzxt = dev(0x1E71, 0x2007, {usb("USB\\VID_1E71&PID_2007\\1", "HIDClass", "USB\\Class_03", "Kraken X")});
    CHECK(kind(nzxt) == Kind::None);  // not a supported brand
    auto mixed = hidDev(0x046D, 0xC52B, "USB Receiver", true, true);
    mixed.nodes.push_back(usb("USB\\VID_046D&PID_C52B&MI_03\\1", "USB", "USB\\Class_08", ""));
    CHECK(isBlocked(mixed));  // any storage function blocks the whole device
    // classifyAll keeps only supported devices
    auto all = classifyAll({rx, stick, pad, cam, ram});
    CHECK(all.size() == 2);

    printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
    return fails ? 1 : 0;
}
