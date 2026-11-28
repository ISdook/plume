// Peripheral allowlist / PC-part blocklist. Pure logic: no Windows calls, tested in tests/test_periph.cpp.
#include "periph.h"
#include "devicedb.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace periph {

static unsigned bit(Kind k) { return 1u << (unsigned)k; }
static const unsigned kLogiAll = (1u << (unsigned)Kind::Mouse) | (1u << (unsigned)Kind::Keyboard) |
                                 (1u << (unsigned)Kind::Headset) | (1u << (unsigned)Kind::Mic) |
                                 (1u << (unsigned)Kind::Wheel) | (1u << (unsigned)Kind::Webcam) |
                                 (1u << (unsigned)Kind::Receiver);
static const unsigned kHyperX = (1u << (unsigned)Kind::Mouse) | (1u << (unsigned)Kind::Keyboard) |
                                (1u << (unsigned)Kind::Headset) | (1u << (unsigned)Kind::Mic);

// Which brand a device belongs to, and which kinds of device Plume supports for that brand.
// vid 0 = any vendor ID (brands whose products use other companies' USB chips); then the name must match.
struct VendorRule {
    uint16_t vid;
    Brand brand;
    const char* word;  // must appear in the USB product name (null = any)
    unsigned kinds;
};
static const VendorRule kVendors[] = {
    {0x046D, Brand::Logitech, nullptr, kLogiAll},
    {0xB58E, Brand::Logitech, nullptr, (1u << (unsigned)Kind::Mic) | (1u << (unsigned)Kind::Headset)},  // Blue (Logitech G Yeti)
    {0x9886, Brand::Logitech, nullptr, (1u << (unsigned)Kind::Headset) | (1u << (unsigned)Kind::Mic)},  // ASTRO (Logitech G)
    {0x0951, Brand::HyperX, "HYPERX", kHyperX},  // Kingston: only products named HyperX (never memory / storage)
    {0x03F0, Brand::HyperX, "HYPERX", kHyperX},  // HP: only products named HyperX (never HP printers, cameras ...)
    {0, Brand::Ajazz, "AJAZZ", 1u << (unsigned)Kind::Keyboard},
    {0, Brand::AttackShark, "ATTACK SHARK", 1u << (unsigned)Kind::Mouse},
    {0, Brand::AttackShark, "ATTACKSHARK", 1u << (unsigned)Kind::Mouse},
};

static std::mutex gKnownMx;
static std::vector<KnownId> gKnown;
void setKnownIds(std::vector<KnownId> ids) {
    std::lock_guard<std::mutex> lk(gKnownMx);
    gKnown = std::move(ids);
}

const char* kindName(Kind k) {
    switch (k) {
        case Kind::Mouse: return "Mouse";
        case Kind::Keyboard: return "Keyboard";
        case Kind::Headset: return "Headset";
        case Kind::Mic: return "Microphone";
        case Kind::Wheel: return "Racing wheel";
        case Kind::Webcam: return "Webcam";
        case Kind::Receiver: return "Receiver";
        default: return "Device";
    }
}
const char* brandName(Brand b) {
    switch (b) {
        case Brand::Logitech: return "Logitech";
        case Brand::Ajazz: return "Ajazz";
        case Brand::HyperX: return "HyperX";
        case Brand::AttackShark: return "Attack Shark";
        default: return "";
    }
}

static std::string up(std::string s) {
    for (auto& c : s) c = (char)toupper((unsigned char)c);
    return s;
}
// whole-word match ("FAN" matches "CPU FAN", not "FANTASY")
static bool word(const std::string& hay, const char* w) {
    size_t n = strlen(w);
    for (size_t p = hay.find(w); p != std::string::npos; p = hay.find(w, p + 1)) {
        bool l = p == 0 || !isalnum((unsigned char)hay[p - 1]);
        bool r = p + n >= hay.size() || !isalnum((unsigned char)hay[p + n]);
        if (l && r) return true;
    }
    return false;
}
static bool anyWord(const std::string& hay, std::initializer_list<const char*> ws) {
    for (auto w : ws)
        if (word(hay, w)) return true;
    return false;
}
static std::string names(const RawDevice& d) {
    std::string n;
    for (auto& x : d.nodes) n += up(x.busName) + " | ";
    return n;
}
static std::string enumerator(const std::string& id) { return up(id.substr(0, id.find('\\'))); }

// --- blocklist: PC parts and anything that is not a peripheral ---

