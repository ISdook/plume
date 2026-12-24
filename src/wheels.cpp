// Racing wheels. Windows sees Logitech wheels as game controllers without any driver, and their
// settings are plain HID output reports, so Plume can set them directly:
//   G25 / G27 / DFGT / G29 / G923 (PlayStation / PC): rotation range (F8 81), centering spring
//     (FE 0D + 14, or F5 to switch it off), rev LEDs (F8 12), and the switch from "Driving Force"
//     compatibility mode to the wheel's full mode (F8 0A + F8 09), as in Linux's hid-lg4ff driver.
//   G920 / G923 (Xbox / PC): HID++ feature 0x8123: rotation range (setAperture) and overall force
//     strength (setGlobalGains), as in Linux's hid-logitech-hidpp driver.
// Live buttons / pedals come from the Windows joystick API (winmm), which also lets wheel buttons
// press keyboard keys or start macros.
//
// Force feedback *in games* is the game talking to the wheel through Logitech's wheel driver;
// Plume doesn't replace that driver.
#include "app.h"
#include "hidpp.h"
#include <mmsystem.h>
#include <setupapi.h>
extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <thread>

namespace wheels {

constexpr uint16_t F_FORCE_FEEDBACK = 0x8123;

struct Wheel {
    uint16_t pid = 0, bcd = 0;
    const WheelInfo* info = nullptr;     // as connected
    const WheelInfo* real = nullptr;     // what it really is (differs in compatibility mode)
    std::wstring path;                   // game controller collection
    HANDLE h = INVALID_HANDLE_VALUE;     // for output reports
    int outLen = 0;
    std::unique_ptr<hidpp::Transport> t; // G920 / G923 Xbox
    std::unique_ptr<hidpp::Device> d;
    int joyId = -1;
    WheelModel model;
    WheelLive live;
    bool compat = false;
    // last values sent (skip repeats)
    int sentRange = -1, sentCenter = -2, sentGain = -1, sentLeds = -1;
    uint8_t ledMask = 0xFF;
    uint32_t heldSent = 0;  // buttons whose "down" went to the action engine (each gets its "up" later)
};

static std::thread g_thread;
static std::mutex g_qmx, g_liveMx;
static std::condition_variable g_qcv;
static std::deque<int> g_q;
static std::atomic<bool> g_testing{false};
static std::vector<std::unique_ptr<Wheel>> g_wheels;  // owned by the wheel thread
static std::map<std::string, WheelLive> g_live;       // by model key, read by the UI

void post(int cmd) {
    {
        std::lock_guard<std::mutex> lk(g_qmx);
        g_q.push_back(cmd);
    }
    g_qcv.notify_one();
}

void setTesting(bool on) {
    if (g_testing.exchange(on) != on && on) post(3);
}

WheelLive live(const std::string& key) {
#ifdef PLUME_STRESS
    if (getenv("PLUME_DEMO")) {  // a made-up wheel in a corner: turned a little, throttle half down
        WheelLive d;
        d.ok = true, d.nAxes = 4, d.nButtons = 24, d.buttons = 1u << 4;
        d.axes[0] = 40500, d.axes[1] = 27000, d.axes[2] = 65535, d.axes[3] = 65535;
        return d;
    }
#endif
    std::lock_guard<std::mutex> lk(g_liveMx);
    auto it = g_live.find(key);
    return it == g_live.end() ? WheelLive{} : it->second;
}

static bool sendReport(Wheel& w, std::initializer_list<uint8_t> bytes, uint8_t reportId = 0) {
    if (w.h == INVALID_HANDLE_VALUE || w.outLen < 8) return false;
    std::vector<uint8_t> buf(w.outLen, 0);
    buf[0] = reportId;
    size_t i = 1;
    for (uint8_t b : bytes)
        if (i < buf.size()) buf[i++] = b;
    DWORD wrote = 0;
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    BOOL ok = WriteFile(w.h, buf.data(), (DWORD)buf.size(), nullptr, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, 500) == WAIT_OBJECT_0) ok = GetOverlappedResult(w.h, &ov, &wrote, FALSE);
        else CancelIoEx(w.h, &ov), GetOverlappedResult(w.h, &ov, &wrote, TRUE), ok = FALSE;
    }
    CloseHandle(ov.hEvent);
    if (!ok) ok = HidD_SetOutputReport(w.h, buf.data(), (ULONG)buf.size());  // some wheels only take it this way
    return ok;
}

