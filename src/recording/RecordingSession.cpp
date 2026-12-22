#include "recording/RecordingSession.h"

#include <mfapi.h>
#include <process.h>

#include <algorithm>

#include "audio/AudioRecorder.h"
#include "capture/ScreenCapture.h"
#include "encoding/BitrateGovernor.h"
#include "encoding/DetailPolicy.h"
#include "encoding/Encoders.h"
#include "encoding/KeyFramePolicy.h"
#include "recording/Fingerprint.h"
#include "encoding/RecordingWriter.h"
#include "platform/Diagnostics.h"
#include "recording/RecordingFile.h"

namespace luna {
namespace {

constexpr uint64_t kMinimumFreeToStart = 200ull << 20;
constexpr uint64_t kMinimumFreeToContinue = 50ull << 20;
constexpr Ticks kDiskCheckInterval = 5 * kTicksPerSecond;
// An unchanged screen is repeated at this rate so that players and the file
// writer always have current video next to the audio.
constexpr Ticks kHeartbeat = kTicksPerSecond;
// File timestamps have millisecond resolution.
constexpr Ticks kMinFrameSpacing = kTicksPerMs;
constexpr Ticks kDisplayLossDelay = 5 * kTicksPerSecond;

struct MediaFoundation {
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    ~MediaFoundation() {
        if (SUCCEEDED(hr)) MFShutdown();
    }
};

}  // namespace

// Everything that exists only while recording. Destroying it releases all
// capture devices, encoders and buffers.
class RecordingSession::Worker {
public:
    explicit Worker(RecordingSession& session)
        : s_(session),
          profile_(profileFor(session.request_.quality)),
          soundOnly_(session.request_.soundOnly),
          governor_(profile_.videoBitrate, profile_.fps),
          detail_(profile_.videoBitrate, profile_.fps),
          audio_(session.notify_, session.audioMessage_, session.levels_) {}

    void run() {
        HRESULT hr = open();
        if (FAILED(hr)) {
            if (writerOpened_) {
                writer_.finalize();
                file_.discard();
            }
            s_.result_ = {Outcome::StartFailed, hr, {}};
            return;
        }
        s_.post(State::Recording);
        hr = record();
        s_.post(State::Finalizing);
        save(hr);
    }

private:
    HRESULT open() {
        LUNA_CHECK(mf_.hr);
        // Ordinary waits end on a 15 ms grid, too coarse for even motion. Windows 10
        // before 1803 has only those.
        timer_.reset(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));
        if (!timer_) timer_.reset(CreateWaitableTimerW(nullptr, FALSE, nullptr));
        if (!timer_) return HRESULT_FROM_WIN32(GetLastError());
        diagnostics::memory(L"mf");
        LUNA_CHECK(file_.create(s_.request_.folder, soundOnly_ ? L".mp3" : L".wmv"));
        if (freeSpace(s_.request_.folder) < kMinimumFreeToStart) return HRESULT_FROM_WIN32(ERROR_DISK_FULL);
        if (soundOnly_) {
            LUNA_CHECK(audioEncoder_.open(profile_.soundBitrate, AudioEncoder::Format::Mp3));
            LUNA_CHECK(writer_.openMp3(file_.temporaryPath().c_str()));
        } else {
            LUNA_CHECK(openPicture());
        }
        writerOpened_ = true;
        LUNA_CHECK(audio_.open(&writer_, &audioEncoder_));
        diagnostics::memory(L"audio devices");
        beginSegment(nowTicks());
        return S_OK;
    }

