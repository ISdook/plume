#pragma once
#include <string>
#include <vector>

namespace updater {
enum class State { Idle, Checking, UpToDate, Available, Downloading, Installing, Error };
struct Status {
    State state = State::Idle;
    std::string latest;   // newest version on GitHub, e.g. "1.3.0"
    std::string pageUrl;  // release page
    std::string notes;    // release notes (markdown)
    std::string error;
    int progress = 0;     // download %
    unsigned long long lastCheck = 0;
};
void start();       // background thread: checks every 6 h, installs automatically if enabled
void stop();
void checkNow();    // async
void installNow();  // async: download, verify and install the latest release
Status status();

// helpers (also used by tests)
std::vector<int> parseVersion(std::string v);
bool isNewer(const std::string& latest, const std::string& current);
std::string expectedHash(const std::string& sha256sums, const std::string& fileName);
std::string sha256File(const std::wstring& path);
}  // namespace updater
