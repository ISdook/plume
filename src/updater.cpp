// Updates straight from GitHub Releases (github.com/ISdook/plume).
//
//  1. GET api.github.com/repos/ISdook/plume/releases/latest and compare its tag (vX.Y.Z) with ours.
//  2. Download the release's SHA256SUMS.txt and the new exe, and check the SHA-256 matches.
//  3. Install:
//     - Plume's folder is writable (portable copy, or running as admin): swap the exe in place
//       (a running exe can be renamed), start the new one and exit.
//     - Otherwise (installed in Program Files): run the new setup silently with a UAC prompt;
//       it closes Plume, installs over it and starts it again.
// Automatic mode checks every 6 hours and only installs while no game profile is active.
#include "app.h"
#include "updater.h"
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <thread>
#include <algorithm>
#include "../third_party/json.hpp"

using json = nlohmann::json;

namespace updater {

static const wchar_t* API_HOST = L"api.github.com";
static const wchar_t* API_PATH = L"/repos/" PLUME_REPO_W L"/releases/latest";

static std::mutex g_mx;
static Status g_st;
static std::thread g_thread;
static HANDLE g_wake = nullptr;
static std::atomic<int> g_request{0};  // 1 = check, 2 = install
static std::atomic<bool> g_quit{false};
static std::wstring g_exeAsset, g_setupAsset, g_sumsAsset;  // download URLs of the latest release
static std::string g_exeName, g_setupName;

Status status() {
    std::lock_guard<std::mutex> lk(g_mx);
    return g_st;
}
static void setState(State s, const std::string& msg = {}) {
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_st.state = s;
        if (s == State::Error) g_st.error = msg;
        if (s != State::Downloading) g_st.progress = 0;
    }
    app::refreshTray();
}

// ---------- versions ----------
std::vector<int> parseVersion(std::string v) {
    std::vector<int> out;
    size_t i = 0;
    while (i < v.size() && !isdigit((unsigned char)v[i])) ++i;
    while (i < v.size()) {
        int n = 0;
        bool any = false;
        while (i < v.size() && isdigit((unsigned char)v[i])) n = n * 10 + (v[i++] - '0'), any = true;
        if (any) out.push_back(n);
        if (i < v.size() && v[i] == '.') ++i;
        else break;
    }
    while (out.size() < 3) out.push_back(0);
    return out;
}
bool isNewer(const std::string& latest, const std::string& current) { return parseVersion(latest) > parseVersion(current); }

// ---------- HTTP ----------
static bool httpGet(const std::wstring& url, std::string* body, HANDLE file, bool api, std::string* err) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256], path[2048];
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    wchar_t extra[2048];
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) {
        *err = "bad URL";
        return false;
    }
    std::wstring fullPath = std::wstring(path, uc.dwUrlPathLength) + std::wstring(extra, uc.dwExtraInfoLength);
    HINTERNET ses = WinHttpOpen(L"Plume-Updater/" PLUME_VERSION_W, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses)  // Windows 8 and older don't know AUTOMATIC_PROXY
        ses = WinHttpOpen(L"Plume-Updater/" PLUME_VERSION_W, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) {
        *err = "no internet access";
        return false;
    }
    WinHttpSetTimeouts(ses, 10000, 10000, 15000, 30000);
    bool ok = false;
    HINTERNET con = WinHttpConnect(ses, std::wstring(host, uc.dwHostNameLength).c_str(), uc.nPort, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", fullPath.c_str(), nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                        : nullptr;
    if (req) {
        const wchar_t* hdr = api ? L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n"
                                 : L"Accept: application/octet-stream\r\n";
        if (WinHttpSendRequest(req, hdr, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
            DWORD code = 0, sz = sizeof(code);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz,
                                WINHTTP_NO_HEADER_INDEX);
            DWORD total = 0;
            sz = sizeof(total);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &total,
                                &sz, WINHTTP_NO_HEADER_INDEX);
            if (code == 200) {
                ok = true;
                uint64_t got = 0;
                std::vector<char> buf(64 * 1024);
                while (!g_quit) {
                    DWORD n = 0;
                    if (!WinHttpReadData(req, buf.data(), (DWORD)buf.size(), &n)) {
                        ok = false;
                        *err = "download interrupted";
                        break;
                    }
                    if (!n) break;
                    if (body) body->append(buf.data(), n);
                    if (file != INVALID_HANDLE_VALUE) {
                        DWORD w = 0;
                        if (!WriteFile(file, buf.data(), n, &w, nullptr) || w != n) {
                            ok = false;
                            *err = "couldn't save the download";
                            break;
                        }
                    }
                    got += n;
                    if (total && file != INVALID_HANDLE_VALUE) {
                        std::lock_guard<std::mutex> lk(g_mx);
                        g_st.progress = (int)(got * 100 / total);
                    }
                }
                if (g_quit) ok = false;
            } else if (code == 404) {
                *err = "no release published yet";
            } else if (code == 403 || code == 429) {
                *err = "GitHub is rate-limiting, try again later";
            } else {
                *err = "GitHub answered " + std::to_string(code);
            }
        } else {
            *err = "can't reach GitHub (offline?)";
        }
    } else {
        *err = "can't reach GitHub";
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}

