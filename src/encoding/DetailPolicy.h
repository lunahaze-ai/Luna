#pragma once
#include "platform/Common.h"

namespace luna {

// Decides between sharp and soft pictures. Sharp is the rule. Only when lasting
// motion has used up most of the saved budget do pictures become softer, which
// makes them several times smaller and so keeps the motion fluent. As soon as the
// screen settles, the picture is sharp again.
class DetailPolicy {
public:
    DetailPolicy(uint32_t bitsPerSecond, uint32_t maxFps) : fairShare_(bitsPerSecond / 8 / maxFps) {}

    bool soft() const { return soft_; }

    // True when the next frame should switch to the other kind.
    bool shouldSwitch(Ticks now, double pressure) const {
        return soft_ ? now - lastCostly_ >= kSettled : costly_ >= kCostlyFrames && pressure > kPressure;
    }
    void onSwitch() {
        soft_ = !soft_;
        costly_ = 0;
    }

    void onFrame(Ticks now, uint32_t bytes, bool key) {
        if (key) return;  // says nothing about motion
        if (bytes > fairShare_) {
            ++costly_;
            lastCostly_ = now;
        } else {
            costly_ = 0;
        }
    }

private:
    static constexpr Ticks kSettled = kTicksPerSecond / 2;
    static constexpr uint32_t kCostlyFrames = 3;  // in a row; a page flip is one
    static constexpr double kPressure = 0.5;

    uint32_t fairShare_;  // bytes per frame that the bitrate can sustain
    uint32_t costly_ = 0;
    Ticks lastCostly_ = 0;
    bool soft_ = false;
};

}  // namespace luna
