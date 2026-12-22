#include "platform/Common.h"

namespace luna {

Ticks nowTicks() noexcept {
    static const int64_t frequency = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f.QuadPart;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    // Split to keep the multiplication inside 64 bits for any uptime.
    const int64_t whole = c.QuadPart / frequency;
    const int64_t part = c.QuadPart % frequency;
    return whole * kTicksPerSecond + part * kTicksPerSecond / frequency;
}

}  // namespace luna
