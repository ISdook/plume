// Peripheral watcher, Windows side: lists USB and HID device nodes (SetupAPI only: no device is opened and
// nothing is sent to any device), groups them per physical device and runs them through periph_rules.cpp.
#include "periph.h"
#include "log.h"
#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <devpropdef.h>
#include <algorithm>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

namespace periph {

// DEVPKEY_Device_BusReportedDeviceDesc: the product name the device itself reports over USB
static const DEVPROPKEY kBusDesc = {{0x540b947e, 0x8b40, 0x45bc, {0xa8, 0xa2, 0x6a, 0x0b, 0x89, 0x4c, 0xbd, 0xa2}}, 4};

static std::string utf8(const wchar_t* w) {
    if (!w || !*w) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}
static std::string upper(std::string s) {
    for (auto& c : s) c = (char)toupper((unsigned char)c);
    return s;
}
static uint16_t hexAfter(const std::string& u, const char* tag) {
    size_t p = u.find(tag);
    if (p == std::string::npos) return 0;
    return (uint16_t)strtoul(u.substr(p + strlen(tag), 4).c_str(), nullptr, 16);
}
// top USB device of a node: walk up past HID collections and USB interfaces ("&MI_")
static std::string topUsb(DEVINST inst, std::string id) {
    for (int i = 0; i < 4; ++i) {
        std::string u = upper(id);
        bool done = u.rfind("USB\\", 0) == 0 && u.find("&MI_") == std::string::npos;
        if (done) break;
        DEVINST parent;
        if (CM_Get_Parent(&parent, inst, 0) != CR_SUCCESS) break;
        wchar_t buf[MAX_DEVICE_ID_LEN];
        if (CM_Get_Device_IDW(parent, buf, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) break;
        std::string pid = upper(utf8(buf));
        if (pid.rfind("USB\\", 0) != 0) break;  // a hub / root port: keep what we have
        inst = parent;
        id = pid;
    }
    for (auto& c : id) c = (char)tolower((unsigned char)c);
    return id;
}

static void collect(const wchar_t* enumerator, std::map<std::string, RawDevice>& out) {
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, enumerator, nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) {
        plog::error("periph: SetupDiGetClassDevs(%ls) failed, error %lu", enumerator, GetLastError());
        return;
    }
    SP_DEVINFO_DATA dd{sizeof(dd)};
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &dd); ++i) {
        wchar_t id[MAX_DEVICE_ID_LEN];
        if (!SetupDiGetDeviceInstanceIdW(set, &dd, id, MAX_DEVICE_ID_LEN, nullptr)) continue;
        Node n;
        n.instanceId = utf8(id);
        std::string u = upper(n.instanceId);
        uint16_t vid = hexAfter(u, "VID_"), pid = hexAfter(u, "PID_");
        if (!vid || !pid) continue;  // not a USB VID / PID device (Bluetooth, virtual ...)
        wchar_t buf[2048];
        DWORD type = 0;
        if (SetupDiGetDeviceRegistryPropertyW(set, &dd, SPDRP_CLASS, &type, (BYTE*)buf, sizeof buf - 4, nullptr))
            n.setupClass = utf8(buf);
        DWORD got = 0;
        if (SetupDiGetDeviceRegistryPropertyW(set, &dd, SPDRP_COMPATIBLEIDS, &type, (BYTE*)buf, sizeof buf - 4, &got)) {
            buf[got / sizeof(wchar_t)] = 0;
            buf[got / sizeof(wchar_t) + 1] = 0;
            for (const wchar_t* s = buf; *s; s += wcslen(s) + 1) n.compatIds += utf8(s) + ";";
        }
        DEVPROPTYPE pt;
        if (SetupDiGetDevicePropertyW(set, &dd, &kBusDesc, &pt, (BYTE*)buf, sizeof buf - 4, nullptr, 0) &&
            pt == DEVPROP_TYPE_STRING)
            n.busName = utf8(buf);
        std::string key = topUsb(dd.DevInst, n.instanceId);
        RawDevice& d = out[key];
        d.key = key;
        d.vid = vid;
        d.pid = pid;
        d.nodes.push_back(std::move(n));
    }
    DWORD e = GetLastError();
    if (e != ERROR_NO_MORE_ITEMS && e != ERROR_SUCCESS) plog::warn("periph: enumerating %ls stopped, error %lu", enumerator, e);
    SetupDiDestroyDeviceInfoList(set);
}

static std::vector<RawDevice> scan() {
    std::map<std::string, RawDevice> m;
    collect(L"USB", m);
    collect(L"HID", m);
    std::vector<RawDevice> v;
    for (auto& kv : m) v.push_back(std::move(kv.second));
    return v;
}

// ---------------------------------------------------------------- worker
static std::mutex g_mx;
static std::condition_variable g_cv;
static bool g_want = false, g_quit = false;
static std::vector<Detected> g_list;
static unsigned g_gen = 0;
static std::thread g_th;

static bool same(const std::vector<Detected>& a, const std::vector<Detected>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].key != b[i].key || a[i].kind != b[i].kind || a[i].name != b[i].name) return false;
    return true;
}

static void run() {
    for (;;) {
        {
            std::unique_lock<std::mutex> lk(g_mx);
            g_cv.wait(lk, [] { return g_want || g_quit; });
            if (g_quit) return;
            g_want = false;
        }
        std::vector<Detected> found;
        try {
            found = classifyAll(scan());
        } catch (const std::exception& e) {
            plog::error("periph: scan failed: %s", e.what());
            continue;
        }
        std::sort(found.begin(), found.end(), [](const Detected& a, const Detected& b) { return a.key < b.key; });
        std::lock_guard<std::mutex> lk(g_mx);
        if (same(found, g_list)) continue;
        for (auto& d : found)
            if (std::none_of(g_list.begin(), g_list.end(), [&](const Detected& o) { return o.key == d.key; }))
                plog::info("periph: + %s (%s %s, %04X:%04X)", d.name.c_str(), brandName(d.brand), kindName(d.kind), d.vid, d.pid);
        for (auto& o : g_list)
            if (std::none_of(found.begin(), found.end(), [&](const Detected& d) { return o.key == d.key; }))
                plog::info("periph: - %s", o.name.c_str());
        g_list = std::move(found);
        ++g_gen;
    }
}

void start() {
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_quit = false;
        g_want = true;
    }
    g_th = std::thread(run);
}
void stop() {
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_quit = true;
    }
    g_cv.notify_all();
    if (g_th.joinable()) g_th.join();
}
void rescan() {
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_want = true;
    }
    g_cv.notify_all();
}
std::vector<Detected> snapshot(unsigned* generation) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (generation) *generation = g_gen;
    return g_list;
}

}  // namespace periph