// ---------------- classic commands (hid-lg4ff) ----------------
static void lgRange(Wheel& w, int range) { sendReport(w, {0xF8, 0x81, (uint8_t)(range & 0xFF), (uint8_t)(range >> 8), 0, 0, 0}); }

static void lgAutocenter(Wheel& w, int pct, bool momo) {
    if (pct <= 0) {
        sendReport(w, {0xF5, 0, 0, 0, 0, 0, 0});
        return;
    }
    uint32_t mag = (uint32_t)std::clamp(pct, 0, 100) * 0xFFFF / 100;
    uint32_t a, b;
    if (mag <= 0xAAAA) {
        a = 0x0C * mag;
        b = 0x80 * mag;
    } else {
        a = (0x0C * 0xAAAA) + 0x06 * (mag - 0xAAAA);
        b = (0x80 * 0xAAAA) + 0xFF * (mag - 0xAAAA);
    }
    if (!momo) a >>= 1;
    sendReport(w, {0xFE, 0x0D, (uint8_t)(a / 0xAAAA), (uint8_t)(a / 0xAAAA), (uint8_t)(b / 0xAAAA), 0, 0});
    sendReport(w, {0x14, 0, 0, 0, 0, 0, 0});
}

static void lgLeds(Wheel& w, uint8_t mask) {
    if (mask == w.ledMask) return;
    if (sendReport(w, {0xF8, 0x12, mask, 0, 0, 0, 1})) w.ledMask = mask;
}

static void switchToNative(Wheel& w) {
    if (w.pid == 0xC267) {  // G923 PlayStation mode -> classic (report 0x30)
        sendReport(w, {0xF8, 0x09, 0x07, 0x01, 0x01, 0x00, 0x00}, 0x30);
        return;
    }
    if (!w.real) return;
    uint8_t mode = 0;
    switch (w.real->pid) {
        case 0xC24F: mode = 0x05; break;  // G29
        case 0xC29B: mode = 0x04; break;  // G27
        case 0xC29A: mode = 0x03; break;  // DFGT
        case 0xC299: mode = 0x02; break;  // G25
        default: return;
    }
    sendReport(w, {0xF8, 0x0A, 0, 0, 0, 0, 0});                                  // revert mode on USB reset
    sendReport(w, {0xF8, 0x09, mode, 0x01, (uint8_t)(mode == 0x05 ? 1 : 0), 0, 0});  // switch mode, detach
}

// ---------------- discovery ----------------
static void releaseButtons(Wheel& w) {
    for (int i = 0; i < 32; ++i)
        if (w.heldSent & (1u << i)) actions::buttonEvent(WHEEL_BTN_BASE + i, false);
    w.heldSent = 0;
}

static void closeWheel(Wheel& w) {
    releaseButtons(w);  // unplugged while a remapped button was held: don't leave its key stuck down
    if (w.h != INVALID_HANDLE_VALUE) {
        if (w.info && w.info->leds) lgLeds(w, 0);
        CloseHandle(w.h);
    }
    w.h = INVALID_HANDLE_VALUE;
    w.d.reset();
    if (w.t) w.t->close();
    w.t.reset();
}

static int findJoystick(uint16_t pid) {
    UINT n = joyGetNumDevs();
    for (UINT i = 0; i < n && i < 16; ++i) {
        JOYCAPSW jc{};
        if (joyGetDevCapsW(i, &jc, sizeof(jc)) != JOYERR_NOERROR) continue;
        if (jc.wMid == 0x046D && jc.wPid == pid) {
            JOYINFOEX ji{sizeof(ji), JOY_RETURNALL};
            if (joyGetPosEx(i, &ji) == JOYERR_NOERROR) return (int)i;
        }
    }
    return -1;
}

