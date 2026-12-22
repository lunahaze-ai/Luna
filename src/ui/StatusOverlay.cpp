#include "ui/StatusOverlay.h"

#include <windowsx.h>

namespace luna::ui {
namespace {

constexpr wchar_t kClass[] = L"LunaStatusOverlay";
constexpr UINT_PTR kTimer = 1;
// Sizes in 96-DPI units. The window is larger than the capsule so that the
// shadow and the changing width never need a resize.
constexpr float kWindowWidth = 440;
constexpr float kWindowHeight = 72;
constexpr float kMargin = 12;     // room for the shadow
constexpr float kHeight = 30;
constexpr float kQuestionHeight = 40;
constexpr float kTallHeight = 46;  // problems have a second line
constexpr float kGap = 10;        // to the screen edge
constexpr float kInset = 6;
constexpr float kOrb = 20;
constexpr float kButton = 22;
constexpr float kButtons = 2 * kButton + 4;
constexpr float kText = 12;
constexpr float kRestOpacity = 0.92f;  // steps back until the pointer comes near
constexpr Ticks kMessageTime = 4 * kTicksPerSecond;
constexpr Ticks kUndoTime = 8 * kTicksPerSecond;  // long enough to notice
constexpr Ticks kWarningTime = 7 * kTicksPerSecond;

constexpr wchar_t kQuestion[] = L"Keep this?";
constexpr float kDiscardWidth = 62;
constexpr float kSaveWidth = 54;

float seconds() { return static_cast<float>(nowTicks() % (3600 * kTicksPerSecond)) / kTicksPerSecond; }

MONITORINFO monitorAt(POINT p) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &info);
    return info;
}

}  // namespace

bool StatusOverlay::create() {
    if (window_) return true;
    if (!canKeepPrivate()) return false;
    WNDCLASSW windowClass{};
    windowClass.style = CS_DBLCLKS;
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = kClass;
    RegisterClassW(&windowClass);  // fails harmlessly from the second time on
    const RECT area = monitorAt(anchor_).rcWork;
    window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"Luna",
                              WS_POPUP, area.left, area.top, 1, 1, nullptr, nullptr, windowClass.hInstance, this);
    if (!window_) return false;
    if (!keepPrivate(window_)) {
        destroy();
        return false;
    }
    dpi_ = GetDpiForWindow(window_);
    graphics_.emplace();
    theme_ = Theme::floating();
    position_ = restingPlace(area, dpi_);
    appear_.jump(0);
    width_.jump(0);
    reveal_.jump(0);
    return true;
}

void StatusOverlay::destroy() {
    if (window_) DestroyWindow(window_);
    window_ = nullptr;
    interval_ = 0;
    surface_.reset();
    graphics_.reset();
    view_ = View::Hidden;
    inside_ = dragging_ = false;
    hot_ = pressed_ = Target::None;
}

StatusOverlay::View StatusOverlay::wantedView() const {
    if (messageUntil_) return View::Message;
    const State state = host_.session().state();
    if (state == State::Idle && host_.undecided()) return View::Question;
    // The open panel shows the same, so the capsule makes room for it.
    if (state == State::Idle || !host_.settings().floatingStatus || host_.panelOpen()) return View::Hidden;
    return isEnding(state) ? View::Saving : isPaused(state) ? View::Paused : View::Recording;
}

void StatusOverlay::setView(View view) {
    if (view == view_) return;
    if (view == View::Hidden) {
        appear_.set(0, theme_.motion ? 180 : 1);
        view_ = view;
        return;
    }
    if (view_ == View::Hidden && !appear_.active()) {
        // Follow the current monitor, scaling and theme each time it appears.
        SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        theme_ = Theme::floating();
    }
    appear_.set(1, theme_.motion ? 260 : 1);
    content_.jump(0);
    content_.set(1, theme_.motion ? 240 : 1);
    view_ = view;
    const std::wstring spoken = view == View::Message ? title_ + L". " + detail_ : view == View::Question ? std::wstring(L"Save this recording? Save or Discard. Both are also in Luna's menu.") : L"Luna: " + caption();
    SetWindowTextW(window_, spoken.c_str());
    // Lets screen readers announce the change without moving the focus.
    NotifyWinEvent(EVENT_SYSTEM_ALERT, window_, OBJID_CLIENT, CHILDID_SELF);
}

