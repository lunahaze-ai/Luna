#include "audio/AudioRecorder.h"

#include <process.h>

#include <algorithm>
#include <cmath>

namespace luna {
namespace {

constexpr DWORD kPumpIntervalMs = 100;
constexpr int kChunk = AudioTimeline::kRate / 10;
// Devices deliver audio slightly late; mix only what must have arrived.
constexpr Ticks kLatencyMargin = 250 * kTicksPerMs;
constexpr DWORD kFinalLatencyMs = 80;
constexpr Ticks kReconnectInterval = 5 * kTicksPerSecond;
constexpr float kCeiling = 0.89f;  // -1 dBFS

// Shows the loudness of one source; anything above -50 dBFS counts as heard.
void report(const float* samples, int count, std::atomic<float>& level, std::atomic<int64_t>& heard) {
    float peak = 0;
    for (int i = 0; i < count; ++i) peak = (std::max)(peak, std::fabs(samples[i]));
    level.store(peak, std::memory_order_relaxed);
    if (peak > 0.0032f) heard.store(nowTicks(), std::memory_order_relaxed);
}

int64_t toSamples(Ticks t) { return t * AudioTimeline::kRate / kTicksPerSecond; }

}  // namespace

// Wakes the audio thread when a default device appears, disappears or changes.
class AudioRecorder::DeviceEvents final : public IMMNotificationClient {
public:
    explicit DeviceEvents(AudioRecorder& owner) : owner_(owner) {}

    // Lives on the audio thread's stack and is unregistered before it goes away.
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        const bool known = id == __uuidof(IUnknown) || id == __uuidof(IMMNotificationClient);
        *out = known ? static_cast<IMMNotificationClient*>(this) : nullptr;
        return known ? S_OK : E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (role == eConsole) signal(flow == eCapture ? kMicrophone : kSystemAudio);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    void signal(uint32_t source) {
        owner_.devicesChanged_ |= source;
        SetEvent(owner_.wake_.get());
    }
    AudioRecorder& owner_;
};

AudioRecorder::~AudioRecorder() {
    if (!thread_) return;
    send(Command::Quit);
    WaitForSingleObject(thread_.get(), INFINITE);
}

HRESULT AudioRecorder::open(RecordingWriter* writer, AudioEncoder* encoder) {
    writer_ = writer;
    encoder_ = encoder;
    wake_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    done_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!wake_ || !done_) return E_OUTOFMEMORY;
    thread_.reset(reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 256 * 1024, threadEntry, this,
                                                          STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr)));
    if (!thread_) return E_OUTOFMEMORY;
    WaitForSingleObject(done_.get(), INFINITE);  // devices are open, or known to be missing
    return error_;
}

void AudioRecorder::send(Command command) {
    command_ = command;
    SetEvent(wake_.get());
    WaitForSingleObject(done_.get(), INFINITE);
}

void AudioRecorder::begin(Ticks when, Ticks media) {
    commandTime_ = when;
    commandMedia_ = media;
    send(Command::Begin);
}

HRESULT AudioRecorder::end(Ticks when) {
    commandTime_ = when;
    send(Command::End);
    return error_;
}

HRESULT AudioRecorder::finish() {
    LUNA_CHECK(encoder_->drain());
    return flushEncoder();
}

unsigned __stdcall AudioRecorder::threadEntry(void* self) {
    static_cast<AudioRecorder*>(self)->run();
    return 0;
}

void AudioRecorder::run() {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    DeviceEvents events(*this);
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator_));
    if (SUCCEEDED(hr)) {
        enumerator_->RegisterEndpointNotificationCallback(&events);
        connect(kNoAudio);
    }
    error_ = hr;
    SetEvent(done_.get());

    for (bool quit = false; !quit;) {
        WaitForSingleObject(wake_.get(), active_ ? kPumpIntervalMs : INFINITE);
        const Command command = command_.exchange(Command::None);
        switch (command) {
            case Command::Begin:
                segmentStart_ = commandTime_;
                segmentPosition_ = toSamples(commandMedia_);
                active_ = true;
                microphone_.timeline.restart(mixed_);
                system_.timeline.restart(mixed_);
                connect(devicesChanged_.exchange(0));
                break;
            case Command::End:
                if (!active_) break;
                Sleep(kFinalLatencyMs);  // let the last packets arrive
                pump();
                microphone_.stop();
                system_.stop();
                active_ = false;
                if (SUCCEEDED(error_.load()))
                    error_ = mixUntil(segmentPosition_ + toSamples(commandTime_ - segmentStart_));
                break;
            case Command::Quit:
                quit = true;
                break;
            case Command::None:
                if (!active_) break;
                if (const uint32_t changed = devicesChanged_.exchange(0)) {
                    connect(changed);
                } else if (availability_ != kAllAudio && nowTicks() >= retryAt_) {
                    connect(kNoAudio);
                }
                pump();
                if (SUCCEEDED(error_.load()))
                    error_ = mixUntil(segmentPosition_ + toSamples(nowTicks() - segmentStart_ - kLatencyMargin));
                break;
        }
        if (command != Command::None) SetEvent(done_.get());
    }

    microphone_.close();
    system_.close();
    if (enumerator_) enumerator_->UnregisterEndpointNotificationCallback(&events);
    enumerator_.Reset();
    if (SUCCEEDED(com)) CoUninitialize();
}

