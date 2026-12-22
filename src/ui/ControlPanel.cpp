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
constexpr float kShadow = 16;     // room around the shapes
constexpr float kBarWidth = 280;
constexpr float kBarHeight = 48;
constexpr float kMenuWidth = 236;
constexpr float kMenuInset = 8;   // the menu ends a little before the bar does
constexpr float kBetween = 6;
constexpr float kEdge = 8;        // to the taskbar and the screen edge
constexpr float kPad = 6;         // inside the menu
constexpr float kRow = 32;
constexpr float kDivider = 9;
constexpr float kNote = 24;
constexpr float kText = 12.5f;
constexpr float kSmall = 11.5f;
constexpr float kWidth = kBarWidth + 2 * kShadow;
constexpr float kMenuX = kShadow + kBarWidth - kMenuInset - kMenuWidth;

enum Id : int {
    kStart = 100,
    kPause,
    kStop,
    kMore,
    kBack,
    kScreen,
    kQuality,
    kRename,
    kOpen,
    kSettings,
    kQuit,
    kFolder,
    kStartup,
    kFloating,
    kNotify,
    kSave,
    kName,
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

std::wstring textOf(HWND window) {
    std::wstring text(GetWindowTextLengthW(window) + 1, L'\0');
    text.resize(GetWindowTextW(window, text.data(), static_cast<int>(text.size())));
    return text;
}

}  // namespace

std::wstring fileStem(const std::wstring& path) {
    const std::wstring name = path.substr(path.find_last_of(L'\\') + 1);
    return name.substr(0, name.find_last_of(L'.'));
}

std::wstring renameProblem(HRESULT error) {
    switch (HRESULT_CODE(error)) {
        case ERROR_INVALID_NAME:
            return L"Type a name";
        case ERROR_ALREADY_EXISTS:
        case ERROR_FILE_EXISTS:
            return L"Name already used";
        case ERROR_SHARING_VIOLATION:
            return L"Video is open";
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
            return L"File not found";
    }
    return L"Cannot rename";
}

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
    hasBar_ = page != Page::Rename;  // naming a new recording needs nothing else
    if (page == Page::Rename) target_ = host_.lastRecording();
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
    edit_ = nullptr;
    const HWND window = std::exchange(window_, nullptr);
    DestroyWindow(window);
    if (editFont_) DeleteObject(std::exchange(editFont_, nullptr));
    if (editBrush_) DeleteObject(std::exchange(editBrush_, nullptr));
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
    if (isActive(state) != isActive(builtFor_)) {
        // The screen and quality are fixed while recording.
        if (page_ == Page::Screen || page_ == Page::Quality) page_ = Page::Menu;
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
    if (page == Page::Rename) target_ = host_.lastRecording();
    page_ = page;
    build(true);
    tick();
    focusFirst();
}

void ControlPanel::focusFirst() {
    if (edit_) {
        SetFocus(edit_);
        SendMessageW(edit_, EM_SETSEL, 0, -1);
    } else if (!controls_.empty()) {
        SetFocus(controls_.front()->window);
    }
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
               {kMenuX + kPad, y, kMenuWidth - 2 * kPad, kRow}, label, symbol);
}

void ControlPanel::check(Control& control) {
    SendMessageW(control.window, BM_SETCHECK, BST_CHECKED, 0);
    SetWindowLongPtrW(control.window, GWL_STYLE, GetWindowLongPtrW(control.window, GWL_STYLE) | WS_TABSTOP);
    control.on.jump(1);
}

float ControlPanel::measure() {
    const bool active = isActive(host_.session().state());
    float height = 2 * kPad;
    switch (page_) {
        case Page::Bar:
            return 0;
        case Page::Menu:
            // Choices or sound meters, then the folder, the settings and the way out.
            height += active ? 2 * 28 : 2 * kRow;
            if (!active && !host_.lastRecording().empty()) height += kRow;
            return height + 3 * kRow + 2 * kDivider;
        case Page::Screen:
            return height + kRow * (2 + displays_.size() + (displays_.size() > 1));
        case Page::Quality:
            return height + 4 * kRow + kNote;
        case Page::Settings:
            return height + 5 * kRow;
        case Page::Rename:
            return height + kRow + 32 + 6 + 28 + 4;
    }
    return height;
}

