#include "hidpp.h"
#include <setupapi.h>
extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}
#include <algorithm>
#include <cwctype>

namespace hidpp {

static std::wstring lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

std::vector<Candidate> enumerate() {
    std::vector<Candidate> out;
    GUID hidGuid;
    HidD_GetHidGuid(&hidGuid);
    HDEVINFO set = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return out;

    SP_DEVICE_INTERFACE_DATA ifd{};
    ifd.cbSize = sizeof(ifd);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &hidGuid, i, &ifd); ++i) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
        if (!need) continue;
        std::vector<uint8_t> buf(need);
        auto* det = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)buf.data();
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, det, need, nullptr, nullptr)) continue;
        std::wstring path = det->DevicePath;
        std::wstring lp = lower(path);
        if (lp.find(L"vid_046d") == std::wstring::npos) continue;

        HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES attr{};
        attr.Size = sizeof(attr);
        PHIDP_PREPARSED_DATA pp = nullptr;
        HIDP_CAPS caps{};
        bool ok = HidD_GetAttributes(h, &attr) && HidD_GetPreparsedData(h, &pp);
        if (ok) {
            ok = HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS;
            HidD_FreePreparsedData(pp);
        }
        CloseHandle(h);
        if (!ok || attr.VendorID != LOGITECH_VID) continue;
        if (caps.UsagePage != 0xFF00 && caps.UsagePage != 0xFF43) continue;
        if (caps.Usage != 0x0001 && caps.Usage != 0x0002 && caps.Usage != 0x0202 && caps.Usage != 0x0602) continue;
        bool isLong = caps.InputReportByteLength >= 20;

        // key: "vid_046d&pid_xxxx&mi_yy" (strip "&colNN")
        std::wstring key;
        size_t a = lp.find(L"hid#");
        if (a != std::wstring::npos) {
            a += 4;
            size_t b = lp.find(L'#', a);
            key = lp.substr(a, b - a);
            size_t c = key.find(L"&col");
            if (c != std::wstring::npos) key = key.substr(0, c);
        } else {
            key = lp;
        }
        auto it = std::find_if(out.begin(), out.end(), [&](const Candidate& c) { return c.key == key; });
        if (it == out.end()) {
            out.push_back({});
            it = out.end() - 1;
            it->key = key;
            it->pid = attr.ProductID;
        }
        (isLong ? it->longPath : it->shortPath) = path;
    }
    SetupDiDestroyDeviceInfoList(set);
    // Only keep interfaces that have the long collection (needed for HID++ 2.0)
    out.erase(std::remove_if(out.begin(), out.end(), [](const Candidate& c) { return c.longPath.empty(); }), out.end());
    return out;
}

static bool openCollection(const std::wstring& path, Collection& c) {
    if (path.empty()) return false;
    c.h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                      OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (c.h == INVALID_HANDLE_VALUE) return false;
    PHIDP_PREPARSED_DATA pp = nullptr;
    HIDP_CAPS caps{};
    if (HidD_GetPreparsedData(c.h, &pp)) {
        HidP_GetCaps(pp, &caps);
        HidD_FreePreparsedData(pp);
    }
    c.inLen = caps.InputReportByteLength;
    c.outLen = caps.OutputReportByteLength;
    return true;
}

bool Transport::open(const std::wstring& shortPath, const std::wstring& longPath, uint16_t pid) {
    close();
    m_pid = pid;
    lostDevice = false;
    openCollection(shortPath, m_short);
    if (!openCollection(longPath, m_long)) {
        close();
        return false;
    }
    m_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (m_short.h != INVALID_HANDLE_VALUE) m_readers.emplace_back(&Transport::readerLoop, this, &m_short);
    m_readers.emplace_back(&Transport::readerLoop, this, &m_long);
    return true;
}

void Transport::close() {
    if (m_stop) SetEvent(m_stop);
    for (auto& c : {&m_short, &m_long})
        if (c->h != INVALID_HANDLE_VALUE) CancelIoEx(c->h, nullptr);
    for (auto& t : m_readers)
        if (t.joinable()) t.join();
    m_readers.clear();
    for (auto& c : {&m_short, &m_long}) {
        if (c->h != INVALID_HANDLE_VALUE) CloseHandle(c->h);
        c->h = INVALID_HANDLE_VALUE;
    }
    if (m_stop) CloseHandle(m_stop);
    m_stop = nullptr;
}

template <class P> static bool matches(const P& p, const uint8_t* d, int n, uint8_t* err) {
    if (n < 6) return false;
    if (d[0] != REPORT_SHORT && d[0] != REPORT_LONG) return false;
    if (d[1] != p.idx) return false;
    if (d[2] == p.feat && d[3] == p.fnsw) {
        *err = 0;
        return true;
    }
    if ((d[2] == 0xFF || d[2] == 0x8F) && d[3] == p.feat && d[4] == p.fnsw) {
        *err = d[5] ? d[5] : 0xFE;
        return true;
    }
    return false;
}

