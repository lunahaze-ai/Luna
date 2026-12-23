#include "ui/ControlPanel.h"

#include <commctrl.h>
#include <shobjidl.h>

#include "../../resources/resource.h"
#include "audio/AudioRecorder.h"
#include "recording/RecordingFile.h"

namespace luna::ui {
namespace {

constexpr wchar_t kClass[] = L"LunaControlPanel";
constexpr UINT_PTR kTimer = 1;

// Sizes in 96-DPI units.
constexpr float kShadow = 18;  // room around the sheet
constexpr float kSheet = 280;  // its width
constexpr float kEdge = 12;    // to the taskbar and the screen edge
constexpr float kPad = 8;      // inside the sheet
constexpr float kRow = 34;
constexpr float kButton = 34;
constexpr float kLine = 26;    // text without a control
constexpr float kGap = 6;
constexpr float kDivider = 13;
constexpr float kRound = 8;    // corners of the sheet
constexpr float kSoft = 4;     // corners of what is in it
constexpr float kText = 13;
constexpr float kSmall = 12;
constexpr float kWidth = kSheet + 2 * kShadow;
constexpr float kX = kShadow + kPad;
constexpr float kInner = kSheet - 2 * kPad;

enum Id : int {
    kStart = 100,
    kPause,
    kStop,
    kBack,
    kScreen,
    kQuality,
    kOpen,
    kSettings,
    kQuit,
    kFolder,
    kStartup,
    kFloating,
    kNotify,
    kUpdate,
    kSave,
    kDiscard,
    kQualityFirst = 120,
    kSound = 129,
    kDesktop = 130,
    kDisplayFirst = 131,
};

struct QualityText {
    const wchar_t* purpose;
    const wchar_t* format;
    const wchar_t* size;
};

// Sizes are the measured range from a still screen to mixed use (docs/PERFORMANCE.md).
constexpr QualityText kQualityText[] = {
    {L"for mostly still screens", L"540p \u00B7 10 fps", L"Smallest \u00B7 10\u201355 MB per hour"},
    {L"for meetings and tutorials", L"720p \u00B7 20 fps", L"Balanced \u00B7 15\u2013135 MB per hour"},
    {L"for smooth motion and small text", L"1080p \u00B7 30 fps", L"Smoothest \u00B7 25\u2013400 MB per hour"},
};

// The .mp3 files of a sound-only recording have a constant size.
constexpr QualityText kSoundText[] = {
    {L"for speech", L"48 kbps", L"Smallest \u00B7 21 MB per hour"},
    {L"for calls and interviews", L"64 kbps", L"Balanced \u00B7 28 MB per hour"},
    {L"for music as well", L"96 kbps", L"Fullest \u00B7 41 MB per hour"},
};
const QualityText& qualityText(bool soundOnly, int quality) { return (soundOnly ? kSoundText : kQualityText)[quality]; }

bool isActive(State s) { return s != State::Idle; }
bool isQuality(int id) { return id >= kQualityFirst && id < kQualityFirst + 3; }

}  // namespace

// ------------------------------------------------------------------ lifetime

void ControlPanel::open(const RECT& beside, Page page) {
    if (closing_) destroy();
    if (window_) {
        SetForegroundWindow(window_);
        if (page != page_) showPage(page);
        return;
    }
    beside_ = beside;
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(windowClass.hInstance, MAKEINTRESOURCEW(IDI_LUNA));
    windowClass.lpszClassName = kClass;
    RegisterClassW(&windowClass);  // fails harmlessly from the second time on
    window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kClass, L"Luna", WS_POPUP, beside.left,
                              beside.top, 1, 1, nullptr, nullptr, windowClass.hInstance, this);
    if (!window_) return;
    keepPrivate(window_);  // where this is impossible, the panel still has to work
    dpi_ = GetDpiForWindow(window_);
    graphics_.emplace();
    theme_ = Theme::panel();
    showFocus_ = false;
    page_ = page;
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromRect(&beside_, MONITOR_DEFAULTTONEAREST), &monitor);
    downwards_ = beside_.top + beside_.bottom < monitor.rcWork.top + monitor.rcWork.bottom;
    appear_.jump(0);
    appear_.set(1, theme_.motion ? 200 : 1);
    build(false);
    tick();
    ShowWindow(window_, SW_SHOW);
    SetForegroundWindow(window_);
    focusFirst();
    host_.panelChanged();
}

void ControlPanel::destroy() {
    if (!window_) return;
    controls_.clear();  // the windows go with their parent
    const HWND window = std::exchange(window_, nullptr);
    DestroyWindow(window);
    interval_ = 0;
    closing_ = false;
    surface_.reset();
    graphics_.reset();
}

void ControlPanel::close() {
    if (!window_ || closing_) return;
    closing_ = true;
    closedAt_ = nowTicks();
    appear_.set(0, theme_.motion ? 120 : 1);
    tick();
    host_.panelChanged();
}