void ControlPanel::build(bool animate) {
    std::vector<std::unique_ptr<Control>> old;
    old.swap(controls_);
    const HWND oldEdit = std::exchange(edit_, nullptr);
    const bool hadFocus = GetForegroundWindow() == window_;
    displays_ = enumerateDisplays();
    dividers_.clear();
    title_.clear();

    const float before = menuNow_.value();
    menuHeight_ = measure();
    const bool glide = animate && theme_.motion;
    glide ? menuNow_.set(menuHeight_, 200) : menuNow_.jump(menuHeight_);
    // The picture keeps the larger height until the next change; its unused part
    // is transparent and lets clicks through.
    const float menu = glide ? (std::max)(before, menuHeight_) : menuHeight_;
    const float below = hasBar_ ? kBarHeight + kBetween : 0;
    height_ = 2 * kShadow + menu + below;
    bar_ = {kShadow, downwards_ ? kShadow : height_ - kShadow - kBarHeight, kBarWidth, kBarHeight};
    const float y = (downwards_ ? kShadow + below : height_ - kShadow - below - menuHeight_) + kPad;

    switch (page_) {
        case Page::Bar:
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
        case Page::Rename:
            buildRename(y);
            if (oldEdit) {  // still the same page
                SetWindowTextW(edit_, textOf(oldEdit).c_str());
                SendMessageW(edit_, EM_SETMODIFY, SendMessageW(oldEdit, EM_GETMODIFY, 0, 0), 0);
            }
            break;
    }
    if (hasBar_) buildBar();
    builtFor_ = host_.session().state();
    if (hadFocus) focusFirst();
    for (const auto& c : old) DestroyWindow(c->window);
    if (oldEdit) DestroyWindow(oldEdit);
    if (glide) {
        content_.jump(0);
        content_.set(1, 220);
    }
}

void ControlPanel::buildBar() {
    const State state = host_.session().state();
    const float middle = bar_.Y + kBarHeight / 2;
    const gp::RectF more(bar_.GetRight() - 11 - 26, middle - 13, 26, 26);
    if (isActive(state)) {
        add(kStop, Style::Orb, BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP, {bar_.X + 5, bar_.Y + 5, 38, 38}, L"Stop and save");
        gp::RectF pause = more;
        pause.Offset(-30, 0);
        add(kPause, Style::Circle, BS_PUSHBUTTON | WS_TABSTOP, pause, L"Pause", L'\uE769');
        const bool paused = isPaused(state) || state == State::Resuming;
        controls_.back()->label = paused ? L"Resume" : L"Pause";
        controls_.back()->symbol = paused ? L'\uE768' : L'\uE769';
        EnableWindow(controls_.back()->window, state == State::Recording || state == State::Paused);
    } else {
        // Everything left of the menu button starts a recording: a large target.
        add(kStart, Style::Orb, BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP, {bar_.X + 5, bar_.Y + 5, more.X - bar_.X - 11, 38}, host_.settings().soundOnly ? L"Record sound only" : L"Start recording");
    }
    add(kMore, Style::Circle, BS_PUSHBUTTON | WS_TABSTOP, more, page_ == Page::Bar ? L"Menu" : L"Close menu", L'\uE712');
}

void ControlPanel::buildMenu(float y) {
    const auto divide = [&] {
        dividers_.push_back(y + kDivider / 2);
        y += kDivider;
    };
    if (isActive(host_.session().state())) {
        bodyY_ = y;
        y += 2 * 28;
    } else {
        Control& source = row(kScreen, y, L"Record", host_.settings().soundOnly ? L'\uE720' : L'\uE7F4');
        source.detail = screenName();
        source.opensPage = true;
        SetWindowTextW(source.window, (L"Record, " + source.detail).c_str());
        y += kRow;
        Control& quality = row(kQuality, y, L"Quality", L'\uE9E9');
        quality.detail = profileFor(host_.settings().quality).name;
        quality.opensPage = true;
        SetWindowTextW(quality.window, (L"Quality, " + quality.detail).c_str());
        y += kRow;
    }
    divide();
    if (const std::wstring last = host_.lastRecording(); !isActive(host_.session().state()) && !last.empty()) {
        Control& c = row(kRename, y, L"Rename", L'\uE70F');
        c.detail = fileStem(last);
        SetWindowTextW(c.window, (L"Rename the last recording, " + c.detail).c_str());
        y += kRow;
    }
    row(kOpen, y, L"Open recordings", L'\uE8B7');
    y += kRow;
    row(kSettings, y, L"Settings", L'\uE713');
    y += kRow;
    divide();
    row(kQuit, y, L"Exit Luna", L'\uE7E8');
}

