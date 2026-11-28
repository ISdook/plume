#include "../src/app.h"
namespace plog { void error(const char*, ...) {} void warn(const char*, ...) {} void info(const char*, ...) {} }
namespace app {
Config cfg; std::recursive_mutex cfgMx; std::atomic<int> activeProfileId{1}; std::atomic<bool> isAdmin{false}; std::wstring exePath;
void refreshTray() {} void osd(const std::wstring&) {} void saveNow() {} void requestQuit() {}
}
