#include "log.h"
#include "app.h"
#include <windows.h>
#include <shlobj.h>
#include <cstdarg>
#include <cstdio>
#include <csignal>
#include <exception>
#include <mutex>
#include <vector>
#include <algorithm>

namespace plog {

static std::wstring g_dir;
static wchar_t g_logPath[MAX_PATH];
static std::mutex g_mx;
static const LONGLONG kMaxLog = 1 << 20;

std::wstring dir() { return g_dir; }

static void writeLine(const char* level, const char* fmt, va_list ap) {
    if (!g_logPath[0]) return;
    char msg[1024];
    vsnprintf(msg, sizeof msg, fmt, ap);
    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[1200];
    int n = snprintf(line, sizeof line, "%04d-%02d-%02d %02d:%02d:%02d.%03d [%s] (t%lu) %s\r\n", t.wYear, t.wMonth, t.wDay,
                     t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, level, GetCurrentThreadId(), msg);
    if (n <= 0) return;
    if (n >= (int)sizeof line) n = sizeof line - 1;
    std::lock_guard<std::mutex> lk(g_mx);
    HANDLE h = CreateFileW(g_logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w;
    WriteFile(h, line, (DWORD)n, &w, nullptr);
    CloseHandle(h);
}
void error(const char* fmt, ...) { va_list ap; va_start(ap, fmt); writeLine("ERROR", fmt, ap); va_end(ap); }
void warn(const char* fmt, ...) { va_list ap; va_start(ap, fmt); writeLine("WARN ", fmt, ap); va_end(ap); }
void info(const char* fmt, ...) { va_list ap; va_start(ap, fmt); writeLine("INFO ", fmt, ap); va_end(ap); }

// ---------------------------------------------------------------- crash reports
static const char* excName(DWORD c) {
    switch (c) {
        case EXCEPTION_ACCESS_VIOLATION: return "access violation";
        case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "divide by zero";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
        case EXCEPTION_IN_PAGE_ERROR: return "in-page error";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "array bounds exceeded";
        case EXCEPTION_PRIV_INSTRUCTION: return "privileged instruction";
        case 0xC0000409: return "stack buffer overrun / fast fail";
        case 0xC0000374: return "heap corruption";
        case 0xE06D7363: return "C++ exception";
        default: return "exception";
    }
}
static int moduleOf(const void* addr, char* out, int cap) {  // "Plume.exe+0x1a2b3"
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)addr, &m)) {
        return snprintf(out, cap, "%p", addr);
    }
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(m, p, MAX_PATH);
    const wchar_t* name = wcsrchr(p, L'\\');
    name = name ? name + 1 : p;
    return snprintf(out, cap, "%ls+0x%llx", name, (unsigned long long)((const char*)addr - (const char*)m));
}

static volatile LONG g_crashing = 0;