// ---------- SHA-256 ----------
std::string sha256File(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    std::string hex;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0) {
        std::vector<uint8_t> buf(64 * 1024);
        DWORD n = 0;
        while (ReadFile(f, buf.data(), (DWORD)buf.size(), &n, nullptr) && n) BCryptHashData(h, buf.data(), n, 0);
        uint8_t out[32];
        if (BCryptFinishHash(h, out, 32, 0) == 0) {
            static const char* d = "0123456789abcdef";
            for (uint8_t b : out) hex += d[b >> 4], hex += d[b & 15];
        }
    }
    if (h) BCryptDestroyHash(h);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(f);
    return hex;
}

// "hash  filename" lines (sha256sum format)
std::string expectedHash(const std::string& sums, const std::string& name) {
    size_t pos = 0;
    while (pos < sums.size()) {
        size_t end = sums.find('\n', pos);
        if (end == std::string::npos) end = sums.size();
        std::string line = sums.substr(pos, end - pos);
        pos = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t sp = line.find_first_of(" \t");
        if (sp != 64) continue;
        size_t f = line.find_first_not_of(" \t*", sp);
        if (f == std::string::npos || line.substr(f) != name) continue;
        std::string hash = line.substr(0, 64);
        for (auto& c : hash) c = (char)tolower((unsigned char)c);
        return hash;
    }
    return {};
}

// ---------- check ----------
static void doCheck() {
    setState(State::Checking);
#ifdef PLUME_STRESS
    if (getenv("PLUME_DEMO")) {  // the demo pictures don't depend on GitHub
        setState(State::UpToDate);
        return;
    }
#endif
    std::string body, err;
    if (!httpGet(std::wstring(L"https://") + API_HOST + API_PATH, &body, INVALID_HANDLE_VALUE, true, &err)) {
        setState(State::Error, err);
        return;
    }
    try {
        json j = json::parse(body);
        std::string tag = j.value("tag_name", "");
        std::string ver = tag;
        if (!ver.empty() && (ver[0] == 'v' || ver[0] == 'V')) ver.erase(0, 1);
        g_exeAsset.clear();
        g_setupAsset.clear();
        g_sumsAsset.clear();
        for (auto& a : j.value("assets", json::array())) {
            std::string n = a.value("name", "");
            std::wstring u = toWide(a.value("browser_download_url", ""));
            if (n == "Plume-" + ver + ".exe") g_exeAsset = u, g_exeName = n;
            else if (n == "PlumeSetup-" + ver + ".exe") g_setupAsset = u, g_setupName = n;
            else if (n == "SHA256SUMS.txt") g_sumsAsset = u;
        }
        std::string notes = j.value("body", "");
        {
            std::lock_guard<std::mutex> lk(g_mx);
            g_st.latest = ver;
            g_st.pageUrl = j.value("html_url", "");
            g_st.notes = notes.substr(0, 4000);
            g_st.lastCheck = GetTickCount64();
        }
        bool newer = isNewer(ver, PLUME_VERSION) && (!g_exeAsset.empty() || !g_setupAsset.empty()) && !g_sumsAsset.empty();
        setState(newer ? State::Available : State::UpToDate);
        if (newer) {
            static std::string announced;
            if (announced != ver) {
                announced = ver;
                app::osd(L"Plume " + toWide(ver) + L" is available");
            }
        }
    } catch (...) {
        setState(State::Error, "unexpected answer from GitHub");
    }
}

// ---------- install ----------
static std::wstring exeDir() { return app::exePath.substr(0, app::exePath.find_last_of(L"\\/")); }