void ControlPanel::refresh() {
    if (!isOpen()) return;
    const State state = host_.session().state();
    if (isActive(state) != isActive(builtFor_) || ((page_ == Page::Home || page_ == Page::Menu) && host_.undecided() != builtUndecided_)) {
        // The screen and quality are fixed while recording.
        if (isActive(state) && (page_ == Page::Screen || page_ == Page::Quality)) page_ = Page::Home;
        build(true);
    }
    for (const auto& c : controls_) {
        if (c->id == kPause) {
            const bool paused = isPaused(state) || state == State::Resuming;
            c->label = paused ? L"Resume" : L"Pause";
            c->symbol = paused ? L'\uE768' : L'\uE769';
            SetWindowTextW(c->window, c->label.c_str());
            EnableWindow(c->window, state == State::Recording || state == State::Paused);
        } else if (c->id == kStop) {
            EnableWindow(c->window, !isEnding(state));
        }
    }
    builtFor_ = state;
    tick();
}

void ControlPanel::showPage(Page page) {
    page_ = page;
    build(true);
    tick();
    focusFirst();
}

void ControlPanel::focusFirst() {
    if (!controls_.empty()) SetFocus(controls_.front()->window);
}

// -------------------------------------------------------------------- layout

RECT ControlPanel::pixels(gp::RectF box) const {
    const auto px = [this](float v) { return static_cast<LONG>(std::lround(v * dpi_ / 96)); };
    return {px(box.X), px(box.Y), px(box.GetRight()), px(box.GetBottom())};
}

ControlPanel::Control& ControlPanel::add(int id, Style style, DWORD type, gp::RectF box, const std::wstring& label,
                                         wchar_t symbol) {
    std::unique_ptr<Control> c(new Control);
    c->id = id;
    c->style = style;
    c->box = box;
    c->label = label;
    c->symbol = symbol;
    const RECT r = pixels(box);
    c->window = CreateWindowExW(0, L"BUTTON", label.c_str(), WS_CHILD | WS_VISIBLE | type, r.left, r.top, r.right - r.left,
                                r.bottom - r.top, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                GetModuleHandleW(nullptr), nullptr);
    SetWindowSubclass(c->window, controlProc, 1, reinterpret_cast<DWORD_PTR>(this));
    controls_.push_back(std::move(c));
    return *controls_.back();
}

// Rows form one group, so the arrow keys move through them as in a menu.
ControlPanel::Control& ControlPanel::row(int id, float y, const std::wstring& label, wchar_t symbol) {
    return add(id, Style::Row, BS_PUSHBUTTON | WS_TABSTOP | (controls_.empty() ? WS_GROUP : 0),
               {kX, y, kInner, kRow}, label, symbol);
}

void ControlPanel::check(Control& control) {
    SendMessageW(control.window, BM_SETCHECK, BST_CHECKED, 0);
    SetWindowLongPtrW(control.window, GWL_STYLE, GetWindowLongPtrW(control.window, GWL_STYLE) | WS_TABSTOP);
    control.on.jump(1);
}

float ControlPanel::measure() {
    const bool active = isActive(host_.session().state());
    const bool undecided = !active && host_.undecided();
    float height = 2 * kPad;
    switch (page_) {
        case Page::Home:
            height += active ? kRow + 2 * kLine + kGap + kButton : kButton + kGap + 2 * kRow;
            if (undecided) height += kLine + kButton + kDivider;
            if (!active && host_.lastRecordingFailed()) height += kLine;
            return height + kDivider + kRow;
        case Page::Menu:
            return height + (active || undecided ? (active ? 2 : 3) : 1) * kRow + 3 * kRow + 2 * kDivider;
        case Page::Screen:
            return height + kRow * (2 + displays_.size() + (displays_.size() > 1));
        case Page::Quality:
            return height + 4 * kRow + kLine;
        case Page::Settings:
            return height + 6 * kRow;
    }
    return height;
}

void ControlPanel::build(bool animate) {
    std::vector<std::unique_ptr<Control>> old;
    old.swap(controls_);
    const bool hadFocus = GetForegroundWindow() == window_;
    displays_ = enumerateDisplays();
    dividers_.clear();
    title_.clear();

    const float before = sheetNow_.value();
    sheetHeight_ = measure();
    const bool glide = animate && theme_.motion;
    glide ? sheetNow_.set(sheetHeight_, 180) : sheetNow_.jump(sheetHeight_);
    // The picture keeps the larger height until the next change; its unused part
    // is transparent and lets clicks through.
    height_ = 2 * kShadow + (glide ? (std::max)(before, sheetHeight_) : sheetHeight_);
    const float y = (downwards_ ? kShadow : height_ - kShadow - sheetHeight_) + kPad;

    switch (page_) {
        case Page::Home:
            buildHome(y);
            break;
        case Page::Menu:
            buildMenu(y);
            break;
        case Page::Screen:
            buildScreens(y);
            break;
        case Page::Quality:
            buildQualities(y);
            break;
        case Page::Settings:
            buildSettings(y);
            break;
    }
    builtFor_ = host_.session().state();
    builtUndecided_ = host_.undecided();
    if (hadFocus) focusFirst();
    for (const auto& c : old) DestroyWindow(c->window);
    if (glide) {
        content_.jump(0);
        content_.set(1, 180);
    }
}

float ControlPanel::divide(float y) {
    dividers_.push_back(y + kDivider / 2);
    return y + kDivider;
}

