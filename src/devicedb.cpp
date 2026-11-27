#include "devicedb.h"
#include <cctype>

static const WheelInfo kWheels[] = {
    // pid    name                         family  protocol            min  max  centering LEDs
    {0xC24F, "G29",                        "g29",  WheelProto::Lg4ff,  40,  900, true,  true},
    {0xC266, "G923",                       "g29",  WheelProto::Lg4ff,  40,  900, true,  true},
    {0xC267, "G923 (PlayStation mode)",    "g29",  WheelProto::Compat, 40,  900, false, false},
    {0xC262, "G920",                       "g920", WheelProto::Hidpp,  180, 900, false, false},
    {0xC26E, "G923 (Xbox / PC)",           "g920", WheelProto::Hidpp,  180, 900, false, false},
    {0xC29B, "G27",                        "g27",  WheelProto::Lg4ff,  40,  900, true,  true},
    {0xC299, "G25",                        "g27",  WheelProto::Lg4ff,  40,  900, true,  false},
    {0xC29A, "Driving Force GT",           "dfgt", WheelProto::Lg4ff,  40,  900, true,  false},
    {0xC298, "Driving Force Pro",          "dfgt", WheelProto::None,   40,  900, true,  false},
    {0xC294, "Driving Force",              "df",   WheelProto::Lg4ff,  40,  270, true,  false},
    {0xC295, "MOMO Racing",                "momo", WheelProto::Lg4ff,  40,  270, true,  false},
    {0xCA03, "MOMO Racing",                "momo", WheelProto::Lg4ff,  40,  270, true,  false},
    {0xC272, "PRO Racing Wheel (Xbox / PC)", "pro", WheelProto::None,  90, 1080, false, false},
    {0xC268, "PRO Racing Wheel (PlayStation / PC)", "pro", WheelProto::None, 90, 1080, false, false},
};

const WheelInfo* wheelInfo(uint16_t pid) {
    for (auto& w : kWheels)
        if (w.pid == pid) return &w;
    return nullptr;
}

const WheelInfo* realWheelInCompat(uint16_t pid, uint16_t bcd) {
    if (pid != 0xC294) return nullptr;
    // same masks as the Linux driver (hid-lg4ff)
    if ((bcd & 0xFFF8) == 0x1350 || (bcd & 0xFF00) == 0x8900) return wheelInfo(0xC24F);  // G29
    if ((bcd & 0xFF00) == 0x1300) return wheelInfo(0xC29A);                               // DFGT
    if ((bcd & 0xFFF0) == 0x1230) return wheelInfo(0xC29B);                               // G27
    if ((bcd & 0xFF00) == 0x1200) return wheelInfo(0xC299);                               // G25
    return nullptr;
}

static std::string up(const std::string& s) {
    std::string r = s;
    for (auto& c : r) c = (char)toupper((unsigned char)c);
    return r;
}
static bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }

std::string mouseFamily(const std::string& name) {
    std::string n = up(name);
    if (has(n, "G502")) return "g502";
    if (has(n, "G903") || has(n, "G900")) return "g903";
    if (has(n, "G600")) return "g600";
    if (has(n, "G604") || has(n, "G602")) return "g604";
    if (has(n, "MX MASTER")) return "mxmaster";
    if (has(n, "MX ANYWHERE") || has(n, "M720") || has(n, "M590") || has(n, "M585")) return "mxanywhere";
    if (has(n, "VERTICAL") || has(n, "LIFT")) return "vertical";
    if (has(n, "MX ERGO") || has(n, "M570") || has(n, "M575")) return "trackball";
    if (has(n, "G203") || has(n, "G102") || has(n, "G103") || has(n, "G705") || has(n, "G303")) return "g203";
    if (has(n, "G703") || has(n, "G403") || has(n, "G603")) return "g703";
    if (has(n, "G305") || has(n, "G304") || has(n, "G309")) return "g305";
    if (has(n, "SUPERLIGHT") || has(n, "SUPERSTRIKE") || has(n, "PRO") || has(n, "G PRO")) return "pro";
    return "generic";
}

std::string keyboardFamily(const std::string& name) {
    std::string n = up(name);
    if (has(n, "60")) return "sixty";
    if (has(n, "MINI") || has(n, "K380") || has(n, "POP") || has(n, "K480") || has(n, "COMPACT")) return "compact";
    if (has(n, "TKL") || has(n, "PRO KEYBOARD") || has(n, "PRO GAMING KEYBOARD") || has(n, "PRO X") || has(n, "G515") ||
        has(n, "G PRO") || n == "PRO")
        return "tkl";
    if (has(n, "G910")) return "g910";
    if (has(n, "MX KEYS") || has(n, "CRAFT") || has(n, "K800") || has(n, "K850") || has(n, "MX MECH")) return "slim";
    return "full";
}