static std::vector<std::wstring> xboxModeWheels() {
    // a G920 / G923 for Xbox still in Xbox mode is not a HID device at all
    std::vector<std::wstring> out;
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) return out;
    SP_DEVINFO_DATA dd{sizeof(dd)};
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &dd); ++i) {
        wchar_t id[512];
        if (!SetupDiGetDeviceInstanceIdW(set, &dd, id, 512, nullptr)) continue;
        std::wstring s = id;
        for (auto& c : s) c = (wchar_t)towupper(c);
        if (s.find(L"VID_046D&PID_C261") != std::wstring::npos) out.push_back(L"G920");
        if (s.find(L"VID_046D&PID_C26D") != std::wstring::npos) out.push_back(L"G923 (Xbox / PC)");
    }
    SetupDiDestroyDeviceInfoList(set);
    return out;
}

static void scan() {
    joyConfigChanged(0);
    std::vector<std::unique_ptr<Wheel>> found;
    GUID hidGuid;
    HidD_GetHidGuid(&hidGuid);
    HDEVINFO set = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set != INVALID_HANDLE_VALUE) {
        SP_DEVICE_INTERFACE_DATA ifd{sizeof(ifd)};
        for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &hidGuid, i, &ifd); ++i) {
            DWORD need = 0;
            SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
            if (!need) continue;
            std::vector<uint8_t> buf(need);
            auto* det = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)buf.data();
            det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
            if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, det, need, nullptr, nullptr)) continue;
            HANDLE h = CreateFileW(det->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h == INVALID_HANDLE_VALUE) continue;
            HIDD_ATTRIBUTES attr{sizeof(attr)};
            PHIDP_PREPARSED_DATA pp = nullptr;
            HIDP_CAPS caps{};
            bool ok = HidD_GetAttributes(h, &attr) && HidD_GetPreparsedData(h, &pp);
            if (ok) ok = HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS, HidD_FreePreparsedData(pp);
            CloseHandle(h);
            if (!ok || attr.VendorID != 0x046D) continue;
            if (caps.UsagePage != 0x01 || (caps.Usage != 0x04 && caps.Usage != 0x05 && caps.Usage != 0x08)) continue;
            const WheelInfo* info = wheelInfo(attr.ProductID);
            if (!info) continue;
            bool dup = false;
            for (auto& f : found)
                if (f->pid == attr.ProductID) dup = true;  // one wheel of each kind
            if (dup) continue;
            auto w = std::make_unique<Wheel>();
            w->pid = attr.ProductID;
            w->bcd = attr.VersionNumber;
            w->info = info;
            w->real = realWheelInCompat(w->pid, w->bcd);
            w->compat = w->real != nullptr || w->pid == 0xC267;
            if (!w->real) w->real = w->pid == 0xC267 ? wheelInfo(0xC266) : info;
            w->path = det->DevicePath;
            w->outLen = caps.OutputReportByteLength;
            found.push_back(std::move(w));
        }
        SetupDiDestroyDeviceInfoList(set);
    }
    // keep wheels that are still there (their state), add new ones
    std::vector<std::unique_ptr<Wheel>> next;
    for (auto& f : found) {
        std::unique_ptr<Wheel> keep;
        for (auto& o : g_wheels)
            if (o && o->pid == f->pid && o->path == f->path) keep = std::move(o);
        if (!keep) {
            keep = std::move(f);
            Wheel& w = *keep;
            w.h = CreateFileW(w.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_OVERLAPPED, nullptr);
            if (w.info->proto == WheelProto::Hidpp) {
                for (auto& c : hidpp::enumerate())
                    if (c.pid == w.pid) {
                        w.t = std::make_unique<hidpp::Transport>();
                        w.t->setSwRange(12, 14);
                        if (w.t->open(c.shortPath, c.longPath, c.pid)) w.d = std::make_unique<hidpp::Device>(w.t.get(), 0xFF);
                        else w.t.reset();
                        break;
                    }
            }
            const WheelInfo* r = w.real;
            w.model.key = r->name;
            w.model.family = r->family;
            w.model.minRange = r->minRange;
            w.model.maxRange = r->maxRange;
            WheelProto proto = w.compat ? WheelProto::Compat : r->proto;
            w.model.range = proto == WheelProto::Lg4ff || (proto == WheelProto::Hidpp && w.d && w.d->featureIndex(F_FORCE_FEEDBACK));
            w.model.gain = proto == WheelProto::Hidpp && w.d && w.d->featureIndex(F_FORCE_FEEDBACK);
            w.model.autocenter = proto == WheelProto::Lg4ff && r->autocenter;
            w.model.leds = proto == WheelProto::Lg4ff && r->leds;
            w.joyId = findJoystick(w.pid);
            if (w.joyId >= 0) {
                JOYCAPSW jc{};
                if (joyGetDevCapsW(w.joyId, &jc, sizeof(jc)) == JOYERR_NOERROR) {
                    w.model.buttons = (int)jc.wNumButtons;
                    w.model.axes = (int)jc.wNumAxes;
                }
            }
            app::onWheelConnected(w.model);
        }
        next.push_back(std::move(keep));
    }
    for (auto& o : g_wheels)
        if (o) closeWheel(*o);
    g_wheels = std::move(next);

    std::vector<WheelStatus> st;
    for (auto& w : g_wheels) {
        WheelStatus s;
        s.key = w->model.key;
        s.connected = true;
        s.compat = w->compat;
        if (w->compat) s.compatName = w->real ? w->real->name : "";
        if (w->info->proto == WheelProto::Hidpp && !w->d)
            s.note = "Plume can't reach this wheel's settings right now (its settings channel isn't available).";
        if (w->real && w->real->proto == WheelProto::None)
            s.note = "Plume can show this wheel's buttons and pedals; its own settings (range, force) aren't supported yet.";
        st.push_back(s);
    }
    for (auto& name : xboxModeWheels()) {
        WheelStatus s;
        s.key = toUtf8(name);
        s.connected = true;
        s.needsDriver = true;
        s.note = "This wheel is in Xbox mode. Logitech's wheel driver (installed with G HUB) switches it to PC mode once; "
                 "after that Plume can set it up.";
        bool dup = false;
        for (auto& x : st)
            if (x.key == s.key) dup = true;
        if (!dup) st.push_back(s);
    }
    {
        std::lock_guard<std::mutex> lk(app::devMx);
        app::wheels = st;
    }
    app::refreshTray();
}

