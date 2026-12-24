#include "shortcuts.h"
#include <windows.h>
#include <shlobj.h>

namespace shortcuts {

static bool samePath(const wchar_t* a, const std::wstring& b) {
    return CompareStringOrdinal(a, -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

static bool retarget(const std::wstring& lnk, const std::wstring& exe) {
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&link))) return false;
    IPersistFile* file = nullptr;
    bool changed = false;
    if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, (void**)&file)) && SUCCEEDED(file->Load(lnk.c_str(), STGM_READ))) {
        wchar_t target[MAX_PATH] = L"", icon[MAX_PATH] = L"";
        int index = 0;
        if (link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH) == S_OK && samePath(target, exe) &&
            SUCCEEDED(link->GetIconLocation(icon, MAX_PATH, &index))) {
            bool ownIcon = !icon[0] || samePath(icon, exe);  // not one the user picked from another file
            if (ownIcon && !(icon[0] && index == -kIconId) && SUCCEEDED(link->SetIconLocation(exe.c_str(), -kIconId)) &&
                SUCCEEDED(file->Save(lnk.c_str(), TRUE))) {  // fails without rights (all-users folders): left as is
                changed = true;
                SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, lnk.c_str(), nullptr);
            }
        }
    }
    if (file) file->Release();
    link->Release();
    return changed;
}

int refresh(const std::wstring& exe, const std::vector<std::wstring>& dirs) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int n = 0;
    for (const std::wstring& dir : dirs) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((dir + L"\\*.lnk").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do n += retarget(dir + L"\\" + fd.cFileName, exe);
        while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (n) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);  // makes Explorer reload icons
    if (SUCCEEDED(co)) CoUninitialize();
    return n;
}

std::vector<std::wstring> folders() {
    std::vector<std::wstring> out;
    wchar_t p[MAX_PATH];
    for (int id : {CSIDL_DESKTOPDIRECTORY, CSIDL_COMMON_DESKTOPDIRECTORY, CSIDL_PROGRAMS, CSIDL_COMMON_PROGRAMS})
        if (SUCCEEDED(SHGetFolderPathW(nullptr, id, nullptr, SHGFP_TYPE_CURRENT, p))) out.push_back(p);
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, p)))
        out.push_back(std::wstring(p) + L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar");
    return out;
}

}  // namespace shortcuts
