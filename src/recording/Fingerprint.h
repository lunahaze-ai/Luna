#pragma once
#include <cstdint>
#include <cstring>

namespace luna {

// A 64-bit hash of a picture. Windows reports a "changed" desktop for every
// redraw, also when nothing visible changed or when only a window that is hidden
// from capture did (such as Luna's own status). Equal fingerprints reveal that.
inline uint64_t fingerprint(const uint8_t* data, size_t size) {
    constexpr uint64_t kPrime = 0x9E3779B185EBCA87;
    uint64_t lanes[4] = {1, 2, 3, 4};
    const auto stir = [](uint64_t h, uint64_t value) {
        h = (h ^ value) * kPrime;
        return h ^ (h >> 29);
    };
    size_t i = 0;
    for (; i + 32 <= size; i += 32) {
        uint64_t v[4];
        std::memcpy(v, data + i, 32);
        for (int k = 0; k < 4; ++k) lanes[k] = stir(lanes[k], v[k]);
    }
    uint64_t h = size;
    for (; i < size; ++i) h = stir(h, data[i]);
    for (const uint64_t lane : lanes) h = stir(h, lane);
    return h;
}

}  // namespace luna