static void apply(Wheel& w) {
    if (w.compat) return;
    WheelSettings s = app::wheelSettings(w.model.key);
    bool momo = w.real && std::string(w.real->family) == "momo";
    if (w.model.range && s.range != w.sentRange) {
        int r = std::clamp(s.range, w.model.minRange, w.model.maxRange);
        if (w.d) w.d->call(F_FORCE_FEEDBACK, 6, {(uint8_t)(r >> 8), (uint8_t)r});
        else lgRange(w, r);
        w.sentRange = s.range;
    }
    if (w.model.autocenter && s.autocenter >= 0 && s.autocenter != w.sentCenter) {
        lgAutocenter(w, s.autocenter, momo);
        w.sentCenter = s.autocenter;
    }
    if (w.model.gain && w.d && s.gain != w.sentGain) {
        uint16_t g = (uint16_t)(std::clamp(s.gain, 0, 100) * 0xFFFF / 100);
        w.d->call(F_FORCE_FEEDBACK, 8, {(uint8_t)(g >> 8), (uint8_t)g, 0, 0});
        w.sentGain = s.gain;
    }
    if (w.model.leds && s.leds != w.sentLeds) {
        if (s.leds == 0) lgLeds(w, 0);
        if (s.leds == 2) lgLeds(w, 0x1F);
        w.sentLeds = s.leds;
    }
}

