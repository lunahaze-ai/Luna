#pragma once
#include <optional>
#include <string>
#include <vector>

#include "app/SaveDialog.h"
#include "capture/Displays.h"
#include "platform/Common.h"
#include "recording/RecordingSession.h"
#include "settings/Settings.h"
#include "tray/TrayIcon.h"
#include "ui/ControlPanel.h"
#include "ui/Host.h"
#include "ui/StatusOverlay.h"

namespace luna {

// Owns the hidden window that receives tray, hotkey and lifecycle messages and
// translates them into recording commands.
class Application final : private ui::Host {
public:
    static constexpr wchar_t kWindowClass[] = L"LunaTrayWindow";

    // Shortcut conflicts are only mentioned when the user started Luna by hand.
    HRESULT create(HINSTANCE instance, bool startedByHand, bool updated);
    int run();
    // Broadcast by a second instance before it exits.
    static UINT alreadyRunningMessage();

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

    void registerHotkeys(bool announce);
    // ui::Host
    const RecordingSession& session() const override { return *session_; }
    const Settings& settings() const override { return settings_; }
    uint32_t audioAvailable() const override { return audio_; }
    bool lastRecordingFailed() const override { return failed_; }
    bool startShortcut() const override { return startKey_; }
    bool pauseShortcut() const override { return pauseKey_; }
    void toggleRecording() override;
    void togglePause() override;
    void openRecordings() override;
    void showRecording() override;
    bool undecided() const override;
    void saveRecording() override;
    void discardRecording() override;
    void undoDiscard() override;
    void changeSettings(const Settings& settings) override;
    void showPanel(const RECT& beside, bool menu) override {
        panel_.open(beside, menu ? ui::ControlPanel::Page::Menu : ui::ControlPanel::Page::Home);
    }
    bool panelOpen() const override { return panel_.isOpen(); }
    void panelChanged() override { overlay_.refresh(); }
    void requestExit() override;

    void openPanel(ui::ControlPanel::Page page);
    // Prefers Luna's private message; falls back to a Windows notification.
    void notify(ui::Light light, const std::wstring& title, const std::wstring& text,
                ui::StatusOverlay::Offer offer = ui::StatusOverlay::Offer::None);
    void onRecordingState(State reported);
    void onRecordingFinished();
    void onAudioAvailability(uint32_t available);
    void onPower(WPARAM event);
    void resumeAfterSleep();
    void finishDiscard();
    void decide(const std::wstring& path);
    void leaveWhenDone();
    void scheduleUpdate(UINT milliseconds);
    void onUpdateTimer();
    void updatePresentation();
    void updateStatus();
    // The monitor to record; empty for the entire desktop.
    std::wstring resolveDisplay();

    HWND window_ = nullptr;
    UINT taskbarCreated_ = 0;
    std::optional<TrayIcon> tray_;
    ui::StatusOverlay overlay_{*this};
    ui::ControlPanel panel_{*this};
    std::optional<RecordingSession> session_;
    Settings settings_;
    std::wstring lastRecording_;  // what "Show" points at
    std::wstring undecided_;      // waits for Save or Discard
    SaveDialog saveDialog_;
    bool saving_ = false;         // from the save window until the file has moved
    std::wstring discarded_;  // still in its folder until the offer to undo ends
    uint32_t audio_ = 3;
    bool startKey_ = false;
    bool pauseKey_ = false;
    bool pausedBySleep_ = false;
    bool awake_ = true;
    bool exitWhenIdle_ = false;
    DWORD update_ = 0;     // the version waiting to be installed
    bool failed_ = false;  // the last recording ended with an error
};

}  // namespace luna