float ControlPanel::header(float y, const wchar_t* title, bool back) {
    title_ = title;
    bodyY_ = y;
    if (back) add(kBack, Style::Back, BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP, {kMenuX + kPad, y, kMenuWidth - 2 * kPad, kRow}, L"Back");
    return y + kRow;
}

void ControlPanel::buildScreens(float y) {
    y = header(y, L"Record");
    const auto choice = [&](int id, const std::wstring& label, const std::wstring& detail) {
        Control& c = add(id, Style::Choice, BS_AUTORADIOBUTTON | (id == kDisplayFirst ? WS_GROUP : 0),
                         {kMenuX + kPad, y, kMenuWidth - 2 * kPad, kRow}, label);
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
                         {kMenuX + kPad, y, kMenuWidth - 2 * kPad, kRow}, profileFor(q).name);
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
        Control& c = add(id, Style::Switch, BS_AUTOCHECKBOX | WS_TABSTOP | WS_GROUP, {kMenuX + kPad, y, kMenuWidth - 2 * kPad, kRow}, label);
        SetWindowTextW(c.window, spoken);
        if (on) check(c);
        y += kRow;
    };
    toggle(kFloating, L"Floating status", L"Floating status. Only you can see it", s.floatingStatus);
    toggle(kNotify, L"Notify when saved", L"Show a message when a recording is saved", s.notifyOnSave);
    toggle(kStartup, L"Start with Windows", L"Start with Windows", startsWithWindows());
    Control& folder = add(kFolder, Style::Row, BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP, {kMenuX + kPad, y, kMenuWidth - 2 * kPad, kRow}, L"Save to");
    folder.detail = s.folder.substr(s.folder.find_last_of(L'\\') + 1);
    if (folder.detail.empty()) folder.detail = s.folder;
    folder.opensPage = true;
    SetWindowTextW(folder.window, (L"Save recordings to " + s.folder + L". Change").c_str());
}

