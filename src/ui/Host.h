#pragma once
#include <vector>

#include "audio/AudioLevels.h"
#include "capture/Displays.h"
#include "recording/RecordingSession.h"
#include "settings/Settings.h"

namespace luna::ui {

// What the interface needs from the application.
class Host {
public:
    virtual const RecordingSession& session() const = 0;
    virtual const Settings& settings() const = 0;
    virtual uint32_t audioAvailable() const = 0;  // AudioAvailability bits
    virtual bool lastRecordingFailed() const = 0;
    virtual bool startShortcut() const = 0;       // Ctrl+Alt+R belongs to Luna
    virtual bool pauseShortcut() const = 0;

    virtual void toggleRecording() = 0;
    virtual void togglePause() = 0;
    virtual void openRecordings() = 0;
    virtual void showRecording() = 0;  // the last one, selected in its folder
    // A finished recording waits for the user to save or discard it. Until then it
    // is already a complete file in the recordings folder, so it cannot get lost.
    virtual bool undecided() const = 0;
    virtual void saveRecording() = 0;  // always asks Windows' save window where to
    // Offers to undo for a few seconds, then moves the file to the Recycle Bin.
    virtual void discardRecording() = 0;
    virtual void undoDiscard() = 0;
    virtual void showPanel(const RECT& beside, bool menu) = 0;
    virtual bool panelOpen() const = 0;
    virtual void panelChanged() = 0;  // it opened or began to close
    virtual void changeSettings(const Settings& settings) = 0;
    virtual void requestExit() = 0;

protected:
    ~Host() = default;
};

inline bool isPaused(State s) { return s == State::Pausing || s == State::Paused; }
inline bool isEnding(State s) { return s == State::Stopping || s == State::Finalizing; }

}  // namespace luna::ui
