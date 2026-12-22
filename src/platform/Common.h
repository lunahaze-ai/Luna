#pragma once
// Shared Windows includes and the handful of RAII helpers Luna needs.

#include <windows.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <string>

namespace luna {

using Microsoft::WRL::ComPtr;

// 100-nanosecond units, the native clock of Media Foundation and WASAPI.
using Ticks = int64_t;
constexpr Ticks kTicksPerSecond = 10'000'000;
constexpr Ticks kTicksPerMs = 10'000;

struct HandleCloser {
    using pointer = HANDLE;
    void operator()(HANDLE h) const noexcept {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
};
using UniqueHandle = std::unique_ptr<void, HandleCloser>;

struct CoTaskFree {
    void operator()(void* p) const noexcept { CoTaskMemFree(p); }
};
template <class T>
using UniqueCoTask = std::unique_ptr<T, CoTaskFree>;

class LockGuard {
public:
    explicit LockGuard(SRWLOCK& lock) noexcept : lock_(lock) { AcquireSRWLockExclusive(&lock_); }
    ~LockGuard() { ReleaseSRWLockExclusive(&lock_); }
    LockGuard(const LockGuard&) = delete;
    LockGuard& operator=(const LockGuard&) = delete;

private:
    SRWLOCK& lock_;
};

// Monotonic time in 100 ns units on the same time base WASAPI reports.
Ticks nowTicks() noexcept;

}  // namespace luna

// Propagate failures without exceptions; Luna is built without them.
#define LUNA_CHECK(expr)                        \
    do {                                        \
        const HRESULT hr_ = (expr);             \
        if (FAILED(hr_)) return hr_;            \
    } while (0)