void ControlPanel::addPause(Style style, gp::RectF box) {
    const State state = host_.session().state();
    const bool paused = isPaused(state) || state == State::Resuming;
    Control& c = add(kPause, style, BS_PUSHBUTTON | WS_TABSTOP, box, paused ? L"Resume" : L"Pause", paused ? L'\uE768' : L'\uE769');
    EnableWindow(c.window, state == State::Recording || state == State::Paused);
}

// The one sheet for everyday use: record, what, how well.
void ControlPanel::buildHome(float y) {
    const DWORD button = BS_PUSHBUTTON | WS_TABSTOP;
    const float half = (kInner - kGap) / 2;
    bodyY_ = y;
    if (isActive(host_.session().state())) {
        y += kRow + 2 * kLine + kGap;
        Control& stop = add(kStop, Style::Primary, button | WS_GROUP, {kX + half + kGap, y, half, kButton}, L"Stop", L'\uE71A');
        SetWindowTextW(stop.window, L"Stop recording");
        EnableWindow(stop.window, !isEnding(host_.session().state()));
        addPause(Style::Button, {kX, y, half, kButton});
        y += kButton;
    } else {
        const bool undecided = host_.undecided();
        if (undecided) {
            y += kLine;
            Control& save = add(kSave, Style::Primary, button | WS_GROUP, {kX + half + kGap, y, half, kButton}, L"Save\u2026");
            SetWindowTextW(save.window, L"Save the last recording");
            Control& discard = add(kDiscard, Style::Button, button, {kX, y, half, kButton}, L"Discard");
            SetWindowTextW(discard.window, L"Discard the last recording");
            y = divide(y + kButton);
        }
        if (host_.lastRecordingFailed()) y += kLine;
        // Only one button at a time stands out.
        Control& start = add(kStart, undecided ? Style::Button : Style::Primary, button | WS_GROUP, {kX, y, kInner, kButton},
                             host_.settings().soundOnly ? L"Record sound" : L"Start recording", L'\uE7C8');
        if (host_.startShortcut()) start.detail = L"Ctrl+Alt+R";
        y += kButton + kGap;
        Control& source = row(kScreen, y, L"What to record", host_.settings().soundOnly ? L'\uE720' : L'\uE7F4');
        source.detail = screenName();
        source.opensPage = true;
        SetWindowTextW(source.window, (L"What to record, " + source.detail).c_str());
        y += kRow;
        Control& quality = row(kQuality, y, L"Quality", L'\uE9E9');
        quality.detail = profileFor(host_.settings().quality).name;
        quality.opensPage = true;
        SetWindowTextW(quality.window, (L"Quality, " + quality.detail).c_str());
        y += kRow;
    }
    y = divide(y);
    row(kOpen, y, L"Open recordings", L'\uE8B7').box.Width = kInner - kRow - kGap;
    const RECT open = pixels(controls_.back()->box);
    SetWindowPos(controls_.back()->window, nullptr, 0, 0, open.right - open.left, open.bottom - open.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    add(kSettings, Style::Icon, button, {kX + kInner - kRow, y, kRow, kRow}, L"Settings", L'\uE713');
}

void ControlPanel::buildMenu(float y) {
    if (isActive(host_.session().state())) {
        Control& stop = row(kStop, y, L"Stop recording", L'\uE71A');
        if (host_.startShortcut()) stop.detail = L"Ctrl+Alt+R";
        EnableWindow(stop.window, !isEnding(host_.session().state()));
        addPause(Style::Row, {kX, y + kRow, kInner, kRow});
        if (host_.pauseShortcut()) controls_.back()->detail = L"Ctrl+Alt+P";
        y += 2 * kRow;
    } else {
        Control& start = row(kStart, y, host_.settings().soundOnly ? L"Record sound" : L"Start recording", L'\uE7C8');
        if (host_.startShortcut()) start.detail = L"Ctrl+Alt+R";
        y += kRow;
        if (host_.undecided()) {
            row(kSave, y, L"Save last recording\u2026", L'\uE74E');
            row(kDiscard, y + kRow, L"Discard last recording", L'\uE74D');
            y += 2 * kRow;
        }
    }
    y = divide(y);
    row(kOpen, y, L"Open recordings", L'\uE8B7');
    row(kSettings, y + kRow, L"Settings", L'\uE713');
    y = divide(y + 2 * kRow);
    row(kQuit, y, L"Exit Luna", L'\uE7E8');
}

float ControlPanel::header(float y, const wchar_t* title) {
    title_ = title;
    bodyY_ = y;
    add(kBack, Style::Back, BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP, {kX, y, kInner, kRow}, L"Back");
    return y + kRow;
}

void ControlPanel::buildScreens(float y) {
    y = header(y, L"What to record");
    const auto choice = [&](int id, const std::wstring& label, const std::wstring& detail) {
        Control& c = add(id, Style::Choice, BS_AUTORADIOBUTTON | (id == kDisplayFirst ? WS_GROUP : 0),
                         {kX, y, kInner, kRow}, label);
        c.detail = detail;
        SetWindowTextW(c.window, (label + L", " + detail).c_str());
        if (id == chosenScreen()) check(c);
        y += kRow;
    };
    for (size_t i = 0; i < displays_.size(); ++i) {
        const RECT& r = displays_[i].rect;
        choice(kDisplayFirst + static_cast<int>(i), L"Display " + std::to_wstring(i + 1),
               displays_[i].primary ? L"Main" : std::to_wstring(r.right - r.left) + L" \u00D7 " + std::to_wstring(r.bottom - r.top));
    }
    if (displays_.size() > 1) choice(kDesktop, L"Entire desktop", L"All screens");
    choice(kSound, L"Sound only", L"MP3");
}

void ControlPanel::buildQualities(float y) {
    y = header(y, L"Quality");
    for (const Quality q : {Quality::Extreme, Quality::Compact, Quality::Clear}) {
        const int i = static_cast<int>(q);
        Control& c = add(kQualityFirst + i, Style::Choice, BS_AUTORADIOBUTTON | (i ? 0 : WS_GROUP),
                         {kX, y, kInner, kRow}, profileFor(q).name);
        const QualityText& text = qualityText(host_.settings().soundOnly, i);
        c.detail = text.format;
        SetWindowTextW(c.window, (c.label + L", " + text.purpose + L". " + c.detail + L". " + text.size).c_str());
        if (host_.settings().quality == q) check(c);
        y += kRow;
    }
}

void ControlPanel::buildSettings(float y) {
    const Settings& s = host_.settings();
    y = header(y, L"Settings");
    const auto toggle = [&](int id, const wchar_t* label, const wchar_t* spoken, bool on) {
        Control& c = add(id, Style::Switch, BS_AUTOCHECKBOX | WS_TABSTOP | WS_GROUP, {kX, y, kInner, kRow}, label);
        SetWindowTextW(c.window, spoken);
        if (on) check(c);
        y += kRow;
    };
    toggle(kFloating, L"Floating status", L"Floating status. Only you can see it", s.floatingStatus);
    toggle(kNotify, L"Notify when saved", L"Show a message when a recording is saved", s.notifyOnSave);
    toggle(kStartup, L"Start with Windows", L"Start with Windows", startsWithWindows());
    toggle(kUpdate, L"Update automatically", L"Update automatically", s.autoUpdate);
    Control& folder = add(kFolder, Style::Row, BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP, {kX, y, kInner, kRow}, L"Default folder");
    folder.detail = s.folder.substr(s.folder.find_last_of(L'\\') + 1);
    if (folder.detail.empty()) folder.detail = s.folder;
    folder.opensPage = true;
    SetWindowTextW(folder.window, (L"Default folder, " + s.folder + L". Change").c_str());
}

// ------------------------------------------------------------------ commands

bool ControlPanel::translate(MSG& message) {
    if (!window_ || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message == WM_KEYDOWN && !showFocus_) {
        // Focus rings appear once the keyboard is used, as in Windows itself.
        showFocus_ = true;
        draw();
    }
    return IsDialogMessageW(window_, &message) != FALSE;
}

void ControlPanel::onCommand(int id) {
    if (closing_) return;
    Settings settings = host_.settings();
    if (id == IDCANCEL) {
        const bool subpage = page_ != Page::Home && page_ != Page::Menu;
        subpage ? showPage(Page::Home) : close();
        return;
    }
    if (id == IDOK) {
        // Enter on a control that is not a push button, for example a switch.
        const HWND focus = GetFocus();
        if (focus && IsChild(window_, focus)) SendMessageW(focus, BM_CLICK, 0, 0);
        return;
    }
    const auto checked = [&] { return SendDlgItemMessageW(window_, id, BM_GETCHECK, 0, 0) == BST_CHECKED; };
    switch (id) {
        case kStart:
        case kStop:
            // The floating status takes over from here.
            close();
            host_.toggleRecording();
            return;
        case kSave:
            close();
            host_.saveRecording();
            return;
        case kDiscard:
            close();
            host_.discardRecording();
            return;
        case kPause:
            host_.togglePause();
            return;
        case kBack:
            showPage(Page::Home);
            return;
        case kScreen:
            showPage(Page::Screen);
            return;
        case kQuality:
            showPage(Page::Quality);
            return;
        case kSettings:
            showPage(Page::Settings);
            return;
        case kOpen:
            close();
            host_.openRecordings();
            return;
        case kQuit:
            close();
            host_.requestExit();
            return;
        case kFolder:
            chooseFolder();
            return;
        case kStartup:
            setStartsWithWindows(checked());
            tick();
            return;
        case kFloating:
            settings.floatingStatus = checked();
            host_.changeSettings(settings);
            tick();
            return;
        case kNotify:
            settings.notifyOnSave = checked();
            host_.changeSettings(settings);
            tick();
            return;
        case kUpdate:
            settings.autoUpdate = checked();
            host_.changeSettings(settings);
            tick();
            return;
        case kSound:
            settings.soundOnly = true;
            choose(settings);
            return;
        case kDesktop:
            settings.screen = Settings::kEntireDesktop;
            settings.soundOnly = false;
            choose(settings);
            return;
    }
    if (isQuality(id)) {
        settings.quality = static_cast<Quality>(id - kQualityFirst);
        choose(settings);
    } else if (id >= kDisplayFirst && static_cast<size_t>(id - kDisplayFirst) < displays_.size()) {
        settings.screen = displays_[id - kDisplayFirst].stableId;
        settings.soundOnly = false;
        choose(settings);
    }
}

// A click makes the choice and returns to the first page. The arrow keys select while
// moving, so with the keyboard the page stays until the user goes back.
void ControlPanel::choose(const Settings& settings) {
    host_.changeSettings(settings);
    if (showFocus_) {
        tick();
    } else {
        showPage(Page::Home);
    }
}

void ControlPanel::chooseFolder() {
    ComPtr<IFileOpenDialog> picker;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&picker)))) return;
    picker->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    picker->SetTitle(L"Save recordings to");
    ComPtr<IShellItem> current;
    if (SUCCEEDED(SHCreateItemFromParsingName(host_.settings().folder.c_str(), nullptr, IID_PPV_ARGS(&current))))
        picker->SetFolder(current.Get());
    ComPtr<IShellItem> chosen;
    browsing_ = true;
    const HRESULT shown = picker->Show(window_);
    browsing_ = false;
    if (!window_) return;
    SetForegroundWindow(window_);
    PWSTR raw = nullptr;
    if (FAILED(shown) || FAILED(picker->GetResult(&chosen)) || FAILED(chosen->GetDisplayName(SIGDN_FILESYSPATH, &raw))) return;
    const UniqueCoTask<wchar_t> path(raw);
    Settings settings = host_.settings();
    settings.folder = raw;
    host_.changeSettings(settings);
    build(false);
    tick();
}

