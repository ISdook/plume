// HID++ 2.0 transport for Logitech mice (wired or through a LIGHTSPEED / Unifying receiver).
// Talks straight to Windows' built-in HID driver - no G HUB / Logitech software needed.
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>
#include <deque>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>
#include <functional>

namespace hidpp {

constexpr uint16_t LOGITECH_VID = 0x046D;
constexpr uint8_t REPORT_SHORT = 0x10;  // 7 bytes
constexpr uint8_t REPORT_LONG = 0x11;   // 20 bytes

// Feature IDs
constexpr uint16_t F_ROOT = 0x0000;
constexpr uint16_t F_DEVICE_INFO = 0x0003;  // firmware info: unit id, transports, model ids
constexpr uint16_t F_DEVICE_NAME = 0x0005;
constexpr uint16_t F_BATTERY_STATUS = 0x1000;
constexpr uint16_t F_BATTERY_VOLTAGE = 0x1001;
constexpr uint16_t F_UNIFIED_BATTERY = 0x1004;
// How often a battery is read: every 5 s while charging (the % climbs live), every minute otherwise
constexpr unsigned BATTERY_POLL_MS = 60000, BATTERY_POLL_CHARGING_MS = 5000;
constexpr uint16_t F_REPROG_CONTROLS_V4 = 0x1B04;
constexpr uint16_t F_ADJUSTABLE_DPI = 0x2201;
constexpr uint16_t F_REPORT_RATE = 0x8060;
constexpr uint16_t F_ONBOARD_PROFILES = 0x8100;
constexpr uint16_t F_MOUSE_BUTTON_SPY = 0x8110;

using Packet = std::vector<uint8_t>;

struct Collection {
    HANDLE h = INVALID_HANDLE_VALUE;
    int inLen = 0, outLen = 0;
    uint8_t reportId = 0;
};

// One physical Logitech HID interface that exposes the HID++ vendor collections.
class Transport {
public:
    ~Transport() { close(); }
    bool open(const std::wstring& shortPath, const std::wstring& longPath, uint16_t pid);
    void close();
    bool isOpen() const { return m_long.h != INVALID_HANDLE_VALUE || m_short.h != INVALID_HANDLE_VALUE; }
    uint16_t pid() const { return m_pid; }

    // Sends a HID++ 2.0 request and waits for the matching reply.
    // Returns false on timeout / HID++ error (err receives the error code, 0xFF = timeout).
    bool request(uint8_t devIdx, uint8_t featIdx, uint8_t fn, const uint8_t* params, int nParams,
                 Packet* reply, int timeoutMs = 600, uint8_t* err = nullptr);
    // Raw HID++ 1.0 short write (receiver registers). Fire and forget.
    bool writeShort(const uint8_t* data7);

    // Called (from reader threads) for every unsolicited packet (notifications).
    std::function<void(const Packet&)> onNotification;
    // software ids this transport uses (1..15). Each thread gets its own range, so a reply to another
    // thread's request on the same receiver is never taken for ours.
    void setSwRange(uint8_t lo, uint8_t hi) { m_swLo = lo, m_swHi = hi, m_sw = lo; }
    std::atomic<bool> lostDevice{false};

private:
    bool write(const uint8_t* data, int len);
    void readerLoop(Collection* c);
    Collection m_short, m_long;
    uint16_t m_pid = 0;
    HANDLE m_stop = nullptr;
    std::vector<std::thread> m_readers;
    std::mutex m_mx;
    std::condition_variable m_cv;
    std::deque<Packet> m_inbox;
    std::mutex m_reqMx;  // one request in flight at a time
    uint8_t m_sw = 1, m_swLo = 1, m_swHi = 7;
    struct Pending {
        bool active = false;
        bool done = false;
        uint8_t idx = 0, feat = 0, fnsw = 0;
        Packet reply;
        uint8_t err = 0;
    } m_pending;  // per transport: the mouse, keyboard and wheel threads each have their own
};

struct Candidate {
    uint16_t pid = 0;
    std::wstring shortPath, longPath;
    std::wstring key;  // groups collections of the same interface
};
std::vector<Candidate> enumerate();

// Small helpers on top of Transport for one device index.
class Device {
public:
    Device(Transport* t, uint8_t idx) : m_t(t), m_idx(idx) {}
    uint8_t index() const { return m_idx; }
    bool ping();
    uint8_t featureIndex(uint16_t featureId);  // 0 = unsupported (cached)
    bool call(uint16_t feature, uint8_t fn, std::initializer_list<uint8_t> params, Packet* reply = nullptr,
              int timeoutMs = 600);
    bool callv(uint16_t feature, uint8_t fn, const std::vector<uint8_t>& params, Packet* reply = nullptr,
               int timeoutMs = 600);
    Transport* transport() const { return m_t; }
    void forgetFeatures() { m_cache.clear(); }
private:
    Transport* m_t;
    uint8_t m_idx;
    std::vector<std::pair<uint16_t, uint8_t>> m_cache;
};

}  // namespace hidpp