void ControlPanel::buildRename(float y) {
    problem_.clear();
    y = header(y, L"Name this recording", hasBar_);
    const auto px = [this](float v) { return static_cast<int>(std::lround(v * dpi_ / 96)); };
    if (editFont_) DeleteObject(editFont_);
    editFont_ = CreateFontW(-px(kText), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    field_ = {kMenuX + kPad + 6, y, kMenuWidth - 2 * kPad - 12, 32};
    // A native text field: selection, undo, input methods and screen readers work.
    // drawField() copies its picture into ours.
    const RECT r = pixels({field_.X + 9, field_.Y + 7, field_.Width - 18, 18});
    edit_ = CreateWindowExW(0, L"EDIT", fileStem(target_).c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | ES_AUTOHSCROLL,
                            r.left, r.top, r.right - r.left, r.bottom - r.top, window_,
                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kName)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(editFont_), FALSE);
    SendMessageW(edit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    SendMessageW(edit_, EM_LIMITTEXT, 120, 0);
    SendMessageW(edit_, EM_SETMODIFY, FALSE, 0);
    y += 32 + 6;
    add(kSave, Style::Save, BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP, {field_.GetRight() - 58, y, 58, 28}, L"Save");
    add(kDiscard, Style::Discard, BS_PUSHBUTTON | WS_TABSTOP, {field_.GetRight() - 58 - 6 - 68, y, 68, 28}, L"Discard");
    SetWindowTextW(controls_.back()->window, L"Discard this recording");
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
        const bool subpage = page_ != Page::Bar && page_ != Page::Menu && hasBar_;
        subpage ? showPage(Page::Menu) : close();
        return;
    }
    if (id == kSave || (id == IDOK && edit_)) {
        saveName();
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
        case kDiscard:
            close();
            host_.discardRecording(target_);
            return;
        case kPause:
            host_.togglePause();
            return;
        case kMore:
            showPage(page_ == Page::Bar ? Page::Menu : Page::Bar);
            return;
        case kBack:
            showPage(Page::Menu);
            return;
        case kScreen:
            showPage(Page::Screen);
            return;
        case kQuality:
            showPage(Page::Quality);
            return;
        case kRename:
            showPage(Page::Rename);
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

// A click makes the choice and returns to the menu. The arrow keys select while
// moving, so with the keyboard the page stays until the user goes back.
void ControlPanel::choose(const Settings& settings) {
    host_.changeSettings(settings);
    if (showFocus_) {
        tick();
    } else {
        showPage(Page::Menu);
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

bool ControlPanel::nameEdited() const {
    return edit_ && SendMessageW(edit_, EM_GETMODIFY, 0, 0) && textOf(edit_) != fileStem(target_);
}

void ControlPanel::saveName() {
    const HRESULT hr = host_.renameRecording(target_, textOf(edit_));
    if (FAILED(hr)) {
        problem_ = renameProblem(hr);
        focusFirst();
        MessageBeep(MB_ICONWARNING);
        draw();
    } else if (hasBar_) {
        showPage(Page::Menu);
    } else {
        close();
        host_.tellRenamed(hr);
    }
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

    bool moving = appear_.active() || content_.active() || menuNow_.active();
    for (const auto& c : controls_) moving = moving || c->hover.active() || c->on.active();
    const State state = host_.session().state();
    const UINT wanted = moving ? 15 : isEnding(state) && theme_.motion ? 33 : state == State::Recording || edit_ ? 60 : 500;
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

gp::RectF ControlPanel::menuCard() const {
    const float height = menuNow_.value();
    const float below = hasBar_ ? kBarHeight + kBetween : 0;
    return {kMenuX, downwards_ ? kShadow + below : height_ - kShadow - below - height, kMenuWidth, height};
}

void ControlPanel::drawCard(gp::Graphics& g, gp::RectF r, float radius) {
    if (!theme_.highContrast) {
        for (int i = 1; i <= 6; ++i) {
            gp::RectF shadow = r;
            shadow.Inflate(i * 1.8f, i * 1.8f);
            shadow.Offset(0, 3);
            fillRound(g, shadow, radius + i * 1.8f, rgb(0x000000, theme_.dark ? 0.055f : 0.022f));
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

void ControlPanel::drawControl(gp::Graphics& g, Control& c) {
    const bool pressed = (SendMessageW(c.window, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
    const bool enabled = IsWindowEnabled(c.window) != FALSE;
    const float hover = !enabled ? 0 : pressed ? 1.f : c.hover.value();
    const float on = c.on.value();
    const gp::RectF r = c.box;
    const bool contrast = theme_.highContrast;
    const gp::Color ink = contrast ? mix(theme_.text, theme_.accentText, hover) : theme_.text;
    const gp::Color soft = contrast ? ink : theme_.textDim;
    float radius = 8;

    if (c.style == Style::Orb) {
        radius = r.Height / 2;
        if (c.id == kStart && hover > 0 && !contrast) fillRound(g, r, radius, fade(theme_.cardHover, 0.6f * hover));
    } else if (c.style == Style::Circle) {
        radius = r.Height / 2;
        fillRound(g, r, radius, mix(theme_.card, theme_.cardHover, hover));
        drawText(g, std::wstring(1, c.symbol), r, 11, Weight::Symbol, fade(ink, enabled ? 1 : 0.4f), Align::Center);
    } else if (c.style == Style::Save) {
        fillRound(g, r, radius, mix(theme_.accent, theme_.text, contrast ? 0 : 0.18f * hover));
        drawText(g, c.label, r, kText, Weight::Semibold, theme_.accentText, Align::Center);
    } else if (c.style == Style::Discard) {
        fillRound(g, r, radius, mix(theme_.card, theme_.cardHover, hover));
        if (contrast) strokeRound(g, r, radius, theme_.stroke, 1);
        drawText(g, c.label, r, kText, Weight::Regular, contrast ? ink : mix(theme_.text, theme_.danger, hover), Align::Center);
    } else {
        if (hover > 0) {
            fillRound(g, r, radius, fade(theme_.cardHover, hover));
            if (!contrast) strokeRound(g, r, radius, fade(theme_.stroke, hover * 0.7f), 1);
        }
        const gp::Color icon = contrast ? ink : mix(theme_.text, theme_.accent, hover);
        const gp::RectF symbol(r.X + 10, r.Y, 18, r.Height);
        float text = r.X + 38;
        float right = r.GetRight() - 10;
        if (c.style == Style::Back) {
            drawText(g, L"\uE76B", {r.X + 9, r.Y, 12, r.Height}, 10, Weight::Symbol, contrast ? ink : mix(theme_.textDim, theme_.accent, hover), Align::Center);
            return;
        }
        if (c.style == Style::Switch || !(c.symbol || c.style == Style::Choice)) text = r.X + 10;
        if (c.symbol) drawText(g, std::wstring(1, c.symbol), symbol, 15, Weight::Symbol, icon, Align::Center);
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
            const gp::RectF track(right - 28, r.Y + 8.5f, 28, 15);
            fillRound(g, track, 7.5f, mix(contrast ? theme_.window : theme_.track, theme_.accent, on));
            if (contrast) strokeRound(g, track, 7.5f, theme_.text, 1);
            const gp::SolidBrush knob(mix(contrast ? theme_.text : theme_.knob, theme_.accentText, on));
            g.FillEllipse(&knob, track.X + 2.5f + 13 * on, track.Y + 2.5f, 10.f, 10.f);
        }
        const float width = textWidth(g, c.label, kText, Weight::Regular);
        drawText(g, c.label, {text, r.Y, width + 4, r.Height}, kText, Weight::Regular, ink);
        if (!c.detail.empty()) drawText(g, c.detail, {text + width + 14, r.Y, right - text - width - 14, r.Height}, kSmall, Weight::Regular, soft, Align::Right);
    }
    if (showFocus_ && GetFocus() == c.window) strokeRound(g, r, radius, contrast ? theme_.text : theme_.accent, 1.5f);
}

void ControlPanel::drawMeter(gp::Graphics& g, float y, const wchar_t* name, wchar_t symbol, float level, bool available,
                             Ticks heard) {
    const State state = host_.session().state();
    const bool quiet = available && state == State::Recording && nowTicks() - heard > 10 * kTicksPerSecond;
    const float x = kMenuX + kPad;
    const float right = kMenuX + kMenuWidth - kPad - 10;
    drawText(g, std::wstring(1, symbol), {x + 10, y, 18, 28}, 14, Weight::Symbol, theme_.textDim, Align::Center);
    drawText(g, name, {x + 38, y, 90, 28}, kText, Weight::Regular, theme_.text);
    if (!available || quiet) {
        drawText(g, available ? L"No sound yet" : L"Not available", {right - 90, y, 90, 28}, kSmall, Weight::Regular, theme_.warning, Align::Right);
        return;
    }
    // Without shades to tell them apart, the level is thicker than its track.
    const gp::RectF track(right - 78, y + 12.5f, 78, 3);
    if (theme_.highContrast) {
        fillRound(g, {track.X, y + 13.5f, track.Width, 1}, 0.5f, theme_.text);
    } else {
        fillRound(g, track, 1.5f, theme_.track);
    }
    const float width = track.Width * (state == State::Recording ? level : 0);
    if (width > 2) fillRound(g, {track.X, track.Y, width, 3}, 1.5f, theme_.accent);
}

void ControlPanel::drawMenu(gp::Graphics& g) {
    const float x = kMenuX + kPad;
    if (page_ == Page::Menu && isActive(builtFor_)) {
        const uint32_t audio = host_.audioAvailable();
        const AudioLevels& levels = host_.session().levels();
        drawMeter(g, bodyY_, L"Microphone", L'\uE720', microphone_, (audio & kMicrophone) != 0, levels.microphoneHeard);
        drawMeter(g, bodyY_ + 28, L"Computer", L'\uE767', system_, (audio & kSystemAudio) != 0, levels.systemHeard);
    }
    const gp::Pen line(fade(theme_.stroke, theme_.highContrast ? 1 : 0.7f), 1);
    for (const float y : dividers_) g.DrawLine(&line, x + 4, y, kMenuX + kMenuWidth - kPad - 4, y);
    for (const auto& c : controls_)
        if (c->style != Style::Orb && c->style != Style::Circle) drawControl(g, *c);
    if (!title_.empty()) {
        const Control* c = pointedAt();
        const bool inverted = theme_.highContrast && c && c->id == kBack && c->hover.target() > 0;
        const bool failed = page_ == Page::Rename && !problem_.empty();
        drawText(g, failed ? problem_ : title_, {hasBar_ ? x + 30 : x + 8, bodyY_, 170, kRow}, kText, Weight::Semibold,
                 inverted ? theme_.accentText : failed ? theme_.warning : theme_.text);
        if (page_ == Page::Settings) drawText(g, L"" LUNA_VERSION, {x + 150, bodyY_, kMenuWidth - 2 * kPad - 160, kRow}, kSmall, Weight::Regular, inverted ? theme_.accentText : theme_.textDim, Align::Right);
    }
    if (page_ == Page::Quality) {
        const Control* c = pointedAt();
        const int i = c && isQuality(c->id) ? c->id - kQualityFirst : static_cast<int>(host_.settings().quality);
        drawText(g, qualityText(host_.settings().soundOnly, i).size, {x + 10, bodyY_ + 4 * kRow, 210, kNote}, kSmall, Weight::Regular, theme_.textDim);
    } else if (page_ == Page::Rename) {
        const bool focused = GetFocus() == edit_;
        fillRound(g, field_, 8, theme_.field);
        strokeRound(g, field_, 8, !problem_.empty() ? theme_.warning : focused ? theme_.accent : theme_.stroke, focused ? 1.5f : 1.f);
        drawText(g, L"Esc to cancel", {field_.X + 2, field_.GetBottom() + 6, 78, 28}, kSmall, Weight::Regular, theme_.textDim);
    }
}

void ControlPanel::drawBar(gp::Graphics& g) {
    const State state = host_.session().state();
    const Control* hint = pointedAt();
    const float t = static_cast<float>(nowTicks() % (3600 * kTicksPerSecond)) / kTicksPerSecond;
    Orb orb;
    orb.onLight = theme_.window.GetG() > 128;
    std::wstring title = L"Luna";
    std::wstring line = host_.lastRecordingFailed() ? L"Last recording had a problem" : host_.settings().soundOnly ? L"Sound only" : L"Ready to record";
    const float reach = [&] {
        for (const auto& c : controls_)
            if (c->style == Style::Orb) return IsWindowEnabled(c->window) ? c->hover.value() : 0.f;
        return 0.f;
    }();
    if (state == State::Idle) {
        orb.glow = 0.55f + 0.45f * reach;
        if (host_.settings().soundOnly) orb.mark = Mark::Sound;
        orb.grow = reach;
        if (host_.lastRecordingFailed()) orb.light = Light::Problem;
    } else if (isEnding(state)) {
        orb.light = Light::Saving;
        orb.mark = Mark::None;
        orb.turn = theme_.motion ? std::fmod(t * 0.9f, 1.f) : 0;
        line = L"Saving\u2026";
    } else {
        const bool paused = isPaused(state);
        title = formatClock(host_.session().duration());
        line = (paused ? L"Paused \u00B7 " : host_.session().soundOnly() ? L"Sound only \u00B7 " : L"Recording \u00B7 ") + formatSize(host_.session().bytes());
        orb.light = paused ? Light::Paused : Light::Recording;
        orb.mark = Mark::Stop;
        orb.grow = reach;
        orb.glow = paused ? 0.3f : 0.35f + 0.65f * (std::max)(microphone_, system_);
    }
    if (hint && (hint->style == Style::Orb || hint->style == Style::Circle)) line = hint->label;

    for (const auto& c : controls_)
        if (c->style == Style::Orb) drawControl(g, *c);
    drawOrb(g, {bar_.X + 6, bar_.Y + 6, 36, 36}, orb);
    const float x = bar_.X + 51;
    const bool keys = state == State::Idle && host_.startShortcut();
    const float right = bar_.GetRight() - (state == State::Idle ? 44 : 76) - (keys ? 66 : 0);
    drawText(g, title, {x, bar_.Y + 7, right - x, 18}, 13.5f, Weight::Semibold, theme_.text);
    drawText(g, line, {x, bar_.Y + 24, right - x + (hint ? 20 : 0), 16}, kSmall, Weight::Regular, theme_.textDim);
    if (keys) drawText(g, L"Ctrl+Alt+R", {right, bar_.Y, 60, kBarHeight}, kSmall, Weight::Regular, theme_.textDim, Align::Right);
    for (const auto& c : controls_)
        if (c->style == Style::Circle) drawControl(g, *c);
}

// Copies the native text field into the picture and adds its caret.
void ControlPanel::drawField() {
    const gp::RectF box(field_.X + 9, field_.Y + 7, field_.Width - 18, 18);
    const RECT r = pixels(box);
    const HDC dc = surface_.dc();
    GdiFlush();
    const int saved = SaveDC(dc);
    SetViewportOrgEx(dc, r.left, r.top, nullptr);
    IntersectClipRect(dc, 0, 0, r.right - r.left, r.bottom - r.top);
    // Only the client part: together with the background it would paint its text twice.
    const RECT all{0, 0, r.right - r.left, r.bottom - r.top};
    const HBRUSH paper = CreateSolidBrush(theme_.field.ToCOLORREF());
    FillRect(dc, &all, paper);
    DeleteObject(paper);
    SendMessageW(edit_, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
    const Ticks blink = GetCaretBlinkTime() * kTicksPerMs;
    POINT caret{};
    if (GetFocus() == edit_ && GetCaretPos(&caret) && (GetCaretBlinkTime() == INFINITE || (nowTicks() - typedAt_) / (std::max)(blink, Ticks(1)) % 2 == 0)) {
        const int thick = (std::max)(1, static_cast<int>(dpi_ / 96));
        const RECT bar{caret.x, 1, caret.x + thick, r.bottom - r.top - 1};
        const HBRUSH brush = CreateSolidBrush(theme_.text.ToCOLORREF());
        FillRect(dc, &bar, brush);
        DeleteObject(brush);
    }
    RestoreDC(dc, saved);
    GdiFlush();
    surface_.makeOpaque(r);  // GDI leaves the transparency undefined
}

void ControlPanel::draw() {
    if (!window_) return;
    const float k = dpi_ / 96.0f;
    if (!surface_.resize(std::lround(kWidth * k), std::lround(height_ * k))) return;
    {
        const auto g = surface_.begin();
        g->ScaleTransform(k, k);
        const gp::RectF card = menuCard();
        if (card.Height > 24) {
            drawCard(*g, card, 12);
            const float shown = content_.value();
            const gp::GraphicsState state = g->Save();
            gp::GraphicsPath shape;
            addRoundRect(shape, card, 12);
            g->SetClip(&shape);
            g->TranslateTransform((1 - shown) * (page_ == Page::Menu ? -8.f : 8.f), 0);
            drawMenu(*g);
            if (shown < 1) {
                gp::RectF veil = card;
                veil.Inflate(8, -1);
                const gp::Color solid(255, theme_.window.GetR(), theme_.window.GetG(), theme_.window.GetB());
                const gp::SolidBrush brush(fade(solid, 1 - shown));
                g->FillRectangle(&brush, veil);
            }
            g->Restore(state);
        }
        if (hasBar_) {
            drawCard(*g, bar_, kBarHeight / 2);
            drawBar(*g);
        }
    }
    if (edit_ && !content_.active()) drawField();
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
    const LONG left = px(hasBar_ ? kShadow : kMenuX);  // where the visible part starts
    const LONG width = px(hasBar_ ? kBarWidth : kMenuWidth);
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
            if (LOWORD(wParam) == kName) {
                if (HIWORD(wParam) == EN_CHANGE) {
                    problem_.clear();
                    typedAt_ = nowTicks();  // the caret stays visible while typing
                }
                if (edit_ && surface_.dc()) draw();
                return 0;
            }
            if (HIWORD(wParam) == BN_CLICKED) onCommand(LOWORD(wParam));
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE && !browsing_ && !closing_) {
                // As in Explorer, clicking elsewhere keeps the typed name; Esc discards it.
                const bool rename = nameEdited();
                const std::wstring name = rename ? textOf(edit_) : L"";
                close();
                if (rename) host_.tellRenamed(host_.renameRecording(target_, name));
            }
            return 0;
        case WM_CTLCOLOREDIT: {
            const HDC dc = reinterpret_cast<HDC>(wParam);
            SetTextColor(dc, theme_.text.ToCOLORREF());
            SetBkColor(dc, theme_.field.ToCOLORREF());
            if (editBrush_) DeleteObject(editBrush_);
            editBrush_ = CreateSolidBrush(theme_.field.ToCOLORREF());
            return reinterpret_cast<LRESULT>(editBrush_);
        }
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
