#include "app/Application.h"

#include <shlobj.h>
#include <shlwapi.h>

#include "../../resources/resource.h"
#include "audio/AudioRecorder.h"
#include "recording/RecordingFile.h"
#include "update/Update.h"

namespace luna {
namespace {

enum Message : UINT {
    kTrayMessage = WM_APP + 1,
    kStateMessage,
    kAudioMessage,
    kDisplayMessage,
    kSaveMessage,
    kUpdateMessage,
};

enum Hotkey : int { kStartKey = 1, kPauseKey = 2 };
constexpr UINT_PTR kStatusTimer = 1;
constexpr UINT_PTR kDiscardTimer = 2;
constexpr UINT_PTR kUpdateTimer = 3;
constexpr UINT kFirstCheck = 15 * 1000;  // leaves the start of Windows alone
constexpr UINT kNextCheck = 60 * 60 * 1000;
constexpr UINT kUntilIdle = 5 * 1000;
constexpr DWORD kAway = 10 * 1000;  // long enough not to be in the middle of something

std::wstring describe(HRESULT error) {
    wchar_t text[256] = L"";
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, static_cast<DWORD>(error), 0,
                   text, ARRAYSIZE(text), nullptr);
    wchar_t code[24];
    swprintf_s(code, L" (0x%08lX)", static_cast<unsigned long>(error));
    std::wstring result(text);
    while (!result.empty() && result.back() <= L' ') result.pop_back();
    return result + code;
}

// Nobody has touched the mouse or keyboard for a moment.
bool away() {
    LASTINPUTINFO input{sizeof(input)};
    return GetLastInputInfo(&input) && GetTickCount() - input.dwTime >= kAway;
}

std::wstring fileName(const std::wstring& path) { return path.substr(path.find_last_of(L'\\') + 1); }

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

}  // namespace

UINT Application::alreadyRunningMessage() {
    static const UINT message = RegisterWindowMessageW(L"LunaAlreadyRunning");
    return message;
}

HRESULT Application::create(HINSTANCE instance, bool startedByHand) {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = kWindowClass;
    if (!RegisterClassExW(&windowClass)) return HRESULT_FROM_WIN32(GetLastError());
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    settings_ = loadSettings();

    // A real top-level window, never shown: message-only windows do not receive
    // the TaskbarCreated, power and shutdown broadcasts.
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW, kWindowClass, L"Luna", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance,
                              this);
    if (!window_) return HRESULT_FROM_WIN32(GetLastError());
    session_.emplace(window_, kStateMessage, kAudioMessage, kDisplayMessage);
    tray_.emplace(window_, kTrayMessage);
    updatePresentation();
    tray_->show();
    registerHotkeys(startedByHand);
    scheduleUpdate(kFirstCheck);
    return S_OK;
}

int Application::run() {
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (panel_.translate(message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}

LRESULT CALLBACK Application::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
    }
    auto* self = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->session_) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}