// Opens missing sources and reopens those whose default device has changed.
void AudioRecorder::connect(uint32_t reopen) {
    retryAt_ = nowTicks() + kReconnectInterval;
    uint32_t available = kNoAudio;
    for (AudioSource* source : {&microphone_, &system_}) {
        const uint32_t bit = source == &microphone_ ? kMicrophone : kSystemAudio;
        if (reopen & bit) source->close();
        if (!source->isOpen()) source->open(enumerator_.Get());
        if (source->isOpen() && active_ && FAILED(source->start())) source->close();
        if (source->isOpen()) available |= bit;
    }
    if (available != availability_) {
        availability_ = available;
        PostMessageW(notify_, message_, available, 0);
    }
}

void AudioRecorder::pump() {
    bool lost = false;
    for (AudioSource* source : {&microphone_, &system_}) {
        if (FAILED(source->pump(segmentStart_, segmentPosition_))) {
            source->close();
            lost = true;
        }
    }
    if (lost) connect(kNoAudio);
}

HRESULT AudioRecorder::mixUntil(int64_t position) {
    float microphone[kChunk];
    float system[kChunk];
    while (mixed_ < position) {
        const int count = static_cast<int>((std::min<int64_t>)(kChunk, position - mixed_));
        // Whole chunks keep the wake-up work regular; the last one may be short.
        if (count < kChunk && active_) break;
        microphone_.timeline.read(microphone, count);
        system_.timeline.read(system, count);
        report(microphone, count, levels_.microphone, levels_.microphoneHeard);
        report(system, count, levels_.system, levels_.systemHeard);
        microphoneGain_.apply(microphone, count);
        systemGain_.apply(system, count);

        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFSample> sample;
        LUNA_CHECK(MFCreateMemoryBuffer(count * sizeof(int16_t), &buffer));
        BYTE* bytes = nullptr;
        LUNA_CHECK(buffer->Lock(&bytes, nullptr, nullptr));
        auto* pcm = reinterpret_cast<int16_t*>(bytes);
        for (int i = 0; i < count; ++i) {
            const float sum = microphone[i] + system[i];
            const float peak = std::fabs(sum);
            // Limiter: immediate attack, about 100 ms release.
            limiter_ += (1.0f - limiter_) * 0.00023f;
            if (peak * limiter_ > kCeiling) limiter_ = kCeiling / peak;
            pcm[i] = static_cast<int16_t>(std::lrintf(sum * limiter_ * 32767.0f));
        }
        buffer->Unlock();
        LUNA_CHECK(buffer->SetCurrentLength(count * sizeof(int16_t)));
        LUNA_CHECK(MFCreateSample(&sample));
        LUNA_CHECK(sample->AddBuffer(buffer.Get()));
        LUNA_CHECK(sample->SetSampleTime(mixed_ * kTicksPerSecond / AudioTimeline::kRate));
        LUNA_CHECK(sample->SetSampleDuration(count * kTicksPerSecond / AudioTimeline::kRate));
        LUNA_CHECK(encoder_->submit(sample.Get()));
        LUNA_CHECK(flushEncoder());
        mixed_ += count;
    }
    return S_OK;
}

HRESULT AudioRecorder::flushEncoder() {
    for (;;) {
        ComPtr<IMFSample> packet;
        const HRESULT hr = encoder_->next(&packet);
        if (hr != S_OK) return FAILED(hr) ? hr : S_OK;
        LUNA_CHECK(writer_->writeAudio(packet.Get()));
    }
}

}  // namespace luna