static void crashFiles(wchar_t* txt, wchar_t* dmp) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    swprintf(txt, MAX_PATH, L"%ls\\crash-%04d%02d%02d-%02d%02d%02d.txt", g_dir.c_str(), t.wYear, t.wMonth, t.wDay,
             t.wHour, t.wMinute, t.wSecond);
    wcscpy(dmp, txt);
    wcscpy(dmp + wcslen(dmp) - 3, L"dmp");
}
static void writeFlag() {
    std::wstring f = g_dir + L"\\last-crash.flag";
    HANDLE h = CreateFileW(f.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

typedef BOOL(WINAPI* MiniDumpFn)(HANDLE, DWORD, HANDLE, int, void*, void*, void*);
struct DumpExcInfo { DWORD tid; EXCEPTION_POINTERS* ep; BOOL client; };

static void writeDump(const wchar_t* path, EXCEPTION_POINTERS* ep) {
    HMODULE dbg = LoadLibraryW(L"dbghelp.dll");
    if (!dbg) return;
    auto fn = (MiniDumpFn)(void*)GetProcAddress(dbg, "MiniDumpWriteDump");
    if (!fn) return;
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DumpExcInfo ei{GetCurrentThreadId(), ep, FALSE};
    // MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory: small but useful
    fn(GetCurrentProcess(), GetCurrentProcessId(), h, 0x1000 | 0x40, ep ? &ei : nullptr, nullptr, nullptr);
    CloseHandle(h);
}

static void writeReport(const char* what, EXCEPTION_POINTERS* ep) {
    if (InterlockedExchange(&g_crashing, 1)) return;  // only the first crash
    if (g_dir.empty()) return;
    wchar_t txt[MAX_PATH], dmp[MAX_PATH];
    crashFiles(txt, dmp);
    HANDLE h = CreateFileW(txt, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        char buf[8192];
        int n = 0;
        SYSTEMTIME t;
        GetLocalTime(&t);
        n += snprintf(buf + n, sizeof buf - n, "Plume %s crashed\r\n%04d-%02d-%02d %02d:%02d:%02d, thread %lu\r\n",
                      PLUME_VERSION, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, GetCurrentThreadId());
        OSVERSIONINFOW ov{sizeof ov};
        typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW*);
        if (auto rv = (RtlGetVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")) rv(&ov);
        n += snprintf(buf + n, sizeof buf - n, "Windows %lu.%lu build %lu\r\n", ov.dwMajorVersion, ov.dwMinorVersion,
                      ov.dwBuildNumber);
        n += snprintf(buf + n, sizeof buf - n, "Reason: %s\r\n", what);
        void* frames[48];
        int nf = 0;
        if (ep && ep->ExceptionRecord) {
            auto* r = ep->ExceptionRecord;
            n += snprintf(buf + n, sizeof buf - n, "Exception 0x%08lX (%s) at ", r->ExceptionCode, excName(r->ExceptionCode));
            n += moduleOf(r->ExceptionAddress, buf + n, sizeof buf - n);
            if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
                n += snprintf(buf + n, sizeof buf - n, " (%s address %p)",
                              r->ExceptionInformation[0] == 1 ? "writing" : r->ExceptionInformation[0] == 8 ? "executing" : "reading",
                              (void*)r->ExceptionInformation[1]);
            n += snprintf(buf + n, sizeof buf - n, "\r\n");
#if defined(_M_X64) || defined(__x86_64__)
            // walk the crashed thread's stack from the exception context
            CONTEXT c = *ep->ContextRecord;
            while (nf < 48 && c.Rip) {
                frames[nf++] = (void*)c.Rip;
                DWORD64 base = 0;
                PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
                if (!fe) {  // leaf function
                    c.Rip = *(DWORD64*)c.Rsp;
                    c.Rsp += 8;
                } else {
                    void* hd;
                    DWORD64 est;
                    RtlVirtualUnwind(0, base, c.Rip, fe, &c, &hd, &est, nullptr);
                }
            }
#endif
        } else {
            nf = CaptureStackBackTrace(1, 48, frames, nullptr);
        }
        n += snprintf(buf + n, sizeof buf - n, "\r\nStack:\r\n");
        for (int i = 0; i < nf && n < (int)sizeof buf - 200; ++i) {
            n += snprintf(buf + n, sizeof buf - n, "  #%02d ", i);
            n += moduleOf(frames[i], buf + n, sizeof buf - n);
            n += snprintf(buf + n, sizeof buf - n, "\r\n");
        }
        n += snprintf(buf + n, sizeof buf - n, "\r\nMore detail: the .dmp file with the same name. Recent errors: plume.log\r\n");
        DWORD w;
        WriteFile(h, buf, (DWORD)n, &w, nullptr);
        CloseHandle(h);
    }
    writeDump(dmp, ep);
    writeFlag();
    char m[160];
    snprintf(m, sizeof m, "crash: %s, report %ls", what, wcsrchr(txt, L'\\') + 1);
    // the log mutex may be held by the crashed thread: write without it
    HANDLE lh = CreateFileW(g_logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (lh != INVALID_HANDLE_VALUE) {
        char line[220];
        int ln = snprintf(line, sizeof line, "[CRASH] %s\r\n", m);
        DWORD w;
        WriteFile(lh, line, (DWORD)ln, &w, nullptr);
        CloseHandle(lh);
    }
}

static LONG WINAPI onUnhandled(EXCEPTION_POINTERS* ep) {
    writeReport("unhandled exception", ep);
    return EXCEPTION_CONTINUE_SEARCH;  // let Windows end the process (and WER report it)
}
static void onTerminate() {
    const char* what = "std::terminate (uncaught C++ exception)";
    char buf[300];
    if (auto e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& x) {
            snprintf(buf, sizeof buf, "uncaught C++ exception: %s", x.what());
            what = buf;
        } catch (...) {
        }
    }
    writeReport(what, nullptr);
    TerminateProcess(GetCurrentProcess(), 3);
}
static void onAbort(int) {
    writeReport("abort()", nullptr);
    TerminateProcess(GetCurrentProcess(), 3);
}

void init() {
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) {
        g_dir = std::wstring(p) + L"\\Plume";
        CoTaskMemFree(p);
        CreateDirectoryW(g_dir.c_str(), nullptr);
        g_dir += L"\\logs";
        CreateDirectoryW(g_dir.c_str(), nullptr);
        std::wstring lp = g_dir + L"\\plume.log";
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(lp.c_str(), GetFileExInfoStandard, &fa) &&
            (((LONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) > kMaxLog)
            MoveFileExW(lp.c_str(), (g_dir + L"\\plume.old.log").c_str(), MOVEFILE_REPLACE_EXISTING);
        wcsncpy(g_logPath, lp.c_str(), MAX_PATH - 1);
        // keep the 10 newest crash reports
        WIN32_FIND_DATAW fd;
        std::wstring pat = g_dir + L"\\crash-*.txt";
        HANDLE f = FindFirstFileW(pat.c_str(), &fd);
        std::vector<std::wstring> crashes;
        if (f != INVALID_HANDLE_VALUE) {
            do crashes.push_back(fd.cFileName);
            while (FindNextFileW(f, &fd));
            FindClose(f);
        }
        std::sort(crashes.begin(), crashes.end());
        for (size_t i = 0; i + 10 < crashes.size(); ++i) {
            std::wstring t = g_dir + L"\\" + crashes[i];
            DeleteFileW(t.c_str());
            t.replace(t.size() - 3, 3, L"dmp");
            DeleteFileW(t.c_str());
        }
    }
    SetUnhandledExceptionFilter(onUnhandled);
    std::set_terminate(onTerminate);
    signal(SIGABRT, onAbort);
    // room to write the report after a stack overflow
    ULONG guarantee = 32 * 1024;
    SetThreadStackGuarantee(&guarantee);
    info("Plume %s started", PLUME_VERSION);
}

bool crashedLastTime() {
    if (g_dir.empty()) return false;
    std::wstring f = g_dir + L"\\last-crash.flag";
    return DeleteFileW(f.c_str()) != 0;
}

}  // namespace plog