void StatusOverlay::refresh() {
    const View wanted = wantedView();
    if (wanted == View::Hidden && !window_) return;
    if (!create()) return;
    setView(wanted);
    tick();
}

bool StatusOverlay::notify(Light light, const std::wstring& title, const std::wstring& detail,
                           Offer offer) {
    if (!create()) return false;
    messageLight_ = light;
    title_ = title;
    detail_ = detail;
    offer_ = offer;
    messageUntil_ = nowTicks() + (offer == Offer::Undo ? kUndoTime : light == Light::Problem ? kWarningTime : kMessageTime);
    if (view_ == View::Message) view_ = View::Saving;  // animate from one message to the next
    setView(View::Message);
    tick();
    return true;
}

std::wstring StatusOverlay::caption() const {
    if (view_ == View::Paused) return L"Paused";
    if (view_ == View::Saving) return L"Saving";
    return host_.session().state() == State::Starting ? L"Starting" : L"Recording";
}

void StatusOverlay::tick() {
    if (!window_) return;
    if (messageUntil_ && nowTicks() > messageUntil_ && !inside_) {
        messageUntil_ = 0;
        setView(wantedView());
    }
    // The file may have been moved away in the meantime.
    if (view_ == View::Question && !host_.undecided()) setView(wantedView());
    if (view_ == View::Hidden && !appear_.active()) {
        destroy();
        return;
    }
    const AudioLevels& levels = host_.session().levels();
    const float now = view_ != View::Recording ? 0 : meter((std::max)(levels.microphone.load(), levels.system.load()));
    level_ = now > level_ ? now : level_ * 0.75f + now * 0.25f;
    reveal_.set(inside_ && (view_ == View::Recording || view_ == View::Paused) ? 1.0f : 0.0f, theme_.motion ? 200 : 1);
    const bool awake = inside_ || view_ == View::Message || view_ == View::Question || theme_.highContrast;
    strength_.set(awake ? 1.f : kRestOpacity, theme_.motion ? 200 : 1);
    render();
    schedule();
}

// Draws at full speed only during a transition; a running recording needs ten
// updates per second for the sound bars, everything else one.
void StatusOverlay::schedule() {
    const bool moving = appear_.active() || width_.active() || reveal_.active() || content_.active() ||
                        moveX_.active() || moveY_.active() || strength_.active();
    const UINT wanted = moving ? 15 : view_ == View::Saving && theme_.motion ? 33 : view_ == View::Recording ? 100 : 500;
    if (wanted == interval_) return;
    interval_ = wanted;
    SetTimer(window_, kTimer, wanted, nullptr);
}

POINT StatusOverlay::restingPlace(const RECT& area, UINT dpi) const {
    const auto px = [dpi](float v) { return static_cast<LONG>(std::lround(v * dpi / 96)); };
    const int slot = host_.settings().statusPlace;  // 0-2 top, 3-5 bottom; left, centre, right
    const LONG width = px(kWindowWidth);
    const LONG inset = px(kGap - kMargin);
    POINT p{};
    p.x = slot % 3 == 0 ? area.left + inset : slot % 3 == 1 ? (area.left + area.right - width) / 2 : area.right - inset - width;
    p.y = slot < 3 ? area.top + inset : area.bottom - inset - px(kWindowHeight);
    return p;
}

