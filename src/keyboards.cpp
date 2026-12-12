// Keyboards: finds Logitech HID++ 2.0 keyboards (USB cable, LIGHTSPEED, Unifying or Bolt receiver)
// and gives them their settings: lighting (0x8070 / 0x8071 / 0x8081 / 0x8040), G-keys (0x8010),
// M-keys (0x8020), MR key (0x8030), F-key mode (0x40A0 / 0x40A2 / 0x40A3), report rate (0x8060).
// Runs on its own thread, next to the mouse thread. Nothing is changed on a keyboard until the user
// picks something in Plume, and everything is handed back when Plume exits.
#include "app.h"
#include "hidpp.h"
#include "lighting.h"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <thread>

using namespace hidpp;

namespace kbd {

constexpr uint16_t F_GKEYS = 0x8010, F_MKEYS = 0x8020, F_MR = 0x8030;
constexpr uint16_t F_FN_INV = 0x40A0, F_FN_INV_DEF = 0x40A2, F_FN_INV_MULTI = 0x40A3;

static bool isReceiver(uint16_t pid) {
    static const uint16_t r[] = {0xC539, 0xC53A, 0xC53D, 0xC53F, 0xC541, 0xC545, 0xC547, 0xC54D,
                                 0xC548, 0xC52B, 0xC532, 0xC534, 0xC52F, 0xC531};
    for (auto p : r)
        if (p == pid) return true;
    return false;
}

static int voltPct(int mv) { return std::clamp((mv - 3500) * 100 / (4150 - 3500), 0, 100); }

static std::string shortName(std::string n) {
    // "G915 WIRELESS RGB MECHANICAL GAMING KEYBOARD" -> "G915"
    static const char* drop[] = {"LOGITECH ", "WIRELESS ", "LIGHTSPEED ", "RGB ", "MECHANICAL ", "GAMING ", "KEYBOARD",
                                 "Logitech ", "Wireless ", "Mechanical ", "Gaming ", "Keyboard", "Illuminated "};
    for (auto d : drop) {
        size_t p;
        while ((p = n.find(d)) != std::string::npos) n.erase(p, strlen(d));
    }
    while (!n.empty() && (n.back() == ' ' || n.back() == 0)) n.pop_back();
    while (!n.empty() && n.front() == ' ') n.erase(n.begin());
    return n.empty() ? "Logitech keyboard" : n;
}

struct Session {
    std::unique_ptr<Device> d;
    uint8_t idx = 0;
    int devType = 0;  // HID++ device type (0 keyboard; others: lighting only)
    bool ready = false;
    KeyboardModel model;
    std::string via;
    uint8_t fiG = 0, fiM = 0, fiMR = 0;
    uint32_t gMask = 0;
    uint8_t mMask = 0;
    bool mrDown = false;
    bool swKeys = false;   // G-keys reported to Plume
    bool hostSet = false;  // Plume turned onboard profiles off (for the keys)
    int fnFeature = 0;
    int lastFn = -2, lastHz = 0;
    lighting::State light;
    int battery = -1;
    bool charging = false;
    int batteryFails = 0;
    ULONGLONG nextBattery = 0;
};

// G / M / MR keys still held when a keyboard goes away (asleep, unplugged): send their "up" so a key they
// are mapped to doesn't stay stuck down
static void releaseKeys(Session& s) {
    for (int i = 0; i < 32; ++i)
        if (s.gMask & (1u << i)) actions::buttonEvent(KEY_G_BASE + i + 1, false);
    for (int i = 0; i < 8; ++i)
        if (s.mMask & (1 << i)) actions::buttonEvent(KEY_M_BASE + i + 1, false);
    if (s.mrDown) actions::buttonEvent(KEY_MR, false);
    s.gMask = 0, s.mMask = 0, s.mrDown = false;
}

struct Port {
    std::wstring key;
    uint16_t pid = 0;
    bool receiver = false;
    std::unique_ptr<Transport> t;
    std::vector<std::unique_ptr<Session>> sessions;
};

struct Msg {
    int cmd;  // 0 apply, 1 rescan, 2 notification, 9 quit
    Packet pkt;
    Transport* from = nullptr;
};

static std::thread g_thread;
static std::mutex g_qmx;
static std::condition_variable g_qcv;
static std::deque<Msg> g_q;

void post(int cmd) {
    {
        std::lock_guard<std::mutex> lk(g_qmx);
        g_q.push_back({cmd, {}, nullptr});
    }
    g_qcv.notify_one();
}

class Manager {
public:
    void run();

private:
    void scan();
    void probe(Port& port, uint8_t idx);
    bool initSession(Port& port, Session& s);
    void applyAll();
    void apply(Session& s);
    void release(Session& s, bool full);
    void readBattery(Session& s);
    void notification(Transport* from, const Packet& p);
    void publish();
    std::vector<std::unique_ptr<Port>> m_ports;
    std::set<std::wstring> m_notKeyboard;  // wired devices that aren't keyboards (until USB changes)
};

void Manager::probe(Port& port, uint8_t idx) {
    for (auto& s : port.sessions)
        if (s->idx == idx && s->ready) return;
    auto d = std::make_unique<Device>(port.t.get(), idx);
    if (!d->ping()) return;
    Packet r;
    if (!d->call(F_DEVICE_NAME, 2, {}, &r) || r.size() < 5) return;
    int type = r[4];  // 0 keyboard
    if (type != 0) {
        // Any other Logitech device with RGB (headsets, speakers, POWERPLAY, mics, lights ...) gets its lighting
        // here. Mice, trackballs, touchpads and receivers belong to the mouse thread; wheels and pedals to the
        // wheel thread.
        static const int notHere[] = {3, 4, 5, 7, 10, 18};
        if (std::find(std::begin(notHere), std::end(notHere), type) != std::end(notHere)) return;
        if (!d->featureIndex(lighting::F_COLOR_LED_EFFECTS) && !d->featureIndex(lighting::F_RGB_EFFECTS)) return;
    }
    Session* s = nullptr;
    for (auto& x : port.sessions)
        if (x->idx == idx) s = x.get();
    if (!s) {
        port.sessions.push_back(std::make_unique<Session>());
        s = port.sessions.back().get();
    }
    s->idx = idx;
    s->devType = type;
    s->d = std::move(d);
    initSession(port, *s);
}

bool Manager::initSession(Port& port, Session& s) {
    Device& d = *s.d;
    d.forgetFeatures();
    Packet r;
    std::string name;
    if (d.call(F_DEVICE_NAME, 0, {}, &r) && r.size() > 4) {
        int len = r[4];
        for (int off = 0; off < len && off < 64;) {
            Packet c;
            if (!d.call(F_DEVICE_NAME, 1, {(uint8_t)off}, &c)) break;
            int got = 0;
            for (size_t i = 4; i < c.size() && off < len; ++i, ++off, ++got) name += (char)c[i];
            if (!got) break;
        }
    }
    KeyboardModel m;
    m.key = shortName(name);
    m.devType = s.devType;
    if (m.lightOnly() && name.empty()) m.key = "Logitech device";
    m.family = m.lightOnly() ? "" : keyboardFamily(m.key);
    s.fiG = d.featureIndex(F_GKEYS);
    s.fiM = d.featureIndex(F_MKEYS);
    s.fiMR = d.featureIndex(F_MR);
    if (s.fiG && d.call(F_GKEYS, 0, {}, &r) && r.size() > 4) m.gkeys = std::min<int>(r[4], 18);
    if (s.fiM) m.mkeys = 3;
    m.mr = s.fiMR != 0;
    s.fnFeature = d.featureIndex(F_FN_INV_MULTI) ? F_FN_INV_MULTI : d.featureIndex(F_FN_INV_DEF) ? F_FN_INV_DEF
                : d.featureIndex(F_FN_INV) ? F_FN_INV : 0;
    m.fnInvert = s.fnFeature != 0;
    m.hasBattery = d.featureIndex(F_UNIFIED_BATTERY) || d.featureIndex(F_BATTERY_VOLTAGE) || d.featureIndex(F_BATTERY_STATUS);
    if (d.featureIndex(F_REPORT_RATE) && d.call(F_REPORT_RATE, 0, {}, &r) && r.size() > 4)
        for (int ms : {8, 4, 2, 1})
            if (r[4] & (1 << (ms - 1))) m.rates.push_back(1000 / ms);
    std::sort(m.rates.begin(), m.rates.end());
    m.light = lighting::read(d);
    s.model = m;
    s.via = s.idx == 0xFF ? "USB cable" : "wireless receiver";
    s.ready = true;
    releaseKeys(s);
    s.swKeys = false, s.hostSet = false;
    s.lastFn = -2, s.lastHz = 0;
    s.light = lighting::State{};
    s.batteryFails = 0;
    app::onKeyboardConnected(m);
    readBattery(s);
    apply(s);
    publish();
    return true;
}

// Battery replies and battery events share one layout (parameters from byte 4).
static bool parseBattery(uint16_t feature, const Packet& r, int& pct, bool& charging) {
    if (r.size() <= 6) return false;
    if (feature == F_UNIFIED_BATTERY) pct = r[4], charging = r[6] >= 1 && r[6] <= 3;
    else if (feature == F_BATTERY_VOLTAGE) pct = voltPct((r[4] << 8) | r[5]), charging = r[6] & 0x80;
    else if (feature == F_BATTERY_STATUS) pct = r[4], charging = r[6] >= 1 && r[6] <= 4;
    else return false;
    return true;
}

static uint16_t batteryFeature(Device& d) {
    for (uint16_t f : {F_UNIFIED_BATTERY, F_BATTERY_VOLTAGE, F_BATTERY_STATUS})
        if (d.featureIndex(f)) return f;
    return 0;
}

void Manager::readBattery(Session& s) {
    if (!s.ready || !s.model.hasBattery) return;
    Device& d = *s.d;
    Packet r;
    bool ok = false;
    if (uint16_t f = batteryFeature(d)) ok = d.call(f, f == F_UNIFIED_BATTERY ? 1 : 0, {}, &r) && parseBattery(f, r, s.battery, s.charging);
    if (!ok && ++s.batteryFails >= 2) {  // asleep / off
        s.ready = false;
        releaseKeys(s);
    }
    if (ok) s.batteryFails = 0;
    s.nextBattery = GetTickCount64() + (s.charging ? BATTERY_POLL_CHARGING_MS : BATTERY_POLL_MS);
}

void Manager::apply(Session& s) {
    if (!s.ready) return;
    KeyboardSettings ks = app::keyboardSettings(s.model.key);
    Device& d = *s.d;
    // G / M / MR keys: only taken over when one of them has something to do
    bool wantKeys = false;
    for (auto& kv : ks.bind)
        if (kv.second.act != Act::Default && kv.first >= KEY_G_BASE && kv.first <= KEY_MR) wantKeys = true;
    if (wantKeys && !s.swKeys && (s.fiG || s.fiM || s.fiMR)) {
        if (d.featureIndex(F_ONBOARD_PROFILES)) {
            Packet r;
            bool onboard = !d.call(F_ONBOARD_PROFILES, 2, {}, &r) || r.size() < 5 || r[4] != 0x02;
            if (onboard && d.call(F_ONBOARD_PROFILES, 1, {0x02})) s.hostSet = true;
        }
        if (s.fiG) d.call(F_GKEYS, 2, {0x01});
        s.swKeys = true;
    } else if (!wantKeys && s.swKeys) {
        if (s.fiG) d.call(F_GKEYS, 2, {0x00});
        s.swKeys = false;
        if (s.hostSet && !s.light.claimed) {
            d.call(F_ONBOARD_PROFILES, 1, {0x01});
            s.hostSet = false;
        }
    }
    // the keys need host mode: lighting must not switch onboard profiles back on when it lets go
    if (s.swKeys && s.light.hostSet) {
        s.light.hostSet = false;
        s.hostSet = true;
    }
    if (s.model.light.any()) lighting::apply(d, s.model.light, ks.light, s.light);
    if (s.swKeys && s.light.hostSet) {
        s.light.hostSet = false;
        s.hostSet = true;
    }
    // F-keys
    if (s.fnFeature && ks.fnInvert >= 0 && ks.fnInvert != s.lastFn) {
        bool ok = s.fnFeature == F_FN_INV_MULTI ? d.call(F_FN_INV_MULTI, 1, {0xFF, (uint8_t)ks.fnInvert})
                                                : d.call((uint16_t)s.fnFeature, 1, {(uint8_t)ks.fnInvert});
        if (ok) s.lastFn = ks.fnInvert;
    }
    // report rate
    if (ks.pollHz > 0 && ks.pollHz != s.lastHz && !s.model.rates.empty()) {
        int best = s.model.rates.back();
        for (int r : s.model.rates)
            if (std::abs(r - ks.pollHz) < std::abs(best - ks.pollHz)) best = r;
        if (d.call(F_REPORT_RATE, 2, {(uint8_t)std::clamp(1000 / best, 1, 8)})) s.lastHz = ks.pollHz;
    }
}

void Manager::applyAll() {
    for (auto& p : m_ports)
        for (auto& s : p->sessions) apply(*s);
    publish();
}

void Manager::release(Session& s, bool full) {
    if (!s.ready || !s.d) return;
    Device& d = *s.d;
    if (s.swKeys && s.fiG) d.call(F_GKEYS, 2, {0x00}, nullptr, 300);
    s.swKeys = false;
    if (s.light.claimed || s.light.hostSet) lighting::release(d, s.model.light, s.light);
    if (s.hostSet && full) d.call(F_ONBOARD_PROFILES, 1, {0x01}, nullptr, 300);
    s.hostSet = false;
}

void Manager::notification(Transport* from, const Packet& p) {
    if (p.size() < 7) return;
    Port* port = nullptr;
    for (auto& x : m_ports)
        if (x->t.get() == from) port = x.get();
    if (!port) return;
    // receiver: a device connected / disconnected
    if (p[0] == REPORT_SHORT && p[2] == 0x41 && p[1] >= 1 && p[1] <= 7) {
        bool linkUp = !(p[4] & 0x40);
        if (linkUp) {
            Sleep(150);
            probe(*port, p[1]);
        } else {
            for (auto& s : port->sessions)
                if (s->idx == p[1]) s->ready = false, releaseKeys(*s);
        }
        publish();
        return;
    }
    for (auto& sp : port->sessions) {
        Session& s = *sp;
        if (!s.ready || p[1] != s.idx || p[3] != 0) continue;  // events: function 0, software id 0
        // battery event: cable in / out or a new level, sent by the keyboard itself
        if (uint16_t bf = s.model.hasBattery ? batteryFeature(*s.d) : 0; bf && p[2] == s.d->featureIndex(bf)) {
            if (parseBattery(bf, p, s.battery, s.charging)) {
                s.nextBattery = GetTickCount64() + (s.charging ? BATTERY_POLL_CHARGING_MS : BATTERY_POLL_MS);
                publish();
            }
            return;
        }
        if (s.fiG && p[2] == s.fiG) {
            uint32_t mask = p[4] | (p[5] << 8) | (p[6] << 16) | ((uint32_t)(p.size() > 7 ? p[7] : 0) << 24);
            for (int i = 0; i < 32; ++i) {
                bool was = s.gMask & (1u << i), now = mask & (1u << i);
                if (was != now) actions::buttonEvent(KEY_G_BASE + i + 1, now);
            }
            s.gMask = mask;
        } else if (s.fiM && p[2] == s.fiM) {
            for (int i = 0; i < 8; ++i) {
                bool was = s.mMask & (1 << i), now = p[4] & (1 << i);
                if (was != now) actions::buttonEvent(KEY_M_BASE + i + 1, now);
            }
            s.mMask = p[4];
        } else if (s.fiMR && p[2] == s.fiMR) {
            bool now = p[4] != 0;
            if (now != s.mrDown) actions::buttonEvent(KEY_MR, now);
            s.mrDown = now;
        }
    }
}

void Manager::publish() {
    std::vector<KeyboardStatus> v;
    for (auto& p : m_ports)
        for (auto& s : p->sessions) {
            if (s->model.key.empty()) continue;
            KeyboardStatus k;
            k.key = s->model.key;
            k.connected = s->ready;
            k.via = s->via;
            k.battery = s->battery;
            k.charging = s->charging;
            k.hasBattery = s->model.hasBattery;
            k.lightingOwned = s->light.claimed;
            v.push_back(k);
        }
    {
        std::lock_guard<std::mutex> lk(app::devMx);
        app::keyboards = v;
    }
    app::refreshTray();
}

void Manager::scan() {
    // drop ports whose device went away
    for (auto it = m_ports.begin(); it != m_ports.end();) {
        if ((*it)->t->lostDevice || !(*it)->t->isOpen()) {
            for (auto& ses : (*it)->sessions) releaseKeys(*ses);
            it = m_ports.erase(it);
        }
        else ++it;
    }
    auto cands = enumerate();
    for (auto& c : cands) {
        bool open = false;
        for (auto& p : m_ports)
            if (p->key == c.key) open = true;
        if (open || m_notKeyboard.count(c.key)) continue;
        auto port = std::make_unique<Port>();
        port->key = c.key;
        port->pid = c.pid;
        port->receiver = isReceiver(c.pid);
        port->t = std::make_unique<Transport>();
        port->t->setSwRange(8, 11);
        Transport* tp = port->t.get();
        port->t->onNotification = [tp](const Packet& pk) {
            {
                std::lock_guard<std::mutex> lk(g_qmx);
                if (g_q.size() > 256) return;
                g_q.push_back({2, pk, tp});
            }
            g_qcv.notify_one();
        };
        if (!port->t->open(c.shortPath, c.longPath, c.pid)) continue;
        if (port->receiver) {
            uint8_t reg[7] = {REPORT_SHORT, 0xFF, 0x80, 0x00, 0x00, 0x01, 0x00};  // report connections
            port->t->writeShort(reg);
            // slots 1-6; the POWERPLAY mat answers on 7 of its LIGHTSPEED receiver
            for (uint8_t i = 1; i <= (port->pid == 0xC53A ? 7 : 6); ++i) probe(*port, i);
            m_ports.push_back(std::move(port));  // stays open: a keyboard may connect later
        } else {
            probe(*port, 0xFF);
            if (port->sessions.empty()) {
                m_notKeyboard.insert(c.key);
                continue;  // closes it
            }
            m_ports.push_back(std::move(port));
        }
    }
    // keyboards that went to sleep: try again now and then
    for (auto& p : m_ports)
        for (auto& s : p->sessions)
            if (!s->ready) probe(*p, s->idx);
    publish();
}

void Manager::run() {
    scan();
    ULONGLONG nextScan = GetTickCount64() + 20000;
    while (true) {
        Msg msg{-1, {}, nullptr};
        {
            std::unique_lock<std::mutex> lk(g_qmx);
            g_qcv.wait_for(lk, std::chrono::milliseconds(1000), [] { return !g_q.empty(); });
            if (!g_q.empty()) {
                msg = std::move(g_q.front());
                g_q.pop_front();
            }
        }
        ULONGLONG now = GetTickCount64();
        if (msg.cmd == 9) {
            for (auto& p : m_ports)
                for (auto& s : p->sessions) release(*s, true);
            m_ports.clear();
            return;
        }
        if (msg.cmd == 1) {
            m_notKeyboard.clear();
            scan();
            nextScan = now + 20000;
        } else if (msg.cmd == 0) {
            applyAll();
        } else if (msg.cmd == 2) {
            notification(msg.from, msg.pkt);
        }
        bool lost = false;
        for (auto& p : m_ports)
            if (p->t->lostDevice) lost = true;
        if (lost || now >= nextScan) {
            scan();
            nextScan = now + 20000;
        }
        for (auto& p : m_ports)
            for (auto& s : p->sessions)
                if (s->ready && now >= s->nextBattery) {
                    readBattery(*s);  // every 5 s while charging, every minute otherwise
                    publish();
                }
    }
}

static Manager* g_mgr = nullptr;

void start() {
    g_mgr = new Manager();
    g_thread = std::thread([] { g_mgr->run(); });
}

void stop() {
    if (!g_thread.joinable()) return;
    post(9);
    g_thread.join();
    delete g_mgr;
    g_mgr = nullptr;
}

}  // namespace kbd