// ------------------------------------------------------------------- drawing

void ControlPanel::tick() {
    if (!window_) return;
    if (closing_ && !appear_.active()) {
        destroy();
        return;
    }
    const AudioLevels& levels = host_.session().levels();
    const auto follow = [](float& shown, float now) { shown = now > shown ? now : shown * 0.8f + now * 0.2f; };
    follow(microphone_, meter(levels.microphone));
    follow(system_, meter(levels.system));
    for (const auto& c : controls_) {
        const bool on = SendMessageW(c->window, BM_GETCHECK, 0, 0) == BST_CHECKED;
        c->on.set(on ? 1.f : 0.f, theme_.motion ? 160 : 1);
    }
    draw();

    bool moving = appear_.active() || content_.active() || sheetNow_.active();
    for (const auto& c : controls_) moving = moving || c->hover.active() || c->on.active();
    const State state = host_.session().state();
    const UINT wanted = moving ? 15 : isEnding(state) && theme_.motion ? 33 : state == State::Recording ? 60 : 500;
    if (wanted != interval_) SetTimer(window_, kTimer, interval_ = wanted, nullptr);
}

int ControlPanel::chosenScreen() const {
    const std::wstring& screen = host_.settings().screen;
    if (host_.settings().soundOnly) return kSound;
    if (screen == Settings::kEntireDesktop && displays_.size() > 1) return kDesktop;
    int primary = kDisplayFirst;
    for (size_t i = 0; i < displays_.size(); ++i) {
        if (!displays_[i].stableId.empty() && displays_[i].stableId == screen) return kDisplayFirst + static_cast<int>(i);
        if (displays_[i].primary) primary = kDisplayFirst + static_cast<int>(i);
    }
    return primary;
}

