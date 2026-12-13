// Device manager: finds the Logitech mouse, reads what it can do (DPI ranges, polling rates,
// extra buttons), keeps it in software ("host") mode, applies the settings saved for *that*
// mouse, reads battery, and reconnects after sleep / power cycle / cable changes.
//
// Works with any HID++ 2.0 Logitech mouse (LIGHTSPEED, Unifying, Bolt or USB cable):
//   DPI:          0x2201 Adjustable DPI, or 0x2202 Extended DPI (newer mice, e.g. SUPERLIGHT 2)
//   Polling rate: 0x8060 (up to 1000 Hz) or 0x8061 Extended (up to 8000 Hz)
//   Extra buttons: 0x8110 Mouse Button Spy (G-series: DPI button, G-keys, wheel tilt)
//                  or 0x1B04 Reprogrammable Controls (other mice)
#include "app.h"
#include "hidpp.h"
#include "lighting.h"
#include <thread>
#include <condition_variable>
#include <deque>
#include <memory>
#include <algorithm>
#include <cmath>
#include <set>

using namespace hidpp;

namespace hidpp {
constexpr uint16_t F_EXTENDED_DPI = 0x2202;
constexpr uint16_t F_EXT_REPORT_RATE = 0x8061;
}  // namespace hidpp

namespace devmgr {

struct Msg {
    Cmd c;
    int arg;
    Packet pkt;
};

static std::thread g_thread;
static std::mutex g_qmx;
static std::condition_variable g_qcv;
static std::deque<Msg> g_q;

void post(Cmd c, int arg) {
    {
        std::lock_guard<std::mutex> lk(g_qmx);
        g_q.push_back({c, arg, {}});
    }
    g_qcv.notify_one();
}
static void postPkt(const Packet& p) {
    {
        std::lock_guard<std::mutex> lk(g_qmx);
        if (g_q.size() > 256) return;
        g_q.push_back({Cmd::Notif, 0, p});
    }
    g_qcv.notify_one();
}

static bool isKnownPid(uint16_t pid) {
    static const uint16_t pids[] = {
        0xC539, 0xC53A, 0xC53D, 0xC53F, 0xC541, 0xC545, 0xC547, 0xC54D,  // LIGHTSPEED receivers
        0xC548,                                                          // Bolt receiver
        0xC52B, 0xC532, 0xC534,                                          // Unifying receivers
        0xC094, 0xC09B, 0xC088, 0xC08A, 0xC090, 0xC08B, 0xC08D, 0xC08F,  // PRO / SUPERLIGHT / G-series wired
        0xC092, 0xC093, 0xC095, 0xC096, 0xC097, 0xC098, 0xC099, 0xC09A, 0xC09C, 0xC09D,
        0xC09F, 0xC0A0, 0xC0A4, 0xC0A7, 0xC0A8,                          // SUPERLIGHT 2c / DEX, G305 X, G304 X, SUPERSTRIKE
    };
    for (auto p : pids)
        if (p == pid) return true;
    return false;
}

static int voltageToPercent(int mv) {
    static const int tbl[][2] = {{4186, 100}, {4067, 90}, {3989, 80}, {3922, 70}, {3859, 60}, {3811, 50},
                                 {3778, 40},  {3751, 30}, {3717, 20}, {3671, 10}, {3646, 5},  {3579, 2},
                                 {3500, 0}};
    if (mv >= tbl[0][0]) return 100;
    for (int i = 1; i < 13; ++i) {
        if (mv >= tbl[i][0]) {
            double t = double(mv - tbl[i][0]) / double(tbl[i - 1][0] - tbl[i][0]);
            return (int)std::lround(tbl[i][1] + t * (tbl[i - 1][1] - tbl[i][1]));
        }
    }
    return 0;
}

static std::string upper(std::string s) {
    for (auto& c : s) c = (char)toupper((unsigned char)c);
    return s;
}

static std::string cidName(uint16_t cid) {
    switch (cid) {
        case 0x00C3: return "Gesture button";
        case 0x00C4: return "Wheel mode button";
        case 0x00D7: return "Thumb button";
        case 0x00ED:
        case 0x00FD: return "DPI button";
        case 0x00FE: return "DPI shift";
        case 0x00D8: return "Top button";
        case 0x0056: return "Forward";
        case 0x0053: return "Back";
    }
    char b[32];
    snprintf(b, sizeof b, "Button 0x%04X", cid);
    return b;
}

class Manager {
public:
    void run();

private:
    bool openTransport();
    bool findDevice();
    void initDevice();
    void closeAll(bool restore);
    void markWaiting();
    void releaseHeld();  // send "up" for buttons still held, so no key stays stuck when the mouse goes away
    void readBattery();
    void setBattery(int pct, bool charging);  // stores it and plans the next read
    void readDpiCaps(MouseModel& m, DeviceStatus& st);
    void readRateCaps(MouseModel& m, DeviceStatus& st);
    void readButtons(MouseModel& m, DeviceStatus& st);
    void setDpi(int dpi, bool showOsd);
    void setRate(int hz);
    void applyDiversion();
    void applyProfile(bool showOsd);
    void handleNotification(const Packet& p);