float StatusOverlay::contentWidth(gp::Graphics& g) const {
    const float before = kInset + kOrb + 7;
    if (view_ == View::Message) {
        float width = textWidth(g, title_, kText, Weight::Semibold);
        if (!detail_.empty()) {
            const float detail = textWidth(g, detail_, kText, Weight::Regular);
            width = tall() ? (std::max)(width, detail) : width + 6 + detail;
        }
        if (offer_ == Offer::Undo) width += textWidth(g, L"Undo", kText, Weight::Semibold) + 12;
        if (offer_ == Offer::Show) width += textWidth(g, L"Show", kText, Weight::Semibold) + 12;
        return (std::min)(before + width + 12, kWindowWidth - 2 * kMargin);
    }
    if (view_ == View::Question)
        return before + 5 + textWidth(g, kQuestion, kText, Weight::Semibold) + 10 + textWidth(g, facts(), kText, Weight::Regular) + 14 +
               kDiscardWidth + 6 + kSaveWidth + 8;
    if (view_ == View::Saving) return before + textWidth(g, L"Saving", kText, Weight::Semibold) + 12;
    // Fixed digits, so that the capsule does not twitch every second.
    std::wstring widest = formatClock(host_.session().duration());
    for (wchar_t& c : widest)
        if (c != L':') c = L'0';
    return before + textWidth(g, widest, kText, Weight::Semibold) + 12;
}

void StatusOverlay::drawButton(gp::Graphics& g, const gp::RectF& r, wchar_t symbol, bool hot, gp::Color ink) {
    if (hot) fillRound(g, r, r.Height / 2, theme_.cardHover);
    const gp::Color color = hot && theme_.highContrast ? theme_.accentText : ink;
    if (symbol) {
        drawText(g, std::wstring(1, symbol), r, 10, Weight::Symbol, color, Align::Center);
    } else {  // stop
        fillRound(g, {r.X + r.Width / 2 - 3.5f, r.Y + r.Height / 2 - 3.5f, 7, 7}, 1.5f, color);
    }
}

// The same eclipse as in the bar. Its halo swells with the sound being recorded.
void StatusOverlay::drawLight(gp::Graphics& g, const gp::RectF& box, float shown) const {
    Orb orb;
    orb.shown = shown;
    orb.onLight = theme_.window.GetG() > 128;
    if (view_ == View::Paused) {
        orb.light = Light::Paused;
        orb.mark = Mark::Pause;
    } else if (view_ == View::Saving) {
        orb.light = Light::Saving;
        orb.mark = Mark::None;
        orb.turn = theme_.motion ? std::fmod(seconds() * 0.9f, 1.f) : 0;
    } else if (view_ == View::Recording) {
        orb.light = Light::Recording;
        orb.glow = 0.35f + 0.65f * level_;
        orb.grow = level_;
        if (host_.session().soundOnly()) orb.mark = Mark::Sound;
    } else {
        orb.light = view_ == View::Question ? Light::Brand : messageLight_;
        orb.mark = view_ == View::Question ? (host_.session().soundOnly() ? Mark::Sound : Mark::Dot) : messageLight_ == Light::Saved ? Mark::Tick : messageLight_ == Light::Problem ? Mark::Alert : Mark::Dot;
    }
    drawOrb(g, box, orb);
}