std::wstring ControlPanel::screenName() const {
    const int id = chosenScreen();
    if (id == kSound) return L"Sound only";
    return id == kDesktop ? L"Entire desktop" : L"Display " + std::to_wstring(id - kDisplayFirst + 1);
}

const ControlPanel::Control* ControlPanel::pointedAt() const {
    const Control* found = nullptr;
    for (const auto& c : controls_) {
        if (c->hover.target() > 0) return c.get();
        if (showFocus_ && GetFocus() == c->window) found = c.get();
    }
    return found;
}

gp::RectF ControlPanel::sheet() const {
    const float height = sheetNow_.value();
    return {kShadow, downwards_ ? kShadow : height_ - kShadow - height, kSheet, height};
}

void ControlPanel::drawCard(gp::Graphics& g, gp::RectF r, float radius) {
    if (!theme_.highContrast) {
        for (int i = 1; i <= 7; ++i) {
            gp::RectF shadow = r;
            shadow.Inflate(i * 1.8f, i * 1.8f);
            shadow.Offset(0, 3);
            fillRound(g, shadow, radius + i * 1.8f, rgb(0x000000, theme_.dark ? 0.045f : 0.02f));
        }
    }
    fillRound(g, r, radius, theme_.window);
    strokeRound(g, r, radius, theme_.stroke, 1);
}

// All displays in miniature, with the meant one filled.
void ControlPanel::drawScreens(gp::Graphics& g, gp::RectF box, int id, gp::Color ink) {
    RECT all = displays_.front().rect;
    for (const Display& d : displays_) UnionRect(&all, &all, &d.rect);
    const float scale = (std::min)(box.Width / (all.right - all.left), box.Height / (all.bottom - all.top));
    const float x = box.X + (box.Width - (all.right - all.left) * scale) / 2;
    const float y = box.Y + (box.Height - (all.bottom - all.top) * scale) / 2;
    for (size_t i = 0; i < displays_.size(); ++i) {
        const RECT& d = displays_[i].rect;
        const gp::RectF r(x + (d.left - all.left) * scale + 0.5f, y + (d.top - all.top) * scale + 0.5f, (d.right - d.left) * scale - 1,
                          (d.bottom - d.top) * scale - 1);
        if (id == kDesktop || id == kDisplayFirst + static_cast<int>(i)) {
            fillRound(g, r, 1.5f, ink);
        } else {
            strokeRound(g, r, 1.5f, fade(ink, 0.6f), 1);
        }
    }
}