    HRESULT openPicture() {
        LUNA_CHECK(screen_.open(s_.request_.display, profile_.maxSize));
        diagnostics::memory(L"screen");
        const SIZE size = screen_.outputSize();
        LUNA_CHECK(video_.open({static_cast<UINT32>(size.cx), static_cast<UINT32>(size.cy), profile_.fps,
                                profile_.videoBitrate}));
        diagnostics::memory(L"video encoder");
        LUNA_CHECK(audioEncoder_.open(profile_.audioBitrate));
        diagnostics::memory(L"audio encoder");
        const DWORD bytes = static_cast<DWORD>(size.cx * size.cy * 3 / 2);
        LUNA_CHECK(MFCreateMemoryBuffer(bytes, &frameBuffer_));
        LUNA_CHECK(frameBuffer_->SetCurrentLength(bytes));
        BYTE* pixels = nullptr;
        LUNA_CHECK(frameBuffer_->Lock(&pixels, nullptr, nullptr));
        screen_.clear(pixels);
        frameBuffer_->Unlock();
        LUNA_CHECK(MFCreateSample(&frame_));
        LUNA_CHECK(frame_->AddBuffer(frameBuffer_.Get()));
        diagnostics::memory(L"frame");
        LUNA_CHECK(writer_.open(file_.temporaryPath().c_str(), video_.outputType(), audioEncoder_.outputType()));
        diagnostics::memory(L"writer");
        return S_OK;
    }

    Ticks mediaTime(Ticks now) const { return segmentMedia_ + now - segmentStart_; }

    void beginSegment(Ticks now) {
        segmentStart_ = now;
        s_.segmentMedia_ = segmentMedia_;
        s_.segmentStart_ = now;
        audio_.begin(now, segmentMedia_);
        // The cut already shows a frame at this instant; frame times must increase.
        nextFrame_ = segmentMedia_ + (frames_ ? kTicksPerSecond / profile_.fps : 0);
    }

    HRESULT endSegment(Ticks when) {
        when = (std::max)(when, segmentStart_);
        const Ticks media = mediaTime(when);
        s_.segmentMedia_ = media;
        s_.segmentStart_ = 0;
        // Show the last picture right up to the cut.
        if (!soundOnly_ && media - lastFrame_ >= kMinFrameSpacing) LUNA_CHECK(encodeFrame(media));
        segmentMedia_ = media;
        return audio_.end(when);
    }

    HRESULT record() {
        for (;;) {
            if (const Ticks stop = s_.stopAt_) return endSegment(stop);
            if (s_.paused_) {
                LUNA_CHECK(endSegment(s_.pauseAt_));
                s_.post(State::Paused);
                while (s_.paused_ && !s_.stopAt_) WaitForSingleObject(s_.wake_.get(), INFINITE);
                if (s_.stopAt_) return S_OK;
                beginSegment(nowTicks());
                s_.post(State::Recording);
            }

            const Ticks now = mediaTime(nowTicks());
            if (now >= nextFrame_) LUNA_CHECK(captureFrame(now));
            LUNA_CHECK(audio_.error());
            if (now >= nextDiskCheck_) {
                nextDiskCheck_ = now + kDiskCheckInterval;
                s_.bytes_ = writer_.bytesWritten();
                if (freeSpace(s_.request_.folder) < kMinimumFreeToContinue) {
                    LUNA_CHECK(endSegment(nowTicks()));
                    return HRESULT_FROM_WIN32(ERROR_DISK_FULL);
                }
            }
            const Ticks wait = nextFrame_ - mediaTime(nowTicks());
            if (wait > 0) {
                LARGE_INTEGER due;
                due.QuadPart = -wait;  // relative
                SetWaitableTimer(timer_.get(), &due, 0, nullptr, nullptr, FALSE);
                const HANDLE events[] = {s_.wake_.get(), timer_.get()};
                WaitForMultipleObjects(2, events, FALSE, static_cast<DWORD>(wait / kTicksPerMs) + 100);
            }
        }
    }

    // Frames keep to an even rhythm: a late wake-up does not delay the ones after it.
    Ticks slot(Ticks now) const {
        return now >= nextFrame_ && now - nextFrame_ < kTicksPerSecond / profile_.fps ? nextFrame_ : now;
    }

