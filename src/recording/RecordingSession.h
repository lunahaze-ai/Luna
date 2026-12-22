#pragma once
#include <atomic>
#include <string>

#include "audio/AudioLevels.h"
#include "platform/Common.h"
#include "recording/Profile.h"

namespace luna {

enum class State { Idle, Starting, Recording, Pausing, Paused, Resuming, Stopping, Finalizing };

struct RecordingRequest {
    std::wstring folder;
    std::wstring display;  // device name; empty records the entire desktop
    Quality quality = Quality::Compact;
    bool soundOnly = false;  // no picture; the result is an .mp3 file
};

// Why a recording ended without the user asking for it, or failed to save.
// Empty: sound only, stopped before there was any; no file is left.
enum class Outcome { Saved, Empty, StartFailed, WriteFailed, DiskFull };

struct RecordingResult {
    Outcome outcome = Outcome::Saved;
    HRESULT error = S_OK;
    std::wstring path;  // the recording, or the preserved incomplete file; may be empty
};

// Runs one recording at a time on a worker thread. All methods are called from
// the UI thread and return immediately; progress is posted to the UI window.
class RecordingSession {
public:
    // wParam of stateMessage is the new State. When Idle is reported, result()
    // describes the finished recording. wParam of displayMessage is FALSE when
    // the recorded display disappears and TRUE when it is back.
    RecordingSession(HWND notify, UINT stateMessage, UINT audioMessage, UINT displayMessage)
        : notify_(notify), stateMessage_(stateMessage), audioMessage_(audioMessage), displayMessage_(displayMessage) {}
    ~RecordingSession();

    HRESULT start(const RecordingRequest& request);
    void stop();
    void pause();
    void resume();

    // Handles stateMessage; must be called for each one, in order.
    void onState(State state);

    State state() const { return state_; }
    bool active() const { return state_ != State::Idle; }
    const RecordingResult& result() const { return result_; }
    bool soundOnly() const { return request_.soundOnly; }  // the current or last recording
    Ticks duration() const;
    const AudioLevels& levels() const { return levels_; }
    uint64_t bytes() const { return bytes_.load(std::memory_order_relaxed); }
    // Blocks until the worker has saved the file. For shutdown only.
    void waitUntilFinished(DWORD timeoutMs);

private:
    class Worker;

    static unsigned __stdcall threadEntry(void* self);
    void post(State state) { PostMessageW(notify_, stateMessage_, static_cast<WPARAM>(state), 0); }

    HWND notify_;
    UINT stateMessage_;
    UINT audioMessage_;
    UINT displayMessage_;

    // UI thread only.
    State state_ = State::Idle;

    // Written by the UI thread before the worker starts, or by the worker before
    // it reports Idle.
    RecordingRequest request_;
    RecordingResult result_;

    // Shared while recording.
    UniqueHandle thread_;
    UniqueHandle wake_;
    std::atomic<Ticks> stopAt_{0};      // system time of the stop command
    std::atomic<Ticks> pauseAt_{0};     // system time of the pause command
    std::atomic<bool> paused_{false};   // desired state
    std::atomic<uint64_t> bytes_{0};
    AudioLevels levels_;
    std::atomic<Ticks> segmentStart_{0};  // 0 while paused
    std::atomic<Ticks> segmentMedia_{0};
};

}  // namespace luna
