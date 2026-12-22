#pragma once
#include <atomic>

#include "audio/AudioLevels.h"
#include "audio/AudioSource.h"
#include "encoding/Encoders.h"
#include "encoding/RecordingWriter.h"
#include "platform/Common.h"

namespace luna {

enum AudioAvailability : uint32_t { kNoAudio = 0, kMicrophone = 1, kSystemAudio = 2, kAllAudio = 3 };

// Captures, mixes and encodes the microphone and system audio on its own
// high-priority thread. Recording time is supplied by the caller so that pauses
// are cut out of audio and video at exactly the same instant.
class AudioRecorder {
public:
    // Posts `message` with an AudioAvailability in wParam whenever it changes.
    AudioRecorder(HWND notify, UINT message, AudioLevels& levels) : notify_(notify), message_(message), levels_(levels) {}
    ~AudioRecorder();

    HRESULT open(RecordingWriter* writer, AudioEncoder* encoder);
    // Media time `media` corresponds to system time `when`.
    void begin(Ticks when, Ticks media);
    // Records up to system time `when`, then stops the devices.
    HRESULT end(Ticks when);
    // Encodes the remaining audio after end().
    HRESULT finish();

    HRESULT error() const { return error_.load(); }
    uint32_t gaps() const { return microphone_.timeline.gaps() + system_.timeline.gaps(); }

private:
    class DeviceEvents;
    enum class Command { None, Begin, End, Quit };

    static unsigned __stdcall threadEntry(void* self);
    void run();
    void send(Command command);
    void connect(uint32_t reopen);
    void pump();
    HRESULT mixUntil(int64_t position);
    HRESULT flushEncoder();

    HWND notify_;
    UINT message_;
    AudioLevels& levels_;
    RecordingWriter* writer_ = nullptr;
    AudioEncoder* encoder_ = nullptr;

    UniqueHandle thread_;
    UniqueHandle wake_;
    UniqueHandle done_;
    std::atomic<Command> command_{Command::None};
    Ticks commandTime_ = 0;
    Ticks commandMedia_ = 0;
    std::atomic<HRESULT> error_{S_OK};
    std::atomic<uint32_t> devicesChanged_{0};  // AudioAvailability bits

    ComPtr<IMMDeviceEnumerator> enumerator_;
    AudioSource microphone_{AudioSource::Kind::Microphone};
    AudioSource system_{AudioSource::Kind::System};
    AutoGain microphoneGain_{4.0f};
    AutoGain systemGain_{2.0f};
    float limiter_ = 1;
    bool active_ = false;
    Ticks segmentStart_ = 0;
    int64_t segmentPosition_ = 0;
    int64_t mixed_ = 0;  // samples encoded so far
    uint32_t availability_ = UINT32_MAX;
    Ticks retryAt_ = 0;
};

}  // namespace luna