    Transport m_t;
    std::unique_ptr<Device> m_dev;
    uint16_t m_pid = 0;
    bool m_ready = false;
    MouseModel m_model;
    // DPI
    bool m_extDpi = false, m_dpiY = false, m_dpiLod = false;
    uint8_t m_lod = 0;
    int m_lastDpi = 0;
    // polling rate
    bool m_extRate = false;
    uint8_t m_connType = 1;  // 0 wired, 1 wireless (for 0x8061)
    // buttons via mouse button spy
    bool m_spyOn = false, m_spyWritten = false;
    std::vector<uint8_t> m_spyOrig;  // remap table as the mouse had it
    uint8_t m_fiSpy = 0;
    std::vector<std::pair<int, int>> m_spySlots;  // (slot, button id)
    uint16_t m_spyMask = 0;
    // buttons via reprogrammable controls
    uint8_t m_fiReprog = 0;
    struct Cid {
        uint16_t cid;
        int id;
        bool diverted;
    };
    std::vector<Cid> m_cids;
    std::set<uint16_t> m_cidDown;
    lighting::State m_light;
    // timers
    ULONGLONG m_nextScan = 0, m_nextFind = 0, m_nextBattery = 0;
    int m_batteryFails = 0;
};

static Manager* g_mgr = nullptr;

bool Manager::openTransport() {
    auto cands = enumerate();
    std::stable_sort(cands.begin(), cands.end(),
                     [](const Candidate& a, const Candidate& b) { return isKnownPid(a.pid) > isKnownPid(b.pid); });
    m_t.onNotification = [](const Packet& p) { postPkt(p); };
    auto openOne = [&](const Candidate& c) {
        if (!m_t.open(c.shortPath, c.longPath, c.pid)) return false;
        m_pid = c.pid;
        // Ask the receiver to report wireless connect/disconnect (HID++ 1.0 register 0x00, bit 8)
        uint8_t reg[7] = {REPORT_SHORT, 0xFF, 0x80, 0x00, 0x00, 0x01, 0x00};
        m_t.writeShort(reg);
        return true;
    };
    const Candidate* waitOn = nullptr;
    for (auto& c : cands) {
        if (!openOne(c)) continue;
        if (findDevice()) return true;
        if (isKnownPid(c.pid) && !waitOn) waitOn = &c;
        m_t.close();
    }
    // A receiver whose mouse is asleep / off: keep it open and wait for the mouse to connect.
    if (waitOn && openOne(*waitOn)) {
        markWaiting();
        return true;
    }
    return false;
}

bool Manager::findDevice() {
    m_dev.reset();
    // wired / direct first, then receiver slots (a receiver may also hold a keyboard: skip non-mice)
    const uint8_t order[] = {0xFF, 1, 2, 3, 4, 5, 6};
    for (uint8_t idx : order) {
        auto d = std::make_unique<Device>(&m_t, idx);
        if (!d->ping()) continue;
        if (!d->featureIndex(F_ADJUSTABLE_DPI) && !d->featureIndex(F_EXTENDED_DPI)) continue;
        m_dev = std::move(d);
        initDevice();
        return true;
    }
    return false;
}

void Manager::releaseHeld() {
    for (auto& sl : m_spySlots)
        if (m_spyMask & (1u << sl.first)) actions::buttonEvent(sl.second, false);
    for (auto& c : m_cids)
        if (m_cidDown.count(c.cid)) actions::buttonEvent(c.id, false);
    m_spyMask = 0;
    m_cidDown.clear();
}

void Manager::markWaiting() {
    releaseHeld();
    m_ready = false;
    m_cids.clear();
    m_spySlots.clear();
    m_spyOn = false;
    std::lock_guard<std::mutex> lk(app::devMx);
    app::dev.state = DeviceStatus::Waiting;
    app::dev.via = "wireless receiver";
}

void Manager::readDpiCaps(MouseModel& m, DeviceStatus& st) {
    Device& d = *m_dev;
    Packet r;
    m_extDpi = d.featureIndex(F_EXTENDED_DPI) != 0;
    std::vector<DpiRange> ranges;
    if (m_extDpi) {
        if (d.call(F_EXTENDED_DPI, 1, {0, 0, 0}, &r) && r.size() > 6) {
            m_dpiY = r[6] & 0x01;
            m_dpiLod = r[6] & 0x02;
        }
        std::vector<uint8_t> stream;
        for (uint8_t page = 0; page < 8; ++page) {
            if (!d.call(F_EXTENDED_DPI, 2, {0, 0, page}, &r) || r.size() < 20) break;
            if (r[4] != 0 || r[5] != 0 || r[6] != page) break;
            stream.insert(stream.end(), r.begin() + 7, r.begin() + 20);
            if (streamTerminated(stream)) break;
        }
        ranges = parseDpiStream(stream);
        if (d.call(F_EXTENDED_DPI, 5, {0, 0, 0}, &r) && r.size() >= 14) {
            int x = (r[5] << 8) | r[6];
            if (!x) x = (r[7] << 8) | r[8];
            st.currentDpi = x;
            m_lod = r[13];
        }
        st.features += "0x2202 ";
    } else if (d.featureIndex(F_ADJUSTABLE_DPI)) {
        if (d.call(F_ADJUSTABLE_DPI, 1, {0}, &r) && r.size() >= 8) ranges = parseDpiStream(std::vector<uint8_t>(r.begin() + 5, r.end()));
        if (d.call(F_ADJUSTABLE_DPI, 2, {0}, &r) && r.size() >= 9) {
            int x = (r[5] << 8) | r[6];
            if (!x) x = (r[7] << 8) | r[8];
            st.currentDpi = x;
        }
        st.features += "0x2201 ";
    }
    if (!ranges.empty()) m.dpi = ranges;
    st.hasDpi = true;
    st.dpiMin = m.dpiMin();
    st.dpiMax = m.dpiMax();
    st.dpiStep = m.dpi.empty() ? 50 : m.dpi.back().step;
}

void Manager::readRateCaps(MouseModel& m, DeviceStatus& st) {
    Device& d = *m_dev;
    Packet r;
    static const int extRates[7] = {125, 250, 500, 1000, 2000, 4000, 8000};
    m_extRate = false;
    if (d.featureIndex(F_EXT_REPORT_RATE)) {
        int mask = 0;
        if (d.call(F_EXT_REPORT_RATE, 1, {}, &r) && r.size() > 5) mask = r[5];
        if (!mask && d.call(F_EXT_REPORT_RATE, 0, {m_connType}, &r) && r.size() > 5) mask = r[5];
        if (mask) {
            m_extRate = true;
            m.rates.clear();
            for (int i = 0; i < 7; ++i)
                if (mask & (1 << i)) m.rates.push_back(extRates[i]);
            if (d.call(F_EXT_REPORT_RATE, 2, {m_connType}, &r) && r.size() > 4 && r[4] < 7) st.currentHz = extRates[r[4]];
            st.hasRate = true;
            st.features += "0x8061 ";
        }
    }
    if (!m_extRate && d.featureIndex(F_REPORT_RATE) && d.call(F_REPORT_RATE, 0, {}, &r) && r.size() > 4) {
        st.hasRate = true;
        m.rates.clear();
        for (int ms : {8, 4, 2, 1})
            if (r[4] & (1 << (ms - 1))) m.rates.push_back(1000 / ms);
        if (m.rates.empty()) m.rates = {125, 250, 500, 1000};
        if (d.call(F_REPORT_RATE, 1, {}, &r) && r.size() > 4 && r[4]) st.currentHz = 1000 / r[4];
        st.features += "0x8060 ";
    }
    std::sort(m.rates.begin(), m.rates.end());
    st.rates = m.rates;
}

void Manager::readButtons(MouseModel& m, DeviceStatus& st) {
    Device& d = *m_dev;
    Packet r;
    releaseHeld();
    m.buttons.clear();
    m_spySlots.clear();
    m_spyOn = false;
    m_spyWritten = false;
    m_spyMask = 0;
    m_cids.clear();
    m_cidDown.clear();

    // G-series: mouse button spy reports every button "slot" as a bitmask (bit n = slot n, the mouse's
    // button number n+1). Its remap table (fn 3 read / fn 4 write, RAM only, host mode) says which mouse
    // button number each slot sends to Windows; 0 = it only goes to Plume. Windows only knows buttons
    // 1-5, so every extra button is set to 0 and handled here, and side buttons are put on 4 (back) and
    // 5 (forward). On a G502 X the native order is G4=4, G6 (sniper)=5, G5=6 - so without this the
    // sniper button acted as "forward" and G5 did nothing.
    m_fiSpy = d.featureIndex(F_MOUSE_BUTTON_SPY);
    m.nameBack.clear();
    m.nameForward.clear();
    if (m_fiSpy && d.call(F_MOUSE_BUTTON_SPY, 0, {}, &r) && r.size() > 4) {
        int count = std::min<int>(r[4], 16);
        std::vector<uint8_t> mapping(count, 0);
        bool haveMap = d.call(F_MOUSE_BUTTON_SPY, 3, {}, &r) && r.size() >= (size_t)(4 + count);
        for (int i = 0; i < count; ++i) mapping[i] = haveMap ? r[4 + i] : (uint8_t)(i + 1);
        m_spyOrig = mapping;
        SpyPlan plan = planSpy(m.key, mapping);
        std::vector<uint8_t> table = plan.table;
        for (auto& eb : plan.buttons) m.buttons.push_back(eb);
        m_spySlots = plan.slots;
        m.nameBack = plan.nameBack;
        m.nameForward = plan.nameForward;
        if (!m_spySlots.empty()) {
            if (table != mapping && d.callv(F_MOUSE_BUTTON_SPY, 4, table)) m_spyWritten = true;
            m_spyOn = d.call(F_MOUSE_BUTTON_SPY, 1, {});  // startSpy
            st.features += "0x8110 ";
        }
    }

    // Other mice: reprogrammable controls (diverted only when they have something to do)
    if (!m_spyOn) {
        m.buttons.clear();
        m_spySlots.clear();
        m_fiReprog = d.featureIndex(F_REPROG_CONTROLS_V4);
        if (m_fiReprog && d.call(F_REPROG_CONTROLS_V4, 0, {}, &r) && r.size() > 4) {
            int count = r[4];
            for (int i = 0; i < count && i < 32; ++i) {
                Packet c;
                if (!d.call(F_REPROG_CONTROLS_V4, 1, {(uint8_t)i}, &c) || c.size() < 9) continue;
                uint16_t cid = (c[4] << 8) | c[5];
                uint8_t flags = c[8];
                bool mse = flags & 0x01, divertable = flags & 0x20;
                if (mse || !divertable) continue;
                bool isDpi = cid == 0x00FD || cid == 0x00ED;
                int id = isDpi && !m.button(BTN_DPI) ? BTN_DPI : BTN_CID_BASE + cid;
                m.buttons.push_back({id, cidName(cid), isDpi ? Binding{Act::DpiCycle} : Binding{}});
                m_cids.push_back({cid, id, false});
            }
            if (!m_cids.empty()) st.features += "0x1B04 ";
        }
    }
    st.dpiButton = m.button(BTN_DPI) != nullptr;
}

void Manager::initDevice() {
    Device& d = *m_dev;
    d.forgetFeatures();
    DeviceStatus st;
    st.state = DeviceStatus::Connected;
    st.via = d.index() == 0xFF ? "USB cable" : "wireless receiver";
    m_connType = d.index() == 0xFF ? 0 : 1;

    // name -> identifies the model, settings are kept per model
    Packet r;
    if (d.call(F_DEVICE_NAME, 0, {}, &r) && r.size() > 4) {
        int len = r[4];
        std::string name;
        for (int off = 0; off < len && off < 64;) {
            Packet c;
            if (!d.call(F_DEVICE_NAME, 1, {(uint8_t)off}, &c)) break;
            int got = 0;
            for (size_t i = 4; i < c.size() && off < len; ++i, ++off, ++got) name += (char)c[i];
            if (!got) break;
        }
        while (!name.empty() && (name.back() == 0 || name.back() == ' ')) name.pop_back();
        st.name = name;
    }

    // software (host) mode, so the mouse follows Plume instead of its onboard profile
    if (d.featureIndex(F_ONBOARD_PROFILES)) {
        st.hostMode = d.call(F_ONBOARD_PROFILES, 1, {0x02});
        st.features += "0x8100 ";
    }

    // exact model from its product IDs (0x0003 device info): e.g. SUPERLIGHT vs SUPERLIGHT 2
    // and its hardware identity: unit ID (bytes 1-4) + model ID, the same on the cable and through any receiver,
    // so one physical mouse is always one entry
    std::vector<uint16_t> pids, modelPids;
    std::string hwId;
    if (d.index() == 0xFF) pids.push_back(m_pid);  // on the cable, the USB product ID is the mouse itself
    if (d.featureIndex(F_DEVICE_INFO) && d.call(F_DEVICE_INFO, 0, {}, &r) && r.size() >= 17) {
        uint8_t transports = r[10];  // bit0 Bluetooth, bit1 BLE, bit2 wireless receiver, bit3 USB
        int off = 11;
        for (int bit = 0; bit < 4 && off + 1 < 17; ++bit)
            if (transports & (1 << bit)) {
                uint16_t pid = (uint16_t)((r[off] << 8) | r[off + 1]);
                if (pid) pids.push_back(pid), modelPids.push_back(pid);
                off += 2;
            }
        uint32_t unit = (uint32_t)r[5] << 24 | (uint32_t)r[6] << 16 | (uint32_t)r[7] << 8 | r[8];
        if (unit != 0 && unit != 0xFFFFFFFF && !modelPids.empty()) {
            char b[24];
            snprintf(b, sizeof b, "%08X-%04X", unit, modelPids[0]);
            hwId = b;
        }
    }
    std::string altKey;
    if (st.name.empty()) {
        // no name: name it by its own model ID (same on cable and receiver), not by whatever it's plugged into
        char b[48];
        uint16_t own = !modelPids.empty() ? modelPids[0] : m_pid;
        snprintf(b, sizeof b, "Logitech mouse %04X", own);
        st.name = b;
        if (own != m_pid) {  // older Plume named it after the receiver's product ID: that entry is this mouse
            snprintf(b, sizeof b, "Logitech mouse %04X", m_pid);
            altKey = b;
        }
    }
    MouseModel m;
    m.rawName = st.name;
    m.hwId = hwId;
    m.altKey = altKey;
    m.key = tidyModelKey(modelNameFor(pids, st.name));
    st.name = m.key;
    readDpiCaps(m, st);
    readRateCaps(m, st);
    readButtons(m, st);
    st.hasBattery = d.featureIndex(F_UNIFIED_BATTERY) || d.featureIndex(F_BATTERY_VOLTAGE) || d.featureIndex(F_BATTERY_STATUS);
    m.hasBattery = st.hasBattery;
    m.light = lighting::read(d);
    m_light = lighting::State{};
    m_model = m;

    {
        std::lock_guard<std::mutex> lk(app::devMx);
        st.battery = app::dev.battery;
        st.charging = app::dev.charging;
        app::dev = st;
    }
    m_ready = true;
    m_batteryFails = 0;
    m_lastDpi = 0;
    app::onMouseConnected(m);  // creates this mouse's settings in every profile if new
    readBattery();
    applyProfile(false);
    app::refreshTray();
}

// Battery replies and battery events share one layout (parameters from byte 4).
static bool parseBattery(uint16_t feature, const Packet& r, int& pct, bool& charging) {
    if (r.size() <= 6) return false;
    if (feature == F_UNIFIED_BATTERY) {
        pct = r[4];
        charging = r[6] == 1 || r[6] == 2 || r[6] == 3;
    } else if (feature == F_BATTERY_VOLTAGE) {
        pct = voltageToPercent((r[4] << 8) | r[5]);
        charging = r[6] & 0x80;
    } else if (feature == F_BATTERY_STATUS) {
        pct = r[4];
        charging = r[6] >= 1 && r[6] <= 4;
    } else {
        return false;
    }
    return true;
}

static uint16_t batteryFeature(Device& d) {
    for (uint16_t f : {F_UNIFIED_BATTERY, F_BATTERY_VOLTAGE, F_BATTERY_STATUS})
        if (d.featureIndex(f)) return f;
    return 0;
}

void Manager::setBattery(int pct, bool charging) {
    m_nextBattery = GetTickCount64() + (charging ? BATTERY_POLL_CHARGING_MS : BATTERY_POLL_MS);
    std::lock_guard<std::mutex> lk(app::devMx);
    app::dev.battery = pct;
    app::dev.charging = charging;
}

void Manager::readBattery() {
    if (!m_dev) return;
    Device& d = *m_dev;
    Packet r;
    int pct = -1;
    bool charging = false, ok = false;
    if (uint16_t f = batteryFeature(d))
        ok = d.call(f, f == F_UNIFIED_BATTERY ? 1 : 0, {}, &r) && parseBattery(f, r, pct, charging);
    else
        ok = d.ping();
    if (!ok) {
        bool wasCharging;
        {
            std::lock_guard<std::mutex> lk(app::devMx);
            wasCharging = app::dev.charging;
        }
        m_nextBattery = GetTickCount64() + (wasCharging ? BATTERY_POLL_CHARGING_MS : BATTERY_POLL_MS);
        if (++m_batteryFails >= 2) markWaiting();  // went to sleep / switched off
        return;
    }
    m_batteryFails = 0;
    setBattery(pct, charging);
}

static int stageDpi(const MouseSettings& s, int stage) {
    if (s.stages.empty()) return 800;
    return s.stages[std::clamp(stage, 0, (int)s.stages.size() - 1)];
}

void Manager::setDpi(int dpi, bool showOsd) {
    if (m_ready) dpi = m_model.snapDpi(dpi);
    if (showOsd) {
        bool show;
        {
            std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
            show = app::cfg.s.osd;
        }
        if (show) app::osd(std::to_wstring(dpi) + L" DPI");
    }
    if (!m_ready || !m_dev || dpi == m_lastDpi) return;
    bool ok;
    if (m_extDpi) {
        int y = m_dpiY ? dpi : 0;
        ok = m_dev->call(F_EXTENDED_DPI, 6, {0, (uint8_t)(dpi >> 8), (uint8_t)dpi, (uint8_t)(y >> 8), (uint8_t)y,
                                             (uint8_t)(m_dpiLod ? m_lod : 0)});
    } else {
        ok = m_dev->call(F_ADJUSTABLE_DPI, 3, {0, (uint8_t)(dpi >> 8), (uint8_t)dpi});
    }
    if (ok) {
        m_lastDpi = dpi;
        std::lock_guard<std::mutex> lk(app::devMx);
        app::dev.currentDpi = dpi;
    }
    app::refreshTray();
}

void Manager::setRate(int hz) {
    if (!m_ready || !m_dev || hz <= 0) return;
    // use the closest rate this mouse supports
    int best = 0;
    for (int r : m_model.rates)
        if (!best || std::abs(r - hz) < std::abs(best - hz)) best = r;
    if (!best) return;
    {
        std::lock_guard<std::mutex> lk(app::devMx);
        if (app::dev.currentHz == best) return;
    }
    bool ok = false;
    if (m_extRate) {
        static const int extRates[7] = {125, 250, 500, 1000, 2000, 4000, 8000};
        for (uint8_t i = 0; i < 7; ++i)
            if (extRates[i] == best) ok = m_dev->call(F_EXT_REPORT_RATE, 3, {i});
    } else if (m_dev->featureIndex(F_REPORT_RATE)) {
        ok = m_dev->call(F_REPORT_RATE, 2, {(uint8_t)std::clamp(1000 / best, 1, 8)});
    }
    if (ok) {
        std::lock_guard<std::mutex> lk(app::devMx);
        app::dev.currentHz = best;
    }
}

// Reprogrammable controls: divert a control to Plume only while it has something to do,
// so buttons left on "Default" keep their normal behaviour.
void Manager::applyDiversion() {
    if (!m_ready || !m_dev || m_cids.empty()) return;
    for (auto& c : m_cids) {
        bool want = app::effectiveBinding(c.id).act != Act::Default;
        if (want == c.diverted) continue;
        if (m_dev->call(F_REPROG_CONTROLS_V4, 3, {(uint8_t)(c.cid >> 8), (uint8_t)c.cid, (uint8_t)(want ? 0x03 : 0x02), 0, 0, 0}))
            c.diverted = want;
    }
}

void Manager::applyProfile(bool showOsd) {
    MouseSettings s = app::activeSettings();
    int dpi = app::shiftHeld ? s.shiftDpi : stageDpi(s, app::currentStage);
    setDpi(dpi, showOsd);
    setRate(s.pollHz);
    applyDiversion();
    if (m_ready && m_dev && m_model.light.any()) lighting::apply(*m_dev, m_model.light, s.light, m_light);
}

void Manager::handleNotification(const Packet& p) {
    if (p.size() < 7) return;
    // Receiver: device connection notification (HID++ 1.0, sub id 0x41)
    if (p[0] == REPORT_SHORT && p[2] == 0x41 && p[1] >= 1 && p[1] <= 6) {
        bool linkUp = !(p[4] & 0x40);
        if (linkUp) {
            Sleep(150);  // the mouse needs a moment after waking
            if (m_ready && m_dev && m_dev->index() == p[1]) {
                m_dev->forgetFeatures();
                initDevice();
            } else {
                findDevice();
            }
        } else if (m_dev && m_dev->index() == p[1]) {
            markWaiting();
            app::refreshTray();
        }
        return;
    }
    if (!m_ready || !m_dev || p[1] != m_dev->index()) return;
    if ((p[3] & 0x0F) != 0) return;  // a reply to someone's request, not an event
    // Battery event: the mouse tells us itself when the cable goes in / out or the level changes
    if (uint16_t bf = batteryFeature(*m_dev); bf && p[2] == m_dev->featureIndex(bf) && (p[3] >> 4) == 0) {
        int pct = -1;
        bool charging = false;
        if (parseBattery(bf, p, pct, charging)) {
            setBattery(pct, charging);
            app::refreshTray();
        }
        return;
    }
    // Mouse button spy: big-endian 16-bit mask, bit n = button slot n
    if (m_spyOn && p[2] == m_fiSpy && (p[3] >> 4) == 0) {
        uint16_t mask = (uint16_t)((p[4] << 8) | p[5]);
        for (auto& sl : m_spySlots) {
            bool was = m_spyMask & (1u << sl.first), now = mask & (1u << sl.first);
            if (was != now) actions::buttonEvent(sl.second, now);
        }
        m_spyMask = mask;
        return;
    }
    // Diverted controls: list of currently held control ids
    if (m_fiReprog && p[2] == m_fiReprog && p[3] == 0x00) {
        std::set<uint16_t> held;
        for (size_t i = 4; i + 1 < p.size() && i < 12; i += 2) {
            uint16_t cid = (p[i] << 8) | p[i + 1];
            if (cid) held.insert(cid);
        }
        for (auto& c : m_cids) {
            bool was = m_cidDown.count(c.cid), now = held.count(c.cid);
            if (was != now) actions::buttonEvent(c.id, now);
        }
        m_cidDown = held;
    }
}

void Manager::closeAll(bool restore) {
    if (m_ready && m_dev) {
        for (auto& c : m_cids)
            if (c.diverted)
                m_dev->call(F_REPROG_CONTROLS_V4, 3, {(uint8_t)(c.cid >> 8), (uint8_t)c.cid, 0x02, 0, 0, 0}, nullptr, 300);
        if (m_spyWritten) m_dev->callv(F_MOUSE_BUTTON_SPY, 4, m_spyOrig, nullptr, 300);  // buttons back as they were
        if (m_light.claimed) lighting::release(*m_dev, m_model.light, m_light);
        if (m_spyOn) m_dev->call(F_MOUSE_BUTTON_SPY, 2, {}, nullptr, 300);  // stopSpy
        if (restore && m_dev->featureIndex(F_ONBOARD_PROFILES)) m_dev->call(F_ONBOARD_PROFILES, 1, {0x01}, nullptr, 300);
    }
    releaseHeld();
    m_cids.clear();
    m_spySlots.clear();
    m_spyOn = false;
    m_dev.reset();
    m_t.close();
    m_ready = false;
}

void Manager::run() {
    m_nextScan = 0;
    while (true) {
        Msg msg{Cmd::Notif, 0, {}};
        bool have = false;
        {
            std::unique_lock<std::mutex> lk(g_qmx);
            g_qcv.wait_for(lk, std::chrono::milliseconds(1000), [] { return !g_q.empty(); });
            if (!g_q.empty()) {
                msg = std::move(g_q.front());
                g_q.pop_front();
                have = true;
            }
        }
        ULONGLONG now = GetTickCount64();

        if (have && msg.c == Cmd::Quit) {
            bool restore;
            {
                std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
                restore = app::cfg.s.restoreOnboard;
            }
            closeAll(restore);
            return;
        }

        // lost the USB device (receiver unplugged etc.)
        if (m_t.isOpen() && m_t.lostDevice) {
            closeAll(false);
            std::lock_guard<std::mutex> lk(app::devMx);
            app::dev = DeviceStatus{};
            m_nextScan = now + 1000;
            app::refreshTray();
        }

        if (!m_t.isOpen()) {
            if ((have && msg.c == Cmd::Rescan) || now >= m_nextScan) {
                if (!openTransport()) {
                    std::lock_guard<std::mutex> lk(app::devMx);
                    app::dev.state = DeviceStatus::NotFound;
                }
                m_nextScan = now + 4000;
                m_nextFind = now + 15000;
                app::refreshTray();
            }
            if (!have) continue;
        } else if (!m_ready && now >= m_nextFind) {
            // mouse asleep / off / moved to the cable: look again everywhere
            closeAll(false);
            openTransport();
            m_nextFind = now + 15000;
            app::refreshTray();
        }

        if (m_ready && now >= m_nextBattery) {
            readBattery();  // every 5 s while charging, every minute otherwise
            app::refreshTray();
        }
        if (!have) continue;

        MouseSettings s = app::activeSettings();
        int nStages = std::max<int>(1, (int)s.stages.size());
        switch (msg.c) {
            case Cmd::Notif: handleNotification(msg.pkt); break;
            case Cmd::Apply: applyProfile(msg.arg != 0); break;
            case Cmd::SetDpi: setDpi(msg.arg, false); break;
            case Cmd::SetRate: setRate(msg.arg); break;
            case Cmd::StageUp:
                app::currentStage = std::min(app::currentStage.load() + 1, nStages - 1);
                setDpi(stageDpi(s, app::currentStage), true);
                break;
            case Cmd::StageDown:
                app::currentStage = std::max(app::currentStage.load() - 1, 0);
                setDpi(stageDpi(s, app::currentStage), true);
                break;
            case Cmd::StageCycle:
                app::currentStage = (app::currentStage.load() + 1) % nStages;
                setDpi(stageDpi(s, app::currentStage), true);
                break;
            case Cmd::StageSet:
                app::currentStage = std::clamp(msg.arg, 0, nStages - 1);
                setDpi(stageDpi(s, app::currentStage), false);
                break;
            case Cmd::ShiftOn:
                app::shiftHeld = true;
                setDpi(s.shiftDpi, false);
                break;
            case Cmd::ShiftOff:
                app::shiftHeld = false;
                setDpi(stageDpi(s, app::currentStage), false);
                break;
            case Cmd::Rescan:
                // USB devices changed (cable plugged / receiver moved) or "Reconnect" pressed
                if (m_t.isOpen() && (!m_ready || msg.arg == 1)) {
                    closeAll(false);
                    openTransport();
                    app::refreshTray();
                }
                break;
            default: break;
        }
    }
}

void start() {
    g_mgr = new Manager();
    g_thread = std::thread([] { g_mgr->run(); });
}

void stop() {
    if (!g_thread.joinable()) return;
    post(Cmd::Quit);
    g_thread.join();
    delete g_mgr;
    g_mgr = nullptr;
}

}  // namespace devmgr
