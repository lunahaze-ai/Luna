#pragma once
#include <string>

#include "platform/Common.h"
#include "recording/Profile.h"

namespace luna {

struct Settings {
    std::wstring folder;  // recording output directory
    // Monitor::stableId, kPrimaryScreen or kEntireDesktop.
    std::wstring screen;
    bool soundOnly = false;  // the screen choice is kept for later
    Quality quality = Quality::Compact;
    bool notifyOnSave = true;
    bool floatingStatus = true;
    bool autoUpdate = true;
    int statusPlace = 5;  // 0-2 top left, centre, right; 3-5 bottom

    static constexpr wchar_t kPrimaryScreen[] = L"Primary";
    static constexpr wchar_t kEntireDesktop[] = L"Desktop";
};

// Luna.ini lives next to Luna.exe, or in %LOCALAPPDATA%\Luna when that folder
// is read-only.
Settings loadSettings();
bool saveSettings(const Settings& settings);

std::wstring defaultFolder();
std::wstring executablePath();

// The per-user Run key is the only source of truth for this option.
bool startsWithWindows();
bool setStartsWithWindows(bool enabled);
// Releases carry their version in the file name. When this file replaces the one
// Windows starts (same folder, or that file is gone), Windows starts this one.
void updateStartupPath();
// Passed by the startup entry, so that Luna starts without saying anything.
inline constexpr wchar_t kBackgroundSwitch[] = L"/background";

}  // namespace luna
