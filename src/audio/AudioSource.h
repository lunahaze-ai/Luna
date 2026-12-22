#pragma once
#include <audioclient.h>
#include <mmdeviceapi.h>

#include <memory>

#include "platform/Common.h"

namespace luna {

// Places captured audio on the recording timeline. The device clock and the
// system clock drift apart, so incoming audio is resampled by a tiny, slowly
// varying amount; larger jumps (silence, glitches) become gaps of silence.
class AudioTimeline {
public:
    static constexpr int kRate = 44100;
    static constexpr int kCapacity = 1 << 16;  // about 1.5 s

    AudioTimeline() : samples_(new float[kCapacity]()) {}

    // Starts a new segment; earlier positions have already been consumed.
    void restart(int64_t position);
    // `position` is where the first sample belongs. Null data means silence.
    void push(const float* data, int count, double position, bool discontinuity);
    // Moves samples [readPosition, readPosition + count) out, silence where missing.
    void read(float* out, int count);

    int64_t readPosition() const { return read_; }
    int64_t writePosition() const { return write_; }
    uint32_t gaps() const { return gaps_; }

private:
    void append(float value);

    std::unique_ptr<float[]> samples_;
    int64_t read_ = 0;
    int64_t write_ = 0;
    bool synced_ = false;
    double drift_ = 0;    // smoothed difference between expected and actual position
    double phase_ = 0;    // fractional read position between history_[1] and history_[2]
    float history_[4]{};  // interpolation window
    uint32_t gaps_ = 0;
};

// Slowly evens out loudness between quiet microphones and loud playback.
class AutoGain {
public:
    explicit AutoGain(float maxGain) : maxGain_(maxGain) {}
    void apply(float* samples, int count);

private:
    float maxGain_;
    float gain_ = 1;
};

// One WASAPI endpoint: the default microphone or the default playback loopback.
class AudioSource {
public:
    enum class Kind { Microphone, System };
    explicit AudioSource(Kind kind) : kind_(kind) {}

    HRESULT open(IMMDeviceEnumerator* enumerator);
    HRESULT start();
    void stop();
    void close();
    bool isOpen() const { return capture_ != nullptr; }

    // Moves everything the device has captured onto the timeline.
    HRESULT pump(Ticks segmentStart, int64_t segmentPosition);

    AudioTimeline timeline;

private:
    Kind kind_;
    bool running_ = false;
    ComPtr<IAudioClient> client_;
    ComPtr<IAudioCaptureClient> capture_;
};

}  // namespace luna