// Windows setup classes of internal hardware, storage, networking and system devices
static const char* kBlockedClasses[] = {
    "DISPLAY", "PROCESSOR", "SYSTEM", "COMPUTER", "DISKDRIVE", "CDROM", "SCSIADAPTER", "HDC", "VOLUME",
    "VOLUMESNAPSHOT", "NET", "NETSERVICE", "NETTRANS", "NETCLIENT", "MEMORY", "BATTERY", "FIRMWARE",
    "MONITOR", "PRINTER", "PRINTQUEUE", "SMARTCARDREADER", "BLUETOOTH", "PORTS", "MODEM", "SENSOR",
    "BIOMETRIC", "SDHOST", "MTD", "WPD", "SECURITYDEVICES", "INFRARED", "1394", "PCMCIA", "MULTIFUNCTION",
};
// USB interface classes that never belong to a supported peripheral
static const char* kBlockedUsbClasses[] = {
    "CLASS_02",  // communications (modems, network)
    "CLASS_06",  // still image
    "CLASS_07",  // printer
    "CLASS_08",  // mass storage (flash drives, external SSD / HDD)
    "CLASS_09",  // hub
    "CLASS_0A",  // CDC data
    "CLASS_0B",  // smart card
    "CLASS_0D",  // content security
    "CLASS_0F",  // personal healthcare
    "CLASS_E0",  // wireless controller (Bluetooth / Wi-Fi radios)
};
// Product names of PC parts and their RGB / cooling controllers (whole words)
static const std::initializer_list<const char*> kBlockedWords = {
    "MEMORY", "DRAM", "DDR3", "DDR4", "DDR5", "SSD", "NVME", "HDD", "HARD DRIVE", "FLASH DRIVE", "DATATRAVELER",
    "IRONKEY", "FURY", "MASS STORAGE", "STORAGE", "DISK", "GPU", "GRAPHICS", "GEFORCE", "RADEON", "MOTHERBOARD",
    "AURA", "MYSTIC LIGHT", "RGB FUSION", "POLYCHROME", "LED CONTROLLER", "RGB CONTROLLER", "LIGHTING NODE",
    "AIO", "PUMP", "FAN", "FANS", "COOLER", "COOLING", "PSU", "POWER SUPPLY", "ETHERNET", "WI-FI", "WIFI", "WLAN",
    "LAN", "BLUETOOTH", "CARD READER", "HUB", "CHIPSET", "CPU", "PROCESSOR", "SOUND CARD",
};

bool isBlocked(const RawDevice& d) {
    if (!d.vid || !d.pid || d.nodes.empty()) return true;
    for (auto& n : d.nodes) {
        std::string e = enumerator(n.instanceId);
        if (e != "USB" && e != "HID") return true;  // PCI, ACPI, HDAUDIO, SCSI, NVME, SWD, BTH ... (internal or not USB)
        std::string cls = up(n.setupClass);
        for (auto c : kBlockedClasses)
            if (cls == c) return true;
        std::string ci = up(n.compatIds);
        for (auto c : kBlockedUsbClasses)
            if (ci.find(std::string("USB\\") + c) != std::string::npos) return true;
    }
    return anyWord(names(d), kBlockedWords);
}

// --- allowlist: what the device is ---

struct Funcs {
    bool mouse = false, keyboard = false, game = false, sim = false, telephony = false, audio = false, video = false;
};
static Funcs funcs(const RawDevice& d) {
    Funcs f;
    for (auto& n : d.nodes) {
        std::string ci = up(n.compatIds), cls = up(n.setupClass);
        if (cls == "MOUSE" || ci.find("HID_DEVICE_SYSTEM_MOUSE") != std::string::npos ||
            ci.find("UP:0001_U:0002") != std::string::npos || ci.find("CLASS_03&SUBCLASS_01&PROT_02") != std::string::npos)
            f.mouse = true;
        if (cls == "KEYBOARD" || ci.find("HID_DEVICE_SYSTEM_KEYBOARD") != std::string::npos ||
            ci.find("UP:0001_U:0006") != std::string::npos || ci.find("UP:0001_U:0007") != std::string::npos ||
            ci.find("CLASS_03&SUBCLASS_01&PROT_01") != std::string::npos)
            f.keyboard = true;
        if (ci.find("HID_DEVICE_SYSTEM_GAME") != std::string::npos || ci.find("UP:0001_U:0004") != std::string::npos ||
            ci.find("UP:0001_U:0005") != std::string::npos)
            f.game = true;
        if (ci.find("UP:0002_") != std::string::npos) f.sim = true;        // simulation controls (wheels, pedals)
        if (ci.find("UP:000B_") != std::string::npos) f.telephony = true;  // headset mute / hook buttons
        if (ci.find("USB\\CLASS_01") != std::string::npos || cls == "MEDIA") f.audio = true;
        if (ci.find("USB\\CLASS_0E") != std::string::npos || cls == "CAMERA") f.video = true;
    }
    return f;
}