void StatusOverlay::drawContent(gp::Graphics& g, const gp::RectF& pill) {
    const float shown = content_.value();
    const float x = pill.X + kInset + (view_ == View::Question ? 5 : 0) + kOrb + 7;
    pauseButton_ = stopButton_ = showButton_ = saveButton_ = discardButton_ = undoButton_ = {};
    drawLight(g, {x - 7 - kOrb, pill.Y + (pill.Height - kOrb) / 2, kOrb, kOrb}, shown);

    if (view_ == View::Question) {
        // Saving is the expected answer; discarding stays in the background.
        const float top = pill.Y + (pill.Height - 26) / 2;
        saveButton_ = {pill.GetRight() - 8 - kSaveWidth, top, kSaveWidth, 26};
        discardButton_ = {saveButton_.X - 6 - kDiscardWidth, top, kDiscardWidth, 26};
        const bool contrast = theme_.highContrast, save = hot_ == Target::Save, discard = hot_ == Target::Discard;
        fillRound(g, saveButton_, 13, fade(mix(theme_.accent, theme_.text, save && !contrast ? 0.2f : 0), shown));
        if (contrast && save) strokeRound(g, saveButton_, 13, theme_.text, 2);
        drawText(g, L"Save", saveButton_, kText, Weight::Semibold, fade(theme_.accentText, shown), Align::Center);
        if (discard) fillRound(g, discardButton_, 13, theme_.cardHover);
        drawText(g, L"Discard", discardButton_, kText, Weight::Semibold,
                 fade(contrast ? (discard ? theme_.accentText : theme_.text) : discard ? theme_.danger : theme_.textDim, shown), Align::Center);
        const float title = textWidth(g, kQuestion, kText, Weight::Semibold);
        drawText(g, kQuestion, {x, pill.Y, title + 2, pill.Height}, kText, Weight::Semibold, fade(theme_.text, shown));
        drawText(g, facts(), {x + title + 10, pill.Y, (std::max)(0.f, discardButton_.X - x - title - 10), pill.Height}, kText,
                 Weight::Regular, fade(theme_.textDim, shown));
        return;
    }
    if (view_ == View::Message) {
        float right = pill.GetRight() - 12;
        const auto button = [&](gp::RectF& box, const wchar_t* label, Target target) {
            const float w = textWidth(g, label, kText, Weight::Semibold) + 12;
            box = {right - w + 6, pill.Y + pill.Height / 2 - 10, w, 20};
            const bool hot = hot_ == target;
            if (hot) fillRound(g, box, 10, theme_.cardHover);
            const gp::Color ink = theme_.highContrast ? (hot ? theme_.accentText : theme_.text) : theme_.accent;
            drawText(g, label, box, kText, Weight::Semibold, fade(ink, shown), Align::Center);
            right -= w;
        };
        if (offer_ == Offer::Undo) button(undoButton_, L"Undo", Target::Undo);
        if (offer_ == Offer::Show) button(showButton_, L"Show", Target::Show);
        if (tall()) {
            drawText(g, title_, {x, pill.Y + 6, right - x, 17}, kText, Weight::Semibold, fade(theme_.text, shown));
            drawText(g, detail_, {x, pill.Y + 22, right - x, 17}, kText, Weight::Regular, fade(theme_.textDim, shown));
        } else {
            const float title = textWidth(g, title_, kText, Weight::Semibold);
            drawText(g, title_, {x, pill.Y, title + 2, pill.Height}, kText, Weight::Semibold, fade(theme_.text, shown));
            drawText(g, detail_, {x + title + 6, pill.Y, (std::max)(0.f, right - x - title - 6), pill.Height}, kText,
                     Weight::Regular, fade(theme_.textDim, shown));
        }
        return;
    }
    const std::wstring text = view_ == View::Saving ? L"Saving" : formatClock(host_.session().duration());
    drawText(g, text, {x, pill.Y, 80, pill.Height}, kText, Weight::Semibold,
             fade(view_ == View::Recording ? theme_.text : theme_.textDim, shown));

    const float reveal = reveal_.value();
    if (reveal > 0.05f) {
        const float top = pill.Y + (pill.Height - kButton) / 2;
        stopButton_ = {pill.GetRight() - 4 - kButton, top, kButton, kButton};
        pauseButton_ = {stopButton_.X - 2 - kButton, top, kButton, kButton};
        drawButton(g, pauseButton_, view_ == View::Paused ? L'\uE768' : L'\uE769', hot_ == Target::Pause, fade(theme_.text, reveal));
        drawButton(g, stopButton_, 0, hot_ == Target::Stop, fade(theme_.danger, reveal));
    }
}