// Push buttons as in Windows 11: the main one filled with the accent colour.
void ControlPanel::drawButton(gp::Graphics& g, Control& c, float hover, bool pressed, bool enabled) {
    const gp::RectF r = c.box;
    const bool contrast = theme_.highContrast;
    const bool filled = c.style == Style::Primary && enabled;
    gp::Color ink = theme_.text;
    if (contrast) {
        fillRound(g, r, kSoft, mix(theme_.window, theme_.accent, hover));
        strokeRound(g, r, kSoft, theme_.text, c.style == Style::Primary ? 2.f : 1.f);
        ink = mix(theme_.text, theme_.accentText, hover);
    } else if (filled) {
        fillRound(g, r, kSoft, fade(theme_.accent, pressed ? 0.8f : 1 - 0.1f * hover));
        ink = theme_.accentText;
    } else {
        fillRound(g, r, kSoft, theme_.card);
        fillRound(g, r, kSoft, fade(theme_.cardHover, 0.7f * hover));
        strokeRound(g, r, kSoft, theme_.stroke, 1);
    }
    if (!enabled) ink = fade(ink, 0.4f);
    const float symbol = c.symbol ? 14.f : 0, space = c.symbol ? 8.f : 0;
    const float label = textWidth(g, c.label, kText, filled ? Weight::Semibold : Weight::Regular);
    float x = r.X + (r.Width - symbol - space - label) / 2;
    if (!c.detail.empty()) {  // a shortcut on the right: line up with the rows below
        x = r.X + 12;
        drawText(g, c.detail, {r.X + r.Width - 112, r.Y, 100, r.Height}, kSmall, Weight::Regular, fade(ink, contrast ? 1 : 0.75f), Align::Right);
        if (c.symbol) drawText(g, std::wstring(1, c.symbol), {x, r.Y, 16, r.Height}, 14, Weight::Symbol, ink, Align::Center);
        x = r.X + 40;
    } else if (c.symbol) {
        drawText(g, std::wstring(1, c.symbol), {x, r.Y, symbol, r.Height}, 13, Weight::Symbol, ink, Align::Center);
        x += symbol + space;
    }
    drawText(g, c.label, {x, r.Y, label + 4, r.Height}, kText, filled ? Weight::Semibold : Weight::Regular, ink);
}

