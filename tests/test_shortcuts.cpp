// Windows / Wine test: shortcuts to Plume move to the new icon; other programs' and user-chosen icons don't.
//   $W tests/test_shortcuts.cpp src/shortcuts.cpp -o build/test_shortcuts.exe -static -lole32 -lshell32 -luuid
// It needs build/Plume.exe beside it (it reads the icon out of it).
#include "../src/shortcuts.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <cstdio>

static int fails = 0;
#define CHECK(x) do { bool r_ = (x); printf("%s %s\n", r_ ? "ok  " : "FAIL", #x); fails += !r_; } while (0)

static void make(const std::wstring& lnk, const std::wstring& target, const std::wstring& icon, int index) {
    IShellLinkW* l = nullptr;
    IPersistFile* f = nullptr;
    CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&l);
    l->SetPath(target.c_str());
    l->SetIconLocation(icon.c_str(), index);
    l->QueryInterface(IID_IPersistFile, (void**)&f);
    f->Save(lnk.c_str(), TRUE);
    f->Release();
    l->Release();
}
static int iconIndex(const std::wstring& lnk) {
    IShellLinkW* l = nullptr;
    IPersistFile* f = nullptr;
    wchar_t icon[MAX_PATH] = L"";
    int index = 999;
    CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&l);
    l->QueryInterface(IID_IPersistFile, (void**)&f);
    if (SUCCEEDED(f->Load(lnk.c_str(), STGM_READ))) l->GetIconLocation(icon, MAX_PATH, &index);
    f->Release();
    l->Release();
    return index;
}

int main() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t cwd[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH, cwd);
    std::wstring dir = std::wstring(cwd) + L"\\lnk_test", exe = std::wstring(cwd) + L"\\Plume.exe";
    std::wstring other = std::wstring(cwd) + L"\\test_shortcuts.exe";
    CreateDirectoryW(dir.c_str(), nullptr);
    make(dir + L"\\old.lnk", exe, exe, 0);
    make(dir + L"\\custom.lnk", exe, other, 0);
    make(dir + L"\\else.lnk", other, other, 0);

    HICON big = nullptr;
    CHECK(ExtractIconExW(exe.c_str(), -shortcuts::kIconId, &big, nullptr, 1) == 1 && big);
    CHECK(shortcuts::refresh(exe, {dir}) == 1);
    CHECK(iconIndex(dir + L"\\old.lnk") == -shortcuts::kIconId);
    CHECK(iconIndex(dir + L"\\custom.lnk") == 0);
    CHECK(iconIndex(dir + L"\\else.lnk") == 0);
    CHECK(shortcuts::refresh(exe, {dir}) == 0);  // nothing left to do on the next start
    CHECK(!shortcuts::folders().empty());

    for (const wchar_t* n : {L"\\old.lnk", L"\\custom.lnk", L"\\else.lnk"}) DeleteFileW((dir + n).c_str());
    RemoveDirectoryW(dir.c_str());
    printf(fails ? "\n%d FAILED\n" : "\nALL PASSED\n", fails);
    return fails != 0;
}