void StatusOverlay::render() {
    const RECT area = monitorAt(anchor_).rcWork;
    if (!dragging_) {
        const POINT rest = restingPlace(area, dpi_);
        if (moveX_.active() || moveY_.active()) {
            position_ = {static_cast<LONG>(rest.x + moveX_.value()), static_cast<LONG>(rest.y + moveY_.value())};
        } else {
            position_ = rest;
        }
    }
    const UINT dpi = GetDpiForWindow(window_);
    if (dpi) dpi_ = dpi;
    const float k = dpi_ / 96.0f;
    const SIZE size{static_cast<LONG>(std::lround(kWindowWidth * k)), static_cast<LONG>(std::lround(kWindowHeight * k))};
    if (!surface_.resize(size.cx, size.cy)) return;
    // While fading out, the last picture stays as it is.
    if (view_ != View::Hidden) {
        const auto g = surface_.begin();
        g->ScaleTransform(k, k);
        const bool buttons = inside_ && (view_ == View::Recording || view_ == View::Paused);
        const float wanted = contentWidth(*g) + (buttons ? kButtons : 0);
        width_.target() == 0 ? width_.jump(wanted) : width_.set(wanted, theme_.motion ? 220 : 1);
        const float width = width_.value();
        const int column = host_.settings().statusPlace % 3;
        const float x = column == 0 ? kMargin : column == 1 ? (kWindowWidth - width) / 2 : kWindowWidth - kMargin - width;
        const float height = pillHeight();
        const float radius = tall() ? 14 : height / 2;
        pill_ = {x, host_.settings().statusPlace < 3 ? kMargin : kWindowHeight - kMargin - height, width, height};

        if (!theme_.highContrast) {
            for (int i = 1; i <= 5; ++i) {
                gp::RectF shadow = pill_;
                shadow.Inflate(i * 1.6f, i * 1.6f);
                shadow.Offset(0, 2);
                fillRound(*g, shadow, radius + i * 1.6f, rgb(0x000000, 0.055f));
            }
        }
        fillRound(*g, pill_, radius, theme_.window);
        strokeRound(*g, pill_, radius, theme_.highContrast ? theme_.text : theme_.stroke, 1);
        gp::GraphicsPath shape;
        addRoundRect(shape, pill_, radius);
        g->SetClip(&shape);
        drawContent(*g, pill_);
    }
    const float shown = appear_.value();
    const float slide = (1 - shown) * 6 * k * (host_.settings().statusPlace < 3 ? -1 : 1);
    POINT where{position_.x, position_.y + static_cast<LONG>(std::lround(slide))};
    SIZE extent = size;
    POINT origin{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, static_cast<BYTE>(std::lround(shown * strength_.value() * 255)), AC_SRC_ALPHA};
    UpdateLayeredWindow(window_, nullptr, &where, &extent, surface_.dc(), &origin, 0, &blend, ULW_ALPHA);
    if (!IsWindowVisible(window_)) ShowWindow(window_, SW_SHOWNOACTIVATE);
}

StatusOverlay::Target StatusOverlay::hit(POINT client) const {
    const gp::PointF p(client.x * 96.0f / dpi_, client.y * 96.0f / dpi_);
    if (pauseButton_.Contains(p)) return Target::Pause;
    if (stopButton_.Contains(p)) return Target::Stop;
    if (showButton_.Contains(p)) return Target::Show;
    if (saveButton_.Contains(p)) return Target::Save;
    if (discardButton_.Contains(p)) return Target::Discard;
    if (undoButton_.Contains(p)) return Target::Undo;
    return pill_.Contains(p) ? Target::Body : Target::None;
}

bool StatusOverlay::tall() const {
    return view_ == View::Message && messageLight_ == Light::Problem && !detail_.empty();
}

RECT StatusOverlay::workArea() const { return monitorAt(anchor_).rcWork; }

float StatusOverlay::pillHeight() const { return tall() ? kTallHeight : view_ == View::Question ? kQuestionHeight : kHeight; }

std::wstring StatusOverlay::facts() const {
    return formatClock(host_.session().duration()) + L"  \u2022  " + formatSize(host_.session().bytes());
}

RECT StatusOverlay::pillOnScreen() const {
    const float k = dpi_ / 96.0f;
    const LONG x = position_.x + std::lround(pill_.X * k);
    const LONG y = position_.y + std::lround(pill_.Y * k);
    return {x, y, x + std::lround(pill_.Width * k), y + std::lround(pill_.Height * k)};
}

