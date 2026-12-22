#pragma once
#include <atomic>
#include <cstdint>

namespace luna {

// Latest loudness of both sources, written by the audio thread ten times per
// second. Peaks are linear, 0..1, before any gain.
struct AudioLevels {
    std::atomic<float> microphone{0};
    std::atomic<float> system{0};
    std::atomic<int64_t> microphoneHeard{0};  // system time of the last audible sound
    std::atomic<int64_t> systemHeard{0};
};

}  // namespace luna