void ControlPanel::drawControl(gp::Graphics& g, Control& c) {
    const bool pressed = (SendMessageW(c.window, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
    const bool enabled = IsWindowEnabled(c.window) != FALSE;
    const float hover = !enabled ? 0 : pressed ? 1.f : c.hover.value();
    const float on = c.on.value();
    const gp::RectF r = c.box;
    const bool contrast = theme_.highContrast;
    const gp::Color ink = fade(contrast ? mix(theme_.text, theme_.accentText, hover) : theme_.text, enabled ? 1 : 0.4f);
    const gp::Color soft = contrast ? ink : theme_.textDim;

    if (c.style == Style::Primary || c.style == Style::Button) {
        drawButton(g, c, hover, pressed, enabled);
    } else if (c.style == Style::Icon) {
        if (hover > 0) fillRound(g, r, kSoft, fade(theme_.cardHover, hover));
        drawText(g, std::wstring(1, c.symbol), r, 15, Weight::Symbol, ink, Align::Center);
    } else {
        if (hover > 0) fillRound(g, r, kSoft, fade(theme_.cardHover, hover));
        const gp::RectF symbol(r.X + 11, r.Y, 18, r.Height);
        float text = r.X + 40;
        float right = r.GetRight() - 10;
        if (c.style == Style::Back) {
            drawText(g, L"\uE76B", {r.X + 9, r.Y, 12, r.Height}, 10, Weight::Symbol, ink, Align::Center);
            if (showFocus_ && GetFocus() == c.window) strokeRound(g, r, kSoft, theme_.text, 2);
            return;
        }
        if (c.style == Style::Switch || !(c.symbol || c.style == Style::Choice)) text = r.X + 10;
        if (c.symbol) drawText(g, std::wstring(1, c.symbol), symbol, 15, Weight::Symbol, ink, Align::Center);
        if (c.style == Style::Choice) {
            const gp::Color mark = contrast ? ink : mix(theme_.textDim, theme_.accent, on);
            if (isQuality(c.id)) {
                // Three steps, filled up to this quality.
                for (int i = 0; i < 3; ++i) {
                    const float h = 5.f + 3.5f * i;
                    fillRound(g, {symbol.X + 2 + 5.5f * i, r.Y + r.Height / 2 + 6 - h, 3.5f, h}, 1, fade(mark, i <= c.id - kQualityFirst ? 1 : 0.3f));
                }
            } else if (c.id == kSound) {
                drawText(g, L"\uE720", symbol, 15, Weight::Symbol, mark, Align::Center);
            } else {
                drawScreens(g, {symbol.X - 3, r.Y + 8, 24, r.Height - 16}, c.id, mark);
            }
            if (on > 0) drawText(g, L"\uE73E", {right - 12, r.Y, 12, r.Height}, 11, Weight::Symbol, fade(contrast ? ink : theme_.accent, on), Align::Center);
            right -= 20;
        } else if (c.opensPage) {
            drawText(g, L"\uE76C", {right - 9, r.Y, 9, r.Height}, 9, Weight::Symbol, ink, Align::Center);
            right -= 18;
        } else if (c.style == Style::Switch) {
            const gp::RectF track(right - 34, r.Y + (r.Height - 17) / 2, 34, 17);
            fillRound(g, track, 8.5f, mix(contrast ? theme_.window : theme_.track, theme_.accent, on));
            if (contrast) strokeRound(g, track, 8.5f, theme_.text, 1);
            const gp::SolidBrush knob(mix(contrast ? theme_.text : theme_.knob, theme_.accentText, on));
            g.FillEllipse(&knob, track.X + 3 + 17 * on, track.Y + 3, 11.f, 11.f);
        }
        const float width = textWidth(g, c.label, kText, Weight::Regular);
        drawText(g, c.label, {text, r.Y, width + 4, r.Height}, kText, Weight::Regular, ink);
        if (!c.detail.empty()) drawText(g, c.detail, {text + width + 14, r.Y, right - text - width - 14, r.Height}, kSmall, Weight::Regular, soft, Align::Right);
    }
    if (showFocus_ && GetFocus() == c.window) strokeRound(g, r, kSoft, theme_.text, 2);
}

void ControlPanel::drawMeter(gp::Graphics& g, float y, const wchar_t* name, wchar_t symbol, float level, bool available,
                             Ticks heard) {
    const State state = host_.session().state();
    const bool quiet = available && state == State::Recording && nowTicks() - heard > 10 * kTicksPerSecond;
    const float x = kX;
    const float right = kX + kInner - 10;
    drawText(g, std::wstring(1, symbol), {x + 11, y, 18, kLine}, 14, Weight::Symbol, theme_.textDim, Align::Center);
    drawText(g, name, {x + 40, y, 90, kLine}, kText, Weight::Regular, theme_.text);
    if (!available || quiet) {
        drawText(g, available ? L"No sound yet" : L"Not available", {right - 90, y, 90, kLine}, kSmall, Weight::Regular, theme_.warning, Align::Right);
        return;
    }
    // Without shades to tell them apart, the level is thicker than its track.
    const gp::RectF track(right - 90, y + 11.5f, 90, 3);
    if (theme_.highContrast) {
        fillRound(g, {track.X, y + 12.5f, track.Width, 1}, 0.5f, theme_.text);
    } else {
        fillRound(g, track, 1.5f, theme_.track);
    }
    const float width = track.Width * (state == State::Recording ? level : 0);
    if (width > 2) fillRound(g, {track.X, track.Y, width, 3}, 1.5f, theme_.accent);
}

// Time and size while recording, above the sound meters.
void ControlPanel::drawStatus(gp::Graphics& g) {
    const State state = host_.session().state();
    const bool paused = isPaused(state), ending = isEnding(state);
    const wchar_t* text = ending ? L"Saving\u2026" : paused ? L"Paused" : host_.session().soundOnly() ? L"Recording sound" : L"Recording";
    const gp::SolidBrush light(theme_.highContrast ? theme_.text : paused || ending ? theme_.textDim : theme_.danger);
    g.FillEllipse(&light, kX + 16, bodyY_ + kRow / 2 - 4, 8.f, 8.f);
    const std::wstring clock = formatClock(host_.session().duration());
    drawText(g, clock, {kX + 40, bodyY_, 90, kRow}, 16, Weight::Semibold, theme_.text);
    drawText(g, text + (L" \u00B7 " + formatSize(host_.session().bytes())), {kX + kInner - 160, bodyY_, 150, kRow}, kSmall, Weight::Regular, theme_.textDim, Align::Right);

    const uint32_t audio = host_.audioAvailable();
    const AudioLevels& levels = host_.session().levels();
    drawMeter(g, bodyY_ + kRow, L"Microphone", L'\uE720', microphone_, (audio & kMicrophone) != 0, levels.microphoneHeard);
    drawMeter(g, bodyY_ + kRow + kLine, L"Computer", L'\uE767', system_, (audio & kSystemAudio) != 0, levels.systemHeard);
}

void ControlPanel::drawPage(gp::Graphics& g) {
    if (page_ == Page::Home) {
        float y = bodyY_;
        if (isActive(builtFor_)) {
            drawStatus(g);
        } else {
            if (builtUndecided_) {
                drawText(g, L"Keep the last recording?", {kX + 4, y - 2, kInner - 8, kLine}, kText, Weight::Semibold, theme_.text);
                y += kLine + kButton + kDivider;
            }
            if (host_.lastRecordingFailed()) drawText(g, L"The last recording had a problem", {kX + 4, y - 2, kInner - 8, kLine}, kSmall, Weight::Regular, theme_.warning);
        }
    }
    const gp::Pen line(theme_.stroke, 1);
    for (const float y : dividers_) g.DrawLine(&line, kShadow + 1, y, kShadow + kSheet - 1, y);
    for (const auto& c : controls_) drawControl(g, *c);
    const Control* c = pointedAt();
    if (!title_.empty()) {
        const gp::Color ink = theme_.highContrast && c && c->id == kBack && c->hover.target() > 0 ? theme_.accentText : theme_.text;
        drawText(g, title_, {kX + 32, bodyY_, 150, kRow}, kText, Weight::Semibold, ink);
        if (page_ == Page::Settings) drawText(g, L"Luna " LUNA_VERSION, {kX + kInner - 110, bodyY_, 100, kRow}, kSmall, Weight::Regular, theme_.highContrast ? ink : theme_.textDim, Align::Right);
    }
    if (page_ == Page::Quality) {
        const int i = c && isQuality(c->id) ? c->id - kQualityFirst : static_cast<int>(host_.settings().quality);
        drawText(g, qualityText(host_.settings().soundOnly, i).size, {kX + 11, bodyY_ + 4 * kRow, kInner - 20, kLine}, kSmall, Weight::Regular, theme_.textDim);
    }
}

void ControlPanel::draw() {
    if (!window_) return;
    const float k = dpi_ / 96.0f;
    if (!surface_.resize(std::lround(kWidth * k), std::lround(height_ * k))) return;
    {
        const auto g = surface_.begin();
        g->ScaleTransform(k, k);
        const gp::RectF card = sheet();
        drawCard(*g, card, kRound);
        const float shown = content_.value();
        gp::GraphicsPath shape;
        addRoundRect(shape, card, kRound);
        g->SetClip(&shape);
        const gp::GraphicsState state = g->Save();
        g->TranslateTransform((1 - shown) * (page_ == Page::Home ? -8.f : 8.f), 0);
        drawPage(*g);
        g->Restore(state);
        if (shown < 1) {
            gp::RectF veil = card;
            veil.Inflate(-1, -1);
            fillRound(*g, veil, kRound - 1, fade(theme_.window, 1 - shown));
        }
    }
    present();
}

// Puts the picture on the screen: close to where it was opened, inside the work
// area, and sliding a little while it fades.
void ControlPanel::present() {
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromRect(&beside_, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT& area = monitor.rcWork;
    const float k = dpi_ / 96.0f;
    const auto px = [k](float v) { return static_cast<LONG>(std::lround(v * k)); };
    const LONG left = px(kShadow);  // where the visible part starts
    const LONG width = px(kSheet);
    const LONG lowest = area.left + px(kEdge);
    const LONG x = std::clamp((beside_.left + beside_.right - width) / 2, lowest, (std::max)(lowest, area.right - px(kEdge) - width));
    const float slide = (1 - appear_.value()) * 8;
    POINT where{x - left, downwards_ ? area.top + px(kEdge - kShadow - slide) : area.bottom - px(kEdge - kShadow - slide) - surface_.height()};
    SIZE size{surface_.width(), surface_.height()};
    POINT origin{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, static_cast<BYTE>(std::lround(appear_.value() * 255)), AC_SRC_ALPHA};
    UpdateLayeredWindow(window_, nullptr, &where, &size, surface_.dc(), &origin, 0, &blend, ULW_ALPHA);
}

// ------------------------------------------------------------------ messages

LRESULT ControlPanel::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_TIMER:
            tick();
            return 0;
        case WM_COMMAND:
            if (HIWORD(wParam) == BN_CLICKED) onCommand(LOWORD(wParam));
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE && !browsing_ && !closing_) {
                close();
            }
            return 0;
        case WM_CLOSE:
            close();
            return 0;
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
            theme_ = Theme::panel();
            tick();
            return 0;
        case WM_DPICHANGED:
        case WM_DISPLAYCHANGE:
            if (closing_) return 0;
            dpi_ = GetDpiForWindow(window_);
            build(false);
            tick();
            return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK ControlPanel::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
    }
    auto* self = reinterpret_cast<ControlPanel*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || self->window_ != window) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}

LRESULT CALLBACK ControlPanel::controlProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR ref) {
    auto& self = *reinterpret_cast<ControlPanel*>(ref);
    const auto hover = [&](float value) {
        for (const auto& c : self.controls_)
            if (c->window == window && c->hover.target() != value) {
                c->hover.set(value, self.theme_.motion ? 130 : 1);
                self.tick();
                return;
            }
    };
    switch (message) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            ValidateRect(window, nullptr);  // the parent's picture shows this control
            return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
            hover(1);
            break;
        }
        case WM_MOUSELEAVE:
            hover(0);
            break;
        case BM_SETSTATE:
        case WM_SETFOCUS:
        case WM_KILLFOCUS: {
            const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
            if (self.window_ && self.surface_.dc()) self.draw();
            return result;
        }
        case WM_NCDESTROY:
            RemoveWindowSubclass(window, controlProc, 1);
            break;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

}  // namespace luna::ui