    HRESULT captureFrame(Ticks now) {
        if (soundOnly_) {  // the audio thread does the work; only report the size
            s_.bytes_ = writer_.bytesWritten();
            nextFrame_ = now + kTicksPerSecond;
            return S_OK;
        }
        bool changed = screen_.poll();
        reportDisplay(now);
        if (changed) {
            BYTE* pixels = nullptr;
            LUNA_CHECK(frameBuffer_->Lock(&pixels, nullptr, nullptr));
            screen_.compose(pixels);
            const SIZE size = screen_.outputSize();
            const uint64_t picture = fingerprint(pixels, static_cast<size_t>(size.cx) * size.cy * 3 / 2);
            frameBuffer_->Unlock();
            changed = std::exchange(picture_, picture) != picture;
        }
        const bool sharpen = detail_.soft() && detail_.shouldSwitch(now, 0);
        if (changed || sharpen || now - lastFrame_ >= kHeartbeat) return encodeFrame(now, !changed);
        nextFrame_ = slot(now) + kTicksPerSecond / profile_.fps;
        return S_OK;
    }

    // Mode changes interrupt capture for a moment; only a lasting loss is reported.
    void reportDisplay(Ticks now) {
        if (!screen_.displayMissing()) {
            displaySeen_ = now;
            if (std::exchange(displayLost_, false)) PostMessageW(s_.notify_, s_.displayMessage_, TRUE, 0);
        } else if (!displayLost_ && now - displaySeen_ > kDisplayLossDelay) {
            displayLost_ = true;
            PostMessageW(s_.notify_, s_.displayMessage_, FALSE, 0);
        }
    }

    HRESULT encodeFrame(Ticks now, bool settled = false) {
        if (detail_.shouldSwitch(now, governor_.pressure())) {
            detail_.onSwitch();
            LUNA_CHECK(video_.setSoft(detail_.soft()));
        } else if (!detail_.soft() && keyFrames_.shouldRefresh(settled)) {
            LUNA_CHECK(video_.requestKeyFrame());
        }
        LUNA_CHECK(frame_->SetSampleTime(now));
        LUNA_CHECK(frame_->SetSampleDuration(kTicksPerSecond / profile_.fps));
        LUNA_CHECK(video_.submit(frame_.Get()));
        LUNA_CHECK(writeVideoPackets());
        nextFrame_ = governor_.onFrame(slot(now), std::exchange(frameBytes_, 0));
        lastFrame_ = now;
        if (++frames_ <= 2 || frames_ == 30) diagnostics::memory(L"frames");
        s_.bytes_ = writer_.bytesWritten();
        return S_OK;
    }

    HRESULT writeVideoPackets() {
        for (;;) {
            ComPtr<IMFSample> packet;
            const HRESULT hr = video_.next(&packet);
            if (hr != S_OK) return FAILED(hr) ? hr : S_OK;
            DWORD length = 0;
            packet->GetTotalLength(&length);
            frameBytes_ += length;
            const bool key = MFGetAttributeUINT32(packet.Get(), MFSampleExtension_CleanPoint, FALSE) != 0;
            LONGLONG time = 0;
            packet->GetSampleTime(&time);
            keyFrames_.onFrame(length, key);
            detail_.onFrame(time, length, key);
            LUNA_CHECK(writer_.writeVideo(packet.Get()));
        }
    }

    // Always tries to finalize, whatever ended the recording: a file with an
    // index and correct duration is worth far more than an aborted one.
    void save(HRESULT ended) {
        const bool diskFull = ended == HRESULT_FROM_WIN32(ERROR_DISK_FULL);
        HRESULT hr = diskFull ? S_OK : ended;
        audio_.end(nowTicks());  // no effect if the segment already ended
        if (!soundOnly_ && SUCCEEDED(video_.drain())) writeVideoPackets();
        audio_.finish();
        s_.bytes_ = writer_.bytesWritten();
        const HRESULT finalized = writer_.finalize();
        if (SUCCEEDED(hr)) hr = finalized;
        if (SUCCEEDED(hr) && !s_.bytes_) {
            file_.discard();
            s_.result_ = {Outcome::Empty, S_OK, {}};
            return;
        }
        if (SUCCEEDED(finalized)) {
            const HRESULT committed = file_.commit();
            if (SUCCEEDED(hr)) hr = committed;
        }
        const std::wstring& path = SUCCEEDED(finalized) ? file_.finalPath() : file_.temporaryPath();
        s_.result_ = {diskFull ? Outcome::DiskFull : FAILED(hr) ? Outcome::WriteFailed : Outcome::Saved, hr, path};
        diagnostics::log(L"saved hr=%08lx frames=%u duration=%.3f micGaps=%u path=%s", hr, frames_,
                         static_cast<double>(segmentMedia_) / kTicksPerSecond, audio_.gaps(), path.c_str());
    }

