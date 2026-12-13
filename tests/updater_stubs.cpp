#include "../src/app.h"
namespace app {
Config cfg; std::recursive_mutex cfgMx; std::atomic<int> activeProfileId{1}; std::atomic<bool> isAdmin{false}; std::wstring exePath;
void refreshTray() {} void osd(const std::wstring&) {} void saveNow() {} void requestQuit() {}
}
// from config.cpp (the updater turns release names into wide strings)
std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