LRESULT Application::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_HOTKEY:
            wParam == kStartKey ? toggleRecording() : togglePause();
            return 0;
        case kTrayMessage:
            switch (LOWORD(lParam)) {
                case NIN_SELECT:
                case NIN_KEYSELECT:
                    // The click that closes the panel must not open it again.
                    if (!panel_.justClosed()) openPanel(ui::ControlPanel::Page::Home);
                    break;
                case WM_CONTEXTMENU:
                    openPanel(ui::ControlPanel::Page::Menu);
                    break;
                case NIN_BALLOONUSERCLICK:
                    openRecordings();
                    break;
            }
            return 0;
        case kStateMessage:
            onRecordingState(static_cast<State>(wParam));
            return 0;
        case kAudioMessage:
            onAudioAvailability(static_cast<uint32_t>(wParam));
            return 0;
        case kDisplayMessage:
            if (wParam) {
                notify(ui::Light::Recording, L"Display available again", L"Luna is recording the screen again.");
            } else {
                notify(ui::Light::Problem, L"Display unavailable", L"Still recording sound. The picture returns with the display.");
            }
            return 0;
        case kSaveMessage:
            saveRecording();
            return 0;
        case kUpdateMessage:
            update_ = static_cast<DWORD>(wParam);
            if (update_) onUpdateTimer();
            return 0;
        case WM_TIMER:
            if (wParam == kUpdateTimer) {
                onUpdateTimer();
                return 0;
            }
            if (wParam == kDiscardTimer) {
                if (!overlay_.offers(ui::StatusOverlay::Offer::Undo)) finishDiscard();
                return 0;
            }
            updateStatus();
            return 0;
        case WM_POWERBROADCAST:
            onPower(wParam);
            return TRUE;
        case WM_DPICHANGED:
            tray_->show();
            return 0;
        case WM_QUERYENDSESSION:
            if (session_->active()) ShutdownBlockReasonCreate(window_, L"Saving the recording");
            return TRUE;
        case WM_ENDSESSION:
            if (wParam && session_->active()) {
                session_->stop();
                session_->waitUntilFinished(20'000);
            }
            ShutdownBlockReasonDestroy(window_);
            return 0;
        case WM_CLOSE:
            requestExit();
            return 0;
        case WM_DESTROY:
            finishDiscard();
            PostQuitMessage(0);
            return 0;
    }
    if (message == taskbarCreated_) {
        tray_->show();
        return 0;
    }
    if (message == alreadyRunningMessage()) {
        openPanel(ui::ControlPanel::Page::Home);  // Luna was started again
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

void Application::registerHotkeys(bool announce) {
    constexpr UINT kModifiers = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    startKey_ = RegisterHotKey(window_, kStartKey, kModifiers, 'R') != FALSE;
    pauseKey_ = RegisterHotKey(window_, kPauseKey, kModifiers, 'P') != FALSE;
    if (!announce || (startKey_ && pauseKey_)) return;
    const wchar_t* keys = startKey_ ? L"Ctrl+Alt+P is" : pauseKey_ ? L"Ctrl+Alt+R is" : L"Ctrl+Alt+R and Ctrl+Alt+P are";
    notify(ui::Light::Problem, std::wstring(keys) + L" taken by another app", L"Use Luna's icon next to the clock instead.");
}

void Application::toggleRecording() {
    if (session_->active()) {
        session_->stop();
    } else if (!exitWhenIdle_) {
        failed_ = false;
        pausedBySleep_ = false;
        audio_ = kAllAudio;
        undecided_.clear();  // stays where it is, in the recordings folder
        const HRESULT hr = session_->start({settings_.folder, resolveDisplay(), settings_.quality, settings_.soundOnly});
        if (FAILED(hr)) {
            failed_ = true;
            notify(ui::Light::Problem, L"Recording could not start", describe(hr));
        }
    }
    updatePresentation();
}

void Application::togglePause() {
    pausedBySleep_ = false;
    session_->state() == State::Paused ? session_->resume() : session_->pause();
    updatePresentation();
}

std::wstring Application::resolveDisplay() {
    const std::vector<Display> displays = enumerateDisplays();
    overlay_.setAnchor({});  // the primary display contains the origin
    if (settings_.screen == Settings::kEntireDesktop && displays.size() > 1) return {};
    const Display* primary = nullptr;
    for (const Display& d : displays) {
        if (d.primary) primary = &d;
        if (!d.stableId.empty() && d.stableId == settings_.screen) {
            overlay_.setAnchor({d.rect.left, d.rect.top});
            return d.deviceName;
        }
    }
    // With a single monitor there was nothing to choose, so nothing is missing.
    if (!settings_.soundOnly && settings_.screen != Settings::kPrimaryScreen && displays.size() > 1)
        notify(ui::Light::Problem, L"Your chosen screen is not connected", L"Recording the main screen instead.");
    return primary ? primary->deviceName : std::wstring();
}

void Application::onRecordingState(State reported) {
    session_->onState(reported);
    if (session_->state() == State::Idle) onRecordingFinished();
    resumeAfterSleep();
    updatePresentation();
    leaveWhenDone();
}

void Application::onRecordingFinished() {
    session_->waitUntilFinished(INFINITE);  // the thread is past its last message
    const RecordingResult& result = session_->result();
    failed_ = result.outcome != Outcome::Saved && result.outcome != Outcome::Empty;
    if (!result.path.empty()) lastRecording_ = result.path;
    switch (result.outcome) {
        case Outcome::Saved:
            decide(result.path);
            break;
        case Outcome::Empty:
            notify(ui::Light::Ready, L"Nothing was recorded", L"It was stopped before the sound began.");
            break;
        case Outcome::StartFailed:
            notify(ui::Light::Problem, L"Recording could not start", describe(result.error));
            break;
        case Outcome::DiskFull:
            notify(ui::Light::Problem, L"Recording stopped: the disk is almost full", L"Everything up to now is kept.",
                   ui::StatusOverlay::Offer::Show);
            undecided_ = result.path;  // asked once the message is gone
            break;
        case Outcome::WriteFailed:
            notify(ui::Light::Problem, L"Recording stopped. What was recorded is kept.", describe(result.error),
                   ui::StatusOverlay::Offer::Show);
            break;
    }
}

void Application::onAudioAvailability(uint32_t available) {
    const uint32_t previous = std::exchange(audio_, available);
    if (available == kAllAudio) {
        if (previous != kAllAudio) notify(ui::Light::Recording, L"Sound is back", L"Recording your microphone and computer sound.");
    } else if (available == kNoAudio) {
        notify(ui::Light::Problem, L"No sound is being recorded", L"Windows has no microphone and no playback device.");
    } else if (available == kMicrophone) {
        notify(ui::Light::Problem, L"Computer sound is not being recorded", L"No playback device found. Your microphone is still on.");
    } else {
        notify(ui::Light::Problem, L"Your microphone is not being recorded",
               L"Connect one, or allow access in Windows privacy settings.");
    }
}

void Application::onPower(WPARAM event) {
    if (event == PBT_APMSUSPEND && session_->state() == State::Recording) {
        pausedBySleep_ = true;
        awake_ = false;
        session_->pause();
    } else if (event == PBT_APMRESUMEAUTOMATIC) {
        awake_ = true;
        resumeAfterSleep();
    } else {
        return;
    }
    updatePresentation();
}

// The system may sleep before the pause has been confirmed, so this runs both on
// wake-up and when the paused state is reported.
void Application::resumeAfterSleep() {
    if (!pausedBySleep_ || !awake_ || session_->state() != State::Paused) return;
    pausedBySleep_ = false;
    session_->resume();
}

void Application::updatePresentation() {
    int icon = failed_ ? IDI_FAILED : IDI_READY;
    bool timer = false;
    switch (session_->state()) {
        case State::Idle:
            break;
        case State::Starting:
        case State::Recording:
        case State::Resuming:
            icon = IDI_RECORDING;
            timer = true;
            break;
        case State::Pausing:
        case State::Paused:
            icon = IDI_PAUSED;
            break;
        case State::Stopping:
        case State::Finalizing:
            icon = IDI_SAVING;
            break;
    }
    tray_->setIcon(icon);
    updateStatus();
    if (timer) {
        SetCoalescableTimer(window_, kStatusTimer, 1000, nullptr, 200);
    } else {
        KillTimer(window_, kStatusTimer);
    }
    overlay_.refresh();
    panel_.refresh();
}

void Application::updateStatus() {
    std::wstring text = L"Luna \u2014 ";
    switch (session_->state()) {
        case State::Idle:
            text += failed_ ? L"Last recording had an error" : settings_.soundOnly ? L"Ready to record sound only" : L"Ready";
            break;
        case State::Starting:
        case State::Recording:
        case State::Resuming:
            text += (session_->soundOnly() ? L"Recording sound only\n" : L"Recording\n") + ui::formatClock(session_->duration()) + L" \u2022 " + ui::formatSize(session_->bytes());
            if (audio_ != kAllAudio)
                text += audio_ == kNoAudio ? L"\nNo audio" : audio_ == kMicrophone ? L"\nNo system audio" : L"\nNo microphone";
            break;
        case State::Pausing:
        case State::Paused:
            text += L"Paused\n" + ui::formatClock(session_->duration());
            break;
        case State::Stopping:
        case State::Finalizing:
            text += L"Saving recording";
            break;
    }
    tray_->setTooltip(text);
}

void Application::openRecordings() {
    createFolders(settings_.folder);
    ShellExecuteW(nullptr, L"open", settings_.folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void Application::showRecording() {
    PIDLIST_ABSOLUTE item = nullptr;
    if (!exists(lastRecording_) || FAILED(SHParseDisplayName(lastRecording_.c_str(), nullptr, &item, 0, nullptr))) {
        openRecordings();
        return;
    }
    SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
    CoTaskMemFree(item);
}

bool Application::undecided() const { return !undecided_.empty() && !saving_ && exists(undecided_); }

// Asks whether to keep the finished recording at `path`.
void Application::decide(const std::wstring& path) {
    undecided_ = path;
    if (exitWhenIdle_) return;
    overlay_.dismiss();  // the question matters more than an older message
    overlay_.refresh();
    // Where Luna cannot ask privately, the save window does; cancelling it keeps the
    // file in the recordings folder.
    if (!overlay_.visible()) PostMessageW(window_, kSaveMessage, 0, 0);
}

void Application::saveRecording() {
    if (!undecided()) return;
    const std::wstring path = undecided_;
    saving_ = true;
    overlay_.refresh();
    // The window opens centred over its owner, which is invisible: put that on the
    // monitor where the question was.
    const RECT area = overlay_.workArea();
    SetWindowPos(window_, nullptr, (area.left + area.right) / 2, (area.top + area.bottom) / 2, 0, 0, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
    SetForegroundWindow(window_);
    std::wstring target;
    HRESULT hr = saveDialog_.ask(window_, path, target);
    if (SUCCEEDED(hr)) hr = moveRecording(window_, path, target);
    saving_ = false;

    // Meanwhile another recording may have started, and even ended.
    if (SUCCEEDED(hr)) {
        if (undecided_ == path) undecided_.clear();
        if (lastRecording_ == path) lastRecording_ = target;
        if (settings_.notifyOnSave && !exitWhenIdle_) notify(ui::Light::Saved, L"Saved", fileName(target), ui::StatusOverlay::Offer::Show);
    } else if (hr != HRESULT_FROM_WIN32(ERROR_CANCELLED) && !exitWhenIdle_) {
        notify(ui::Light::Problem, L"The recording could not be saved there", describe(hr));
    }
    overlay_.refresh();
    panel_.refresh();
    leaveWhenDone();
}

void Application::discardRecording() {
    if (!undecided()) return;
    finishDiscard();  // an earlier one
    discarded_ = std::exchange(undecided_, {});
    if (overlay_.notify(ui::Light::Ready, L"Recording discarded", {}, ui::StatusOverlay::Offer::Undo)) {
        SetTimer(window_, kDiscardTimer, 500, nullptr);
    } else {
        finishDiscard();
        tray_->notify(L"Recording discarded", L"It is in the Recycle Bin.", false);
    }
    panel_.refresh();
}

void Application::undoDiscard() {
    if (discarded_.empty()) return;
    KillTimer(window_, kDiscardTimer);
    const std::wstring path = std::exchange(discarded_, {});
    if (undecided_.empty() && !session_->active()) {
        decide(path);  // back to the question
        panel_.refresh();
    } else {
        notify(ui::Light::Saved, L"Kept", fileName(path));
    }
}

void Application::finishDiscard() {
    if (discarded_.empty()) return;
    KillTimer(window_, kDiscardTimer);
    const std::wstring path = std::exchange(discarded_, {});
    if (SUCCEEDED(recycle(path))) return;
    lastRecording_ = path;
    if (!exitWhenIdle_)
        notify(ui::Light::Problem, L"The recording could not be discarded", L"It is probably open in another app.", ui::StatusOverlay::Offer::Show);
}

void Application::changeSettings(const Settings& settings) {
    if (settings.autoUpdate && !settings_.autoUpdate) scheduleUpdate(1000);
    settings_ = settings;
    if (!saveSettings(settings_)) notify(ui::Light::Problem, L"Settings were not saved", L"Luna.ini could not be written.");
    updateStatus();
    overlay_.refresh();
}

void Application::openPanel(ui::ControlPanel::Page page) { panel_.open(tray_->rect(), page); }

void Application::notify(ui::Light light, const std::wstring& title, const std::wstring& text,
                         ui::StatusOverlay::Offer offer) {
    if (!overlay_.notify(light, title, text, offer)) tray_->notify(title, text, light == ui::Light::Problem);
}

void Application::requestExit() {
    exitWhenIdle_ = true;
    if (session_->active()) {
        session_->stop();
        updatePresentation();
    }
    saveDialog_.cancel();  // the recording stays in the recordings folder
    leaveWhenDone();
}

void Application::scheduleUpdate(UINT milliseconds) {
    if (update::available()) SetCoalescableTimer(window_, kUpdateTimer, milliseconds, nullptr, milliseconds / 10);
}

// Looks for an update, or installs the one that is ready as soon as Luna is not
// being used: no recording, no open question or message, no open window.
void Application::onUpdateTimer() {
    update::removeOld();
    if (!settings_.autoUpdate || exitWhenIdle_) {
        update_ = 0;
        KillTimer(window_, kUpdateTimer);
        return;
    }
    if (!update_) {
        scheduleUpdate(kNextCheck);
        update::check(window_, kUpdateMessage);
        return;
    }
    if (session_->active() || undecided() || saving_ || !discarded_.empty() || panel_.isOpen() || overlay_.visible() || !away()) {
        scheduleUpdate(kUntilIdle);
    } else if (update::install(std::exchange(update_, 0))) {
        requestExit();
    } else {
        scheduleUpdate(kNextCheck);
    }
}

void Application::leaveWhenDone() {
    if (exitWhenIdle_ && !saving_ && !session_->active()) DestroyWindow(window_);
}

}  // namespace luna