    RecordingSession& s_;
    const Profile& profile_;
    const bool soundOnly_;
    MediaFoundation mf_;
    RecordingFile file_;
    BitrateGovernor governor_;
    DetailPolicy detail_;
    UniqueHandle timer_;
    KeyFramePolicy keyFrames_;
    uint64_t picture_ = 0;  // fingerprint of the current picture
    ScreenCapture screen_;
    VideoEncoder video_;
    AudioEncoder audioEncoder_;
    ComPtr<IMFMediaBuffer> frameBuffer_;
    ComPtr<IMFSample> frame_;
    RecordingWriter writer_;
    AudioRecorder audio_;  // last: its thread uses the writer and encoder

    Ticks segmentStart_ = 0;
    Ticks segmentMedia_ = 0;
    Ticks nextFrame_ = 0;
    Ticks lastFrame_ = -kHeartbeat;
    Ticks nextDiskCheck_ = 0;
    uint32_t frameBytes_ = 0;
    uint32_t frames_ = 0;
    Ticks displaySeen_ = 0;
    bool displayLost_ = false;
    bool writerOpened_ = false;
};

RecordingSession::~RecordingSession() {
    if (!thread_) return;
    stop();
    waitUntilFinished(INFINITE);
}

unsigned __stdcall RecordingSession::threadEntry(void* self) {
    auto& session = *static_cast<RecordingSession*>(self);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        const std::unique_ptr<Worker> worker(new Worker(session));
        worker->run();
    }
    if (SUCCEEDED(com)) CoUninitialize();
    session.post(State::Idle);
    return 0;
}

HRESULT RecordingSession::start(const RecordingRequest& request) {
    if (active()) return S_FALSE;
    if (thread_) waitUntilFinished(INFINITE);
    if (!wake_) wake_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!wake_) return E_OUTOFMEMORY;
    request_ = request;
    result_ = {};
    stopAt_ = pauseAt_ = 0;
    paused_ = false;
    bytes_ = 0;
    levels_.microphone = levels_.system = 0;
    levels_.microphoneHeard = levels_.systemHeard = nowTicks();
    segmentStart_ = segmentMedia_ = 0;
    thread_.reset(reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, threadEntry, this, 0, nullptr)));
    if (!thread_) return E_OUTOFMEMORY;
    state_ = State::Starting;
    return S_OK;
}

void RecordingSession::stop() {
    if (!active() || state_ == State::Stopping || state_ == State::Finalizing) return;
    stopAt_ = nowTicks();
    SetEvent(wake_.get());
    state_ = State::Stopping;
}

void RecordingSession::pause() {
    if (state_ != State::Recording) return;
    pauseAt_ = nowTicks();
    paused_ = true;
    SetEvent(wake_.get());
    state_ = State::Pausing;
}

void RecordingSession::resume() {
    if (state_ != State::Paused) return;
    paused_ = false;
    SetEvent(wake_.get());
    state_ = State::Resuming;
}

void RecordingSession::onState(State reported) {
    // A stop command overrides progress reports that were already on their way.
    const bool ending = state_ == State::Stopping || state_ == State::Finalizing;
    if (ending && reported != State::Finalizing && reported != State::Idle) return;
    state_ = reported;
}

Ticks RecordingSession::duration() const {
    const Ticks start = segmentStart_;
    return segmentMedia_ + (start ? nowTicks() - start : 0);
}

void RecordingSession::waitUntilFinished(DWORD timeoutMs) {
    if (thread_ && WaitForSingleObject(thread_.get(), timeoutMs) == WAIT_OBJECT_0) thread_.reset();
}

}  // namespace luna
