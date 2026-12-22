#pragma once
#include <algorithm>

#include "platform/Common.h"

namespace luna {

// Keeps the long-term video bitrate near its target by deciding when the next
// frame may be encoded. Expensive motion lowers the frame rate once the saved budget
// runs out, but never so far that the video seems to stand still. DetailPolicy uses
// the same budget to make pictures softer first.
class BitrateGovernor {
public:
    BitrateGovernor(uint32_t bitsPerSecond, uint32_t maxFps)
        : rate_(bitsPerSecond / 8.0),
          minInterval_(kTicksPerSecond / maxFps),
          budget_(rate_ * kInitialSeconds) {}

    // Records a frame encoded at media time `now`; returns when the next may be.
    Ticks onFrame(Ticks now, uint32_t bytes) {
        budget_ += rate_ * static_cast<double>(now - last_) / kTicksPerSecond;
        budget_ = (std::min)(budget_, rate_ * kMaxSavedSeconds) - bytes;
        budget_ = (std::max)(budget_, 0.0);
        last_ = now;
        const auto payback = static_cast<Ticks>(pressure() * bytes / rate_ * kTicksPerSecond);
        return now + std::clamp(payback, minInterval_, kMaxInterval);
    }

    // 0 while a comfortable reserve remains, 1 when it is exhausted.
    double pressure() const { return 1.0 - (std::min)(1.0, budget_ / (rate_ * kReserveSeconds)); }

    static constexpr Ticks kMaxInterval = kTicksPerSecond / 8;

private:
    static constexpr double kInitialSeconds = 120;
    static constexpr double kReserveSeconds = 60;
    static constexpr double kMaxSavedSeconds = 300;

    double rate_;  // bytes per second
    Ticks minInterval_;
    double budget_;
    Ticks last_ = 0;
};

}  // namespace luna