static bool folderWritable(const std::wstring& dir) {
    std::wstring t = dir + L"\\.plume_write_test";
    HANDLE f = CreateFileW(t.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    CloseHandle(f);
    return true;
}

static bool download(const std::wstring& url, const std::wstring& dst, const std::string& want, std::string* err) {
    HANDLE f = CreateFileW(dst.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        *err = "couldn't create the download file";
        return false;
    }
    bool ok = httpGet(url, nullptr, f, false, err);
    CloseHandle(f);
    if (ok && sha256File(dst) != want) {
        ok = false;
        *err = "download didn't match its checksum (not installed)";
    }
    if (!ok) DeleteFileW(dst.c_str());
    return ok;
}

static void doInstall() {
    Status s = status();
    if (s.state != State::Available) {
        doCheck();
        s = status();
        if (s.state != State::Available) return;
    }
    setState(State::Downloading);
    std::string sums, err;
    if (!httpGet(g_sumsAsset, &sums, INVALID_HANDLE_VALUE, false, &err)) {
        setState(State::Error, err);
        return;
    }
    std::wstring dir = exeDir();
    bool selfSwap = !g_exeAsset.empty() && folderWritable(dir);

    if (selfSwap) {
        std::string want = expectedHash(sums, g_exeName);
        std::wstring tmp = app::exePath + L".new", old = app::exePath + L".old";
        if (want.empty()) {
            setState(State::Error, "release has no checksum for " + g_exeName);
            return;
        }
        if (!download(g_exeAsset, tmp, want, &err)) {
            setState(State::Error, err);
            return;
        }
        setState(State::Installing);
        DeleteFileW(old.c_str());
        if (!MoveFileExW(app::exePath.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileW(tmp.c_str());
            setState(State::Error, "couldn't replace Plume.exe");
            return;
        }
        if (!MoveFileExW(tmp.c_str(), app::exePath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            MoveFileExW(old.c_str(), app::exePath.c_str(), MOVEFILE_REPLACE_EXISTING);  // roll back
            setState(State::Error, "couldn't replace Plume.exe");
            return;
        }
        // start the new version (it waits for this one to exit) and quit
        app::saveNow();
        std::wstring cmd = L"\"" + app::exePath + L"\" --restart --updated";  // opens with "What's new"
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            app::requestQuit();
        } else {
            MoveFileExW(app::exePath.c_str(), tmp.c_str(), MOVEFILE_REPLACE_EXISTING);
            MoveFileExW(old.c_str(), app::exePath.c_str(), MOVEFILE_REPLACE_EXISTING);
            setState(State::Error, "couldn't start the new version");
        }
        return;
    }

    // Installed in a protected folder: run the new installer silently (asks for admin once)
    if (g_setupAsset.empty()) {
        setState(State::Error, "no installer in this release");
        return;
    }
    std::string want = expectedHash(sums, g_setupName);
    wchar_t tmpDir[MAX_PATH];
    GetTempPathW(MAX_PATH, tmpDir);
    std::wstring setup = std::wstring(tmpDir) + toWide(g_setupName);
    if (want.empty() || !download(g_setupAsset, setup, want, &err)) {
        setState(State::Error, want.empty() ? "release has no checksum for the installer" : err);
        return;
    }
    setState(State::Installing);
    app::saveNow();
    std::wstring params = L"/S /D=" + dir;  // /D must be last and unquoted
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = setup.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) {
        app::requestQuit();  // the installer replaces the files and starts Plume again
    } else {
        setState(State::Available);
        std::lock_guard<std::mutex> lk(g_mx);
        g_st.error = "update cancelled (administrator permission is needed for Program Files)";
    }
}

// ---------- thread ----------
static bool inGame() {
    std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
    return app::activeProfileId != app::cfg.profiles[0].id;
}

void start() {
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_thread = std::thread([] {
        // first check shortly after start, so it doesn't slow down sign-in
        DWORD wait = 20000;
        ULONGLONG nextAuto = GetTickCount64() + wait;
        while (!g_quit) {
            ULONGLONG now = GetTickCount64();
            DWORD timeout = nextAuto > now ? (DWORD)std::min<ULONGLONG>(nextAuto - now, 60000) : 0;
            WaitForSingleObject(g_wake, timeout);
            if (g_quit) break;
            int req = g_request.exchange(0);
            bool autoOn;
            {
                std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
                autoOn = app::cfg.s.autoUpdate;
            }
            if (req == 1) {
                doCheck();
            } else if (req == 2) {
                doInstall();
            } else if (GetTickCount64() >= nextAuto) {
                doCheck();
                // offline at sign-in or a hiccup: try again in 10 minutes instead of 6 hours
                bool failed = status().state == State::Error;
                nextAuto = GetTickCount64() + (failed ? 10ull * 60 * 1000 : 6ull * 3600 * 1000);
            }
            // automatic install: only while you're on the desktop (not in a game), once per version,
            // and never with a surprise permission prompt (Program Files without admin = ask first)
            static std::string autoTried;
            Status st = status();
            if (autoOn && st.state == State::Available && !inGame() && autoTried != st.latest &&
                (folderWritable(exeDir()) || app::isAdmin)) {
                autoTried = st.latest;
                doInstall();
            }
        }
    });
}

void checkNow() {
    g_request = 1;
    if (g_wake) SetEvent(g_wake);
}
void installNow() {
    g_request = 2;
    if (g_wake) SetEvent(g_wake);
}
void stop() {
    g_quit = true;
    if (g_wake) SetEvent(g_wake);
    if (g_thread.joinable()) g_thread.join();
}

}  // namespace updater