void Transport::readerLoop(Collection* c) {
    std::vector<uint8_t> buf(std::max(c->inLen, 20));
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    while (true) {
        ResetEvent(ov.hEvent);
        DWORD got = 0;
        BOOL ok = ReadFile(c->h, buf.data(), (DWORD)c->inLen, nullptr, &ov);
        if (!ok && GetLastError() != ERROR_IO_PENDING) {
            lostDevice = true;
            break;
        }
        HANDLE hs[2] = {ov.hEvent, m_stop};
        DWORD w = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
        if (w != WAIT_OBJECT_0) {
            CancelIoEx(c->h, &ov);
            GetOverlappedResult(c->h, &ov, &got, TRUE);
            break;
        }
        if (!GetOverlappedResult(c->h, &ov, &got, FALSE)) {
            if (WaitForSingleObject(m_stop, 0) != WAIT_OBJECT_0) lostDevice = true;
            break;
        }
        if (got < 4) continue;
        Packet pkt(buf.begin(), buf.begin() + got);
        bool consumed = false;
        {
            std::lock_guard<std::mutex> lk(m_mx);
            uint8_t err = 0;
            if (m_pending.active && !m_pending.done && matches(m_pending, pkt.data(), (int)pkt.size(), &err)) {
                m_pending.reply = pkt;
                m_pending.err = err;
                m_pending.done = true;
                consumed = true;
            }
        }
        if (consumed)
            m_cv.notify_all();
        else if (onNotification)
            onNotification(pkt);
    }
    CloseHandle(ov.hEvent);
}

bool Transport::write(const uint8_t* data, int len) {
    Collection* c = (data[0] == REPORT_LONG) ? &m_long : &m_short;
    if (c->h == INVALID_HANDLE_VALUE) return false;
    std::vector<uint8_t> buf(std::max(c->outLen, len), 0);
    memcpy(buf.data(), data, len);
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD wrote = 0;
    BOOL ok = WriteFile(c->h, buf.data(), (DWORD)buf.size(), nullptr, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, 1000) == WAIT_OBJECT_0)
            ok = GetOverlappedResult(c->h, &ov, &wrote, FALSE);
        else {
            CancelIoEx(c->h, &ov);
            GetOverlappedResult(c->h, &ov, &wrote, TRUE);
            ok = FALSE;
        }
    }
    CloseHandle(ov.hEvent);
    if (!ok) {
        DWORD e = GetLastError();
        if (e == ERROR_DEVICE_NOT_CONNECTED || e == ERROR_FILE_NOT_FOUND || e == ERROR_BAD_COMMAND) lostDevice = true;
    }
    return ok;
}

bool Transport::writeShort(const uint8_t* data7) {
    std::lock_guard<std::mutex> rq(m_reqMx);
    return write(data7, 7);
}

bool Transport::request(uint8_t devIdx, uint8_t featIdx, uint8_t fn, const uint8_t* params, int nParams,
                        Packet* reply, int timeoutMs, uint8_t* errOut) {
    std::lock_guard<std::mutex> rq(m_reqMx);
    m_sw = (uint8_t)(m_sw >= m_swHi || m_sw < m_swLo ? m_swLo : m_sw + 1);  // 0 is reserved for notifications
    uint8_t pkt[20] = {REPORT_LONG, devIdx, featIdx, (uint8_t)((fn << 4) | m_sw)};
    for (int i = 0; i < nParams && i < 16; ++i) pkt[4 + i] = params[i];
    {
        std::lock_guard<std::mutex> lk(m_mx);
        m_pending = decltype(m_pending){};
        m_pending.active = true;
        m_pending.idx = devIdx;
        m_pending.feat = featIdx;
        m_pending.fnsw = pkt[3];
    }
    if (!write(pkt, 20)) {
        std::lock_guard<std::mutex> lk(m_mx);
        m_pending.active = false;
        if (errOut) *errOut = 0xFF;
        return false;
    }
    std::unique_lock<std::mutex> lk(m_mx);
    bool got = m_cv.wait_for(lk, std::chrono::milliseconds(timeoutMs), [this] { return m_pending.done; });
    m_pending.active = false;
    if (!got) {
        if (errOut) *errOut = 0xFF;
        return false;
    }
    if (errOut) *errOut = m_pending.err;
    if (m_pending.err) return false;
    if (reply) *reply = m_pending.reply;
    return true;
}

// ---------------- Device ----------------
bool Device::ping() {
    uint8_t p[3] = {0, 0, 0x5A};
    Packet r;
    if (!m_t->request(m_idx, 0x00, 1, p, 3, &r, 400)) return false;
    return r.size() >= 7 && r[4] >= 2;  // protocol major >= 2 -> HID++ 2.0 device
}

uint8_t Device::featureIndex(uint16_t id) {
    if (id == F_ROOT) return 0;
    for (auto& kv : m_cache)
        if (kv.first == id) return kv.second;
    uint8_t p[2] = {(uint8_t)(id >> 8), (uint8_t)(id & 0xFF)};
    Packet r;
    uint8_t idx = 0, err = 0;
    if (m_t->request(m_idx, 0x00, 0, p, 2, &r, 600, &err) && r.size() > 4) idx = r[4];
    else if (err == 0xFF) return 0;  // timeout: don't cache, device may be asleep
    m_cache.push_back({id, idx});
    return idx;
}

bool Device::call(uint16_t feature, uint8_t fn, std::initializer_list<uint8_t> params, Packet* reply, int timeoutMs) {
    uint8_t fi = featureIndex(feature);
    if (!fi && feature != F_ROOT) return false;
    std::vector<uint8_t> p(params);
    return m_t->request(m_idx, fi, fn, p.data(), (int)p.size(), reply, timeoutMs);
}

bool Device::callv(uint16_t feature, uint8_t fn, const std::vector<uint8_t>& params, Packet* reply, int timeoutMs) {
    uint8_t fi = featureIndex(feature);
    if (!fi && feature != F_ROOT) return false;
    return m_t->request(m_idx, fi, fn, params.data(), (int)params.size(), reply, timeoutMs);
}

}  // namespace hidpp
