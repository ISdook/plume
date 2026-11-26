// Updater logic tests (run under Wine): version compare, checksum file parsing, SHA-256.
#include "../src/updater.h"
#include <windows.h>
#include <cstdio>
#include <string>
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } else printf("ok   %s\n", #c); } while (0)
int main(int argc, char** argv) {
    using namespace updater;
    CHECK(isNewer("1.3.0", "1.2.0"));
    CHECK(isNewer("v1.10.0", "1.9.9"));
    CHECK(isNewer("2.0", "1.9.9"));
    CHECK(!isNewer("1.2.0", "1.2.0"));
    CHECK(!isNewer("v1.2.0", "1.3.0"));
    CHECK(!isNewer("garbage", "1.0.0"));
    CHECK(parseVersion("v1.2.3") == (std::vector<int>{1, 2, 3}));
    std::string sums =
        "0f343b0931126a20f133d67c2b018a3b5e5d3f7e1c8a2b6c4d9e0f1a2b3c4d5e  Plume-1.3.0.exe\r\n"
        "ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef0123456789 *PlumeSetup-1.3.0.exe\n";
    CHECK(expectedHash(sums, "Plume-1.3.0.exe") == "0f343b0931126a20f133d67c2b018a3b5e5d3f7e1c8a2b6c4d9e0f1a2b3c4d5e");
    CHECK(expectedHash(sums, "PlumeSetup-1.3.0.exe") == "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
    CHECK(expectedHash(sums, "Plume-1.3.exe").empty());
    // SHA-256 of "hello world\n" is a948904f2f0f479b8f8197694b30184b0d2ed1c1cd2a1ec0fb85d299a192a447
    HANDLE f = CreateFileW(L"sha_test.txt", GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w; WriteFile(f, "hello world\n", 12, &w, nullptr); CloseHandle(f);
    CHECK(sha256File(L"sha_test.txt") == "a948904f2f0f479b8f8197694b30184b0d2ed1c1cd2a1ec0fb85d299a192a447");
    DeleteFileW(L"sha_test.txt");
    printf("\n%s (%d failures)\n", fails ? "FAILED" : "ALL PASSED", fails);
    return fails;
}
