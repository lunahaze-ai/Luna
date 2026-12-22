#pragma once
#include "platform/Common.h"

namespace luna {

enum class Quality : int { Extreme = 0, Compact = 1, Clear = 2 };

struct Profile {
    const wchar_t* name;
    SIZE maxSize;
    uint32_t fps;
    uint32_t videoBitrate;
    uint32_t audioBitrate;  // nearest WMA mono modes: 20, 32 and 48 kbps
    uint32_t soundBitrate;  // MP3, when only sound is recorded
};

inline const Profile& profileFor(Quality quality) {
    static constexpr Profile kProfiles[] = {
        {L"Extreme", {960, 540}, 10, 60'000, 20'000, 48'000},
        {L"Compact", {1280, 720}, 20, 160'000, 32'000, 64'000},
        {L"Clear", {1920, 1080}, 30, 400'000, 48'000, 96'000},
    };
    return kProfiles[static_cast<int>(quality)];
}

}  // namespace luna
