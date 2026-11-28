// Peripheral watcher: finds supported USB peripherals by VID / PID and ignores everything else.
// Only HID mice, keyboards and racing wheels, and USB headsets, microphones and webcams pass, and only
// for the brands Plume supports. PC parts (CPU, GPU, motherboard, RAM, storage, PSU, coolers, fans,
// network / sound cards, RGB controllers) never pass, whoever makes them.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace periph {

enum class Kind : uint8_t { None, Mouse, Keyboard, Headset, Mic, Wheel, Webcam, Receiver };
enum class Brand : uint8_t { None, Logitech, Ajazz, HyperX, AttackShark };
const char* kindName(Kind k);
const char* brandName(Brand b);

// One Windows device node of a USB device (the device itself, one of its interfaces, or a HID collection).
// Filled by the scanner, or by hand in tests.
struct Node {
    std::string instanceId;  // "USB\VID_046D&PID_C547&MI_02\..." / "HID\VID_046D&PID_C547&MI_02&COL01\..."
    std::string setupClass;  // Windows setup class: "HIDClass", "Mouse", "Keyboard", "MEDIA", "Camera", "DiskDrive" ...
    std::string compatIds;   // compatible IDs joined with ';' ("USB\Class_03&SubClass_01&Prot_02;HID_DEVICE_UP:0001_U:0002")
    std::string busName;     // name the device reports over USB (product string), may be empty
};
// One physical device: every node that shares its VID / PID and USB parent.
struct RawDevice {
    uint16_t vid = 0, pid = 0;
    std::string key;  // "vid_046d&pid_c547" + parent, stable while plugged in
    std::vector<Node> nodes;
};

// A model Plume knows by VID / PID. Phase 2 fills these from the JSON registry.
struct KnownId {
    uint16_t vid, pid;
    Brand brand;
    Kind kind;
    std::string name;
};
void setKnownIds(std::vector<KnownId> ids);

struct Detected {
    Brand brand = Brand::None;
    Kind kind = Kind::None;  // None: not supported, ignored
    uint16_t vid = 0, pid = 0;
    std::string name;  // known model name, else the USB product string, else "Logitech device C547"
    std::string key;
    bool known = false;  // matched a KnownId
};

// Pure logic (no Windows calls).
bool isBlocked(const RawDevice& d);   // PC part / not a peripheral: never shown, never touched
Detected classify(const RawDevice& d);  // kind None if blocked or outside the allowlist
std::vector<Detected> classifyAll(const std::vector<RawDevice>& devs);  // supported devices only

// Scanner (Windows): own thread, reads device nodes only (no handles opened, nothing sent to devices).
void start();
void stop();
void rescan();  // async; call on WM_DEVICECHANGE
std::vector<Detected> snapshot(unsigned* generation = nullptr);  // generation changes when the list changes

}  // namespace periph
