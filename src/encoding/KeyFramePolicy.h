#pragma once
#include <algorithm>
#include <cstdint>

namespace luna {

// WMV1 leaves faint residue when a large change (new page, new file) is coded as
// a delta frame, and would keep it until the next periodic key frame. Once the
// screen has settled, one clean key frame makes the text fully sharp again.
//
// "Settled" is judged by frame size, because a blinking caret, a clock or a small
// webcam tile means a real screen is rarely completely still.
class KeyFramePolicy {
public:
    // `unchanged`: the frame about to be encoded shows the same picture as the last.
    bool shouldRefresh(bool unchanged) const {
        return largeBytes_ > reference_ / 2 && (unchanged || lastWasSmall_);
    }

    void onFrame(uint32_t bytes, bool key) {
        if (key) {
            reference_ = bytes;
            largeBytes_ = 0;
            lastWasSmall_ = false;
            return;
        }
        reference_ = (std::max)(reference_, bytes);
        lastWasSmall_ = bytes < reference_ / 16;
        if (!lastWasSmall_) largeBytes_ += bytes;
    }

private:
    uint32_t reference_ = 0;   // what a full picture costs at present
    uint64_t largeBytes_ = 0;  // large delta frames since the last key frame
    bool lastWasSmall_ = false;
};

}  // namespace luna
