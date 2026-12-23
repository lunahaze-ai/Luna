#pragma once
#include "platform/Common.h"

// Automatic updates from Luna's GitHub releases.
//
// A second, short-lived Luna (kFetchSwitch) does the network work, so that the
// running one stays small. It leaves the checked file next to the app; the
// running Luna swaps it in once nothing is going on, and starts it.
//
// A release needs two files: Luna-<version>.exe and the same name with .sig,
// made by scripts\sign.ps1. Without a valid signature nothing is installed.
namespace luna::update {

inline constexpr wchar_t kFetchSwitch[] = L"/fetch-update";
inline constexpr wchar_t kUpdatedSwitch[] = L"/updated";

bool available();  // whether this build can check signatures

// In the short-lived process: returns the version now ready, or 0.
DWORD fetch();

// Runs fetch() in its own process, then posts `message` with its result as wParam.
void check(HWND window, UINT message);

// Puts the fetched file in place of this one and starts it. The caller must then
// exit; the new Luna waits for that. False if nothing changed.
bool install(DWORD version);

void removeOld();  // what install() left behind

}  // namespace luna::update