static bool anyBinding() {
    std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
    Profile* p = app::profileById(app::activeProfileId);
    if (!p) p = &app::cfg.profiles[0];
    for (auto& kv : p->wheels)
        for (auto& b : kv.second.bind)
            if (b.second.act != Act::Default) return true;
    return false;
}

static void poll(Wheel& w, bool sendButtons) {
    if (w.joyId < 0) return;
    JOYINFOEX ji{sizeof(ji), JOY_RETURNALL};
    WheelLive l;
    if (joyGetPosEx(w.joyId, &ji) == JOYERR_NOERROR) {
        l.ok = true;
        l.axes[0] = (int)ji.dwXpos, l.axes[1] = (int)ji.dwYpos, l.axes[2] = (int)ji.dwZpos;
        l.axes[3] = (int)ji.dwRpos, l.axes[4] = (int)ji.dwUpos, l.axes[5] = (int)ji.dwVpos;
        l.nAxes = w.model.axes;
        l.buttons = (uint32_t)ji.dwButtons;
        l.nButtons = w.model.buttons;
        l.pov = ji.dwPOV == JOY_POVCENTERED ? -1 : (int)ji.dwPOV;
    }
    // Buttons the action engine should see as held. A wheel that stops answering (unplugged) or bindings that
    // were all removed release whatever is still held, so no remapped key stays stuck down.
    uint32_t want = sendButtons && l.ok ? l.buttons : 0;
    if (uint32_t ch = want ^ w.heldSent) {
        for (int i = 0; i < 32; ++i)
            if (ch & (1u << i)) actions::buttonEvent(WHEEL_BTN_BASE + i, (want >> i) & 1);
        w.heldSent = want;
    }
    // LEDs follow the steering
    if (w.model.leds && w.sentLeds == 1 && l.ok) {
        double off = std::fabs((l.axes[0] - 32767.5) / 32767.5);
        int n = (int)std::lround(off * 5.0);
        lgLeds(w, (uint8_t)((1 << n) - 1));
    }
    w.live = l;
    std::lock_guard<std::mutex> lk(g_liveMx);
    g_live[w.model.key] = l;
}

static void run() {
    // 1 ms timer resolution only while a wheel is being polled quickly; holding it the whole time would keep the
    // whole PC's timer fast (more power use) even on machines with no wheel at all
    bool hiRes = false;
    scan();
    for (auto& w : g_wheels) apply(*w);
    ULONGLONG nextScan = GetTickCount64() + 10000;
    bool binds = anyBinding();
    while (true) {
        bool fast = g_testing || binds;
        for (auto& w : g_wheels)
            if (w->sentLeds == 1) fast = true;
        bool wantHiRes = fast && !g_wheels.empty();
        if (wantHiRes != hiRes) {
            if (wantHiRes) timeBeginPeriod(1);
            else timeEndPeriod(1);
            hiRes = wantHiRes;
        }
        int cmd = -1;
        {
            std::unique_lock<std::mutex> lk(g_qmx);
            g_qcv.wait_for(lk, std::chrono::milliseconds(g_wheels.empty() ? 1000 : fast ? 8 : 250), [] { return !g_q.empty(); });
            if (!g_q.empty()) {
                cmd = g_q.front();
                g_q.pop_front();
            }
        }
        if (cmd == 9) break;
        ULONGLONG now = GetTickCount64();
        if (cmd == 1 || now >= nextScan) {
            scan();
            for (auto& w : g_wheels) apply(*w);
            nextScan = now + (g_wheels.empty() ? 15000 : 10000);
        }
        if (cmd == 0) {
            binds = anyBinding();
            for (auto& w : g_wheels) apply(*w);
        }
        if (cmd == 2)
            for (auto& w : g_wheels)
                if (w->compat) switchToNative(*w);
        for (auto& w : g_wheels) poll(*w, binds);
    }
    for (auto& w : g_wheels) closeWheel(*w);
    g_wheels.clear();
    if (hiRes) timeEndPeriod(1);
}

void start() { g_thread = std::thread(run); }

void stop() {
    if (!g_thread.joinable()) return;
    post(9);
    g_thread.join();
}

}  // namespace wheels
