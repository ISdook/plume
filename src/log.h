// Error log and crash reports in %APPDATA%\Plume\logs:
//   plume.log            errors and warnings (moved to plume.old.log at 1 MB)
//   crash-<time>.txt     what crashed: exception, address, module, stack (module + offset)
//   crash-<time>.dmp     small minidump for debugging
#pragma once
#include <string>

namespace plog {
void init();  // first thing in main: creates the folder, installs the crash handlers
void error(const char* fmt, ...);
void warn(const char* fmt, ...);
void info(const char* fmt, ...);
std::wstring dir();
bool crashedLastTime();  // true once after a crash (clears the flag)
}  // namespace plog
