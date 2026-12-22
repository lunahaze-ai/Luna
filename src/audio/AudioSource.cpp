#include "audio/AudioSource.h"

#include <algorithm>
#include <cmath>

#include <mmreg.h>

namespace luna {
namespace {

constexpr REFERENCE_TIME kDeviceBuffer = 10'000'000;  // 1 s, so a busy system loses nothing
constexpr double kResyncSamples = AudioTimeline::kRate * 0.04;
constexpr double kDriftSmoothing = 0.03;
constexpr double kMaxCorrection = 0.002;  // 0.2 %, inaudible on speech
constexpr double kCorrectionSeconds = 4;

}  // namespace

void AudioTimeline::restart(int64_t position) {
    read_ = write_ = position;
    synced_ = false;
}

void AudioTimeline::append(float value) {
    if (write_ - read_ >= kCapacity) return;
    samples_[write_++ & (kCapacity - 1)] = value;
}

void AudioTimeline::push(const float* data, int count, double position, bool discontinuity) {
    const double error = position - static_cast<double>(write_);
    if (!synced_ || discontinuity || std::fabs(error) > kResyncSamples) {
        if (synced_) ++gaps_;
        const auto start = static_cast<int64_t>(std::llround(position));
        while (write_ < start && write_ - read_ < kCapacity) append(0);
        const auto late = static_cast<int>(std::clamp<int64_t>(write_ - start, 0, count));
        if (data) data += late;
        count -= late;
        synced_ = true;
        drift_ = 0;
        phase_ = 0;
        std::fill(std::begin(history_), std::end(history_), 0.0f);
    } else {
        drift_ += (error - drift_) * kDriftSmoothing;
    }

    // Fewer input samples per output sample when the timeline is ahead of us.
    const double step = 1.0 - std::clamp(drift_ / (kRate * kCorrectionSeconds), -kMaxCorrection, kMaxCorrection);
    for (int i = 0; i < count; ++i) {
        history_[0] = history_[1];
        history_[1] = history_[2];
        history_[2] = history_[3];
        history_[3] = data ? data[i] : 0.0f;
        while (phase_ < 1) {
            const auto t = static_cast<float>(phase_);
            const float a = history_[0];
            const float b = history_[1];
            const float c = history_[2];
            const float d = history_[3];
            append(b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a))));
            phase_ += step;
        }
        phase_ -= 1;
    }
}

void AudioTimeline::read(float* out, int count) {
    for (int i = 0; i < count; ++i, ++read_) out[i] = read_ < write_ ? samples_[read_ & (kCapacity - 1)] : 0.0f;
    // Nothing arrived in time: the stretch just returned stays silent.
    write_ = (std::max)(write_, read_);
}

void AutoGain::apply(float* samples, int count) {
    if (count <= 0) return;
    constexpr float kTarget = 0.1f;     // -20 dBFS RMS, comfortable speech
    constexpr float kGate = 0.0056f;    // -45 dBFS; never amplify background noise further
    float energy = 0;
    for (int i = 0; i < count; ++i) energy += samples[i] * samples[i];
    const float rms = std::sqrt(energy / count);
    float next = gain_;
    if (rms > kGate) {
        const float wanted = std::clamp(kTarget / rms, 0.4f, maxGain_);
        const float seconds = static_cast<float>(count) / AudioTimeline::kRate;
        next += (wanted - gain_) * (std::min)(1.0f, seconds / (wanted < gain_ ? 0.8f : 6.0f));
    }
    const float slope = (next - gain_) / count;
    for (int i = 0; i < count; ++i) samples[i] *= gain_ + slope * i;
    gain_ = next;
}

HRESULT AudioSource::open(IMMDeviceEnumerator* enumerator) {
    close();
    ComPtr<IMMDevice> device;
    LUNA_CHECK(enumerator->GetDefaultAudioEndpoint(kind_ == Kind::Microphone ? eCapture : eRender, eConsole, &device));
    ComPtr<IAudioClient> client;
    LUNA_CHECK(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client));

    // Windows converts whatever the hardware uses to 44.1 kHz mono.
    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    format.nChannels = 1;
    format.nSamplesPerSec = AudioTimeline::kRate;
    format.wBitsPerSample = 32;
    format.nBlockAlign = 4;
    format.nAvgBytesPerSec = AudioTimeline::kRate * 4;
    DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (kind_ == Kind::System) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
    LUNA_CHECK(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, kDeviceBuffer, 0, &format, nullptr));
    ComPtr<IAudioCaptureClient> capture;
    LUNA_CHECK(client->GetService(IID_PPV_ARGS(&capture)));
    client_ = std::move(client);
    capture_ = std::move(capture);
    return S_OK;
}

HRESULT AudioSource::start() {
    if (!client_ || running_) return S_OK;
    client_->Reset();
    LUNA_CHECK(client_->Start());
    running_ = true;
    return S_OK;
}

void AudioSource::stop() {
    if (client_ && running_) client_->Stop();
    running_ = false;
}

void AudioSource::close() {
    stop();
    capture_.Reset();
    client_.Reset();
}

HRESULT AudioSource::pump(Ticks segmentStart, int64_t segmentPosition) {
    if (!capture_ || !running_) return S_OK;
    for (;;) {
        BYTE* data = nullptr;
        UINT32 frames = 0;
        DWORD flags = 0;
        UINT64 time = 0;
        const HRESULT hr = capture_->GetBuffer(&data, &frames, &flags, nullptr, &time);
        if (hr == AUDCLNT_S_BUFFER_EMPTY) return S_OK;
        LUNA_CHECK(hr);
        double position = static_cast<double>(timeline.writePosition());
        if (!(flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR)) {
            position = static_cast<double>(segmentPosition) +
                       static_cast<double>(static_cast<Ticks>(time) - segmentStart) * AudioTimeline::kRate / kTicksPerSecond;
        }
        timeline.push(flags & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr : reinterpret_cast<const float*>(data),
                      static_cast<int>(frames), position, (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) != 0);
        LUNA_CHECK(capture_->ReleaseBuffer(frames));
    }
}

}  // namespace luna
