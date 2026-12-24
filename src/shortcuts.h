// The Desktop, Start menu and taskbar shortcuts that point at Plume. An update replaces the exe but not the icon
// Windows has cached for a shortcut, so after an update the shortcuts are moved to today's icon.
#pragma once
#include <string>
#include <vector>

namespace shortcuts {

// Resource ID of the icon shortcuts use (res/plume.rc). Windows caches icons by "file, index", so a NEW ART needs a
// NEW ID here and in the .rc, or old shortcuts keep showing the old picture.
constexpr int kIconId = 101;

// Every .lnk directly in `dirs` whose target is `exe`, and whose icon is still the exe's own older one, gets the
// icon `exe,-kIconId`. An icon the user chose (another file) is left alone. Returns how many were changed.
int refresh(const std::wstring& exe, const std::vector<std::wstring>& dirs);

// The folders Plume's shortcuts live in: both Desktops, both Start menus and the taskbar pins.
std::vector<std::wstring> folders();

}  // namespace shortcuts
