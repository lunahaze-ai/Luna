#pragma once
#include <string>
#include <vector>

#include "platform/Common.h"

namespace luna {

struct Display {
    HMONITOR monitor = nullptr;
    RECT rect{};              // physical pixels on the virtual desktop
    bool primary = false;
    std::wstring deviceName;  // \\.\DISPLAYn, valid for this session only
    std::wstring stableId;    // monitor interface path, survives restarts
};

// All active monitors, ordered by device name.
std::vector<Display> enumerateDisplays();

// Placement of the recorded monitors inside the encoded picture.
struct Layout {
    SIZE output{};
    std::vector<RECT> targets;  // one per source rectangle
};

// Largest even picture that keeps the aspect ratio, fits the profile and never
// enlarges the source. The limits swap for portrait sources.
SIZE fitOutput(const std::vector<RECT>& sources, SIZE limit);
// Centres the sources inside a picture of fixed size.
Layout arrange(const std::vector<RECT>& sources, SIZE output);

}  // namespace luna