void StatusOverlay::activate(Target target) {
    if (target == Target::Pause) {
        host_.togglePause();
    } else if (target == Target::Stop) {
        host_.toggleRecording();
    } else if (target == Target::Save) {
        host_.saveRecording();
    } else if (target == Target::Discard) {
        inside_ = false;
        host_.discardRecording();  // answers with a message that offers Undo
    } else if (target == Target::Undo) {
        host_.undoDiscard();  // answers with a message of its own
    } else if (target == Target::Show) {
        messageUntil_ = 1;
        inside_ = false;
        host_.showRecording();
    }
}

// Glides from where the user let go to the nearest of the six places.
void StatusOverlay::drop() {
    const float k = dpi_ / 96.0f;
    const POINT middle{position_.x + static_cast<LONG>((pill_.X + pill_.Width / 2) * k),
                       position_.y + static_cast<LONG>((pill_.Y + pill_.Height / 2) * k)};
    anchor_ = middle;
    const RECT area = monitorAt(middle).rcWork;
    const LONG third = (area.right - area.left) / 3;
    const int column = std::clamp(static_cast<int>((middle.x - area.left) / third), 0, 2);
    Settings settings = host_.settings();
    settings.statusPlace = column + (middle.y < (area.top + area.bottom) / 2 ? 0 : 3);

    const float before = pill_.X;
    host_.changeSettings(settings);
    const float after = column == 0 ? kMargin
                        : column == 1 ? (kWindowWidth - pill_.Width) / 2
                                      : kWindowWidth - kMargin - pill_.Width;
    const POINT rest = restingPlace(area, dpi_);
    moveX_.jump(position_.x + (before - after) * k - rest.x);
    moveY_.jump(static_cast<float>(position_.y - rest.y));
    moveX_.set(0, theme_.motion ? 320 : 1);
    moveY_.set(0, theme_.motion ? 320 : 1);
}

LRESULT StatusOverlay::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (message) {
        case WM_TIMER:
            tick();
            return 0;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_MOUSEMOVE: {
            if (!inside_) {
                inside_ = true;
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window_, 0};
                TrackMouseEvent(&track);
            }
            if (pressed_ == Target::Body) {
                POINT cursor{};
                GetCursorPos(&cursor);
                const POINT moved{cursor.x - grip_.x, cursor.y - grip_.y};
                if (!dragging_ && (std::abs(moved.x - position_.x) > 4 || std::abs(moved.y - position_.y) > 4)) dragging_ = true;
                if (dragging_) position_ = moved;
            } else {
                hot_ = hit(point);
            }
            tick();
            return 0;
        }
        case WM_MOUSELEAVE:
            inside_ = false;
            hot_ = Target::None;
            tick();
            return 0;
        case WM_LBUTTONDOWN: {
            pressed_ = hit(point);
            POINT cursor{};
            GetCursorPos(&cursor);
            grip_ = {cursor.x - position_.x, cursor.y - position_.y};
            SetCapture(window_);
            return 0;
        }
        case WM_LBUTTONUP: {
            const Target pressed = std::exchange(pressed_, Target::None);
            ReleaseCapture();
            if (std::exchange(dragging_, false)) {
                drop();
            } else if (pressed == hit(point)) {
                activate(pressed);
            }
            tick();
            return 0;
        }
        case WM_CAPTURECHANGED:
            pressed_ = Target::None;
            if (std::exchange(dragging_, false)) drop();
            return 0;
        case WM_LBUTTONDBLCLK:
            if (hit(point) == Target::Body) host_.showPanel(pillOnScreen(), false);
            return 0;
        case WM_RBUTTONUP:
            host_.showPanel(pillOnScreen(), true);
            return 0;
        case WM_SETTINGCHANGE:
        case WM_DISPLAYCHANGE:
            theme_ = Theme::floating();
            tick();
            return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK StatusOverlay::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
    }
    auto* self = reinterpret_cast<StatusOverlay*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || self->window_ != window) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}

}  // namespace luna::ui