static bool isLogiReceiver(uint16_t pid) {
    static const uint16_t r[] = {0xC539, 0xC53A, 0xC53D, 0xC53F, 0xC541, 0xC545, 0xC547, 0xC54D,
                                 0xC548, 0xC52B, 0xC532, 0xC534, 0xC52F, 0xC531};
    return std::find(std::begin(r), std::end(r), pid) != std::end(r);
}

static Kind guessKind(const RawDevice& d, Brand b, unsigned allowed, const std::string& n) {
    auto ok = [&](Kind k) { return (allowed & bit(k)) != 0; };
    Funcs f = funcs(d);
    if (f.video && ok(Kind::Webcam)) return Kind::Webcam;  // webcams also have a mic: video wins
    if (f.audio) {
        if (anyWord(n, {"HEADSET", "HEADPHONES", "CLOUD", "ASTRO"}) && ok(Kind::Headset)) return Kind::Headset;
        if (anyWord(n, {"MIC", "MICROPHONE", "QUADCAST", "SOLOCAST", "DUOCAST", "PROCAST", "YETI", "SNOWBALL"}) &&
            ok(Kind::Mic))
            return Kind::Mic;
        if (ok(Kind::Headset)) return Kind::Headset;
        if (ok(Kind::Mic)) return Kind::Mic;
    }
    if (b == Brand::Logitech && ok(Kind::Receiver) && (isLogiReceiver(d.pid) || word(n, "RECEIVER")))
        return Kind::Receiver;
    if ((f.game || f.sim) && ok(Kind::Wheel)) {
        bool wheel = f.sim || wheelInfo(d.pid) || d.pid == 0xC261 || d.pid == 0xC26D ||  // G920 / G923 in Xbox mode
                     anyWord(n, {"WHEEL", "RACING", "DRIVING FORCE"});
        if (wheel) return Kind::Wheel;  // gamepads and joysticks are not supported: fall through
    }
    bool m = f.mouse && ok(Kind::Mouse), k = f.keyboard && ok(Kind::Keyboard);
    if (m && k) {
        if (anyWord(n, {"KEYBOARD", "KEYS", "ALLOY", "ORIGINS", "TKL"})) return Kind::Keyboard;
        return Kind::Mouse;  // gaming mice add a keyboard collection for macros
    }
    if (m) return Kind::Mouse;
    if (k) return Kind::Keyboard;
    return Kind::None;
}

static std::string displayName(const RawDevice& d, Brand b, Kind k) {
    std::string best;
    for (auto& n : d.nodes)  // prefer the name of the USB device itself over its interfaces
        if (!n.busName.empty() && (best.empty() || up(n.instanceId).find("&MI_") == std::string::npos)) {
            best = n.busName;
            if (up(n.instanceId).find("&MI_") == std::string::npos && enumerator(n.instanceId) == "USB") break;
        }
    std::string brand = brandName(b);
    if (best.empty()) {
        char pid[8];
        snprintf(pid, sizeof pid, "%04X", d.pid);
        return brand + " " + kindName(k) + " " + pid;
    }
    std::string ub = up(brand), un = up(best);
    if (un.find(ub) == std::string::npos && !(b == Brand::AttackShark && un.find("ATTACKSHARK") != std::string::npos))
        best = brand + " " + best;
    return best;
}

Detected classify(const RawDevice& d) {
    Detected r;
    r.vid = d.vid;
    r.pid = d.pid;
    r.key = d.key;
    if (isBlocked(d)) return r;
    std::string n = names(d);

    KnownId known{};
    bool isKnown = false;
    {
        std::lock_guard<std::mutex> lk(gKnownMx);
        for (auto& k : gKnown)
            if (k.vid == d.vid && k.pid == d.pid) {
                known = k;
                isKnown = true;
                break;
            }
    }
    const VendorRule* rule = nullptr;
    for (auto& v : kVendors) {
        if (isKnown && v.brand != known.brand) continue;
        if (v.vid && v.vid != d.vid) continue;
        if (!isKnown && v.word && !word(n, v.word)) continue;  // brand by name: the name must say it
        rule = &v;
        break;
    }
    if (!rule) return r;
    unsigned allowed = rule->kinds;
    Kind k = isKnown ? known.kind : guessKind(d, rule->brand, allowed, n);
    if (k == Kind::None || !(allowed & bit(k))) return r;  // the registry can't add an unsupported kind either
    r.brand = rule->brand;
    r.kind = k;
    r.known = isKnown;
    r.name = isKnown && !known.name.empty() ? known.name : displayName(d, rule->brand, k);
    return r;
}

std::vector<Detected> classifyAll(const std::vector<RawDevice>& devs) {
    std::vector<Detected> out;
    for (auto& d : devs) {
        Detected x = classify(d);
        if (x.kind != Kind::None) out.push_back(std::move(x));
    }
    return out;
}

}  // namespace periph
