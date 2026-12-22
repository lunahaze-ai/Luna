#pragma once
#include <optional>

#include "ui/Host.h"
#include "ui/Moon.h"
#include "ui/Theme.h"

namespace luna::ui {

// The floating status: a tiny capsule with a light, the time and, briefly, short
// messages. Only the person at the computer sees it. It never takes the keyboard
// focus, can be dragged to six places per monitor, and reveals its buttons when
// the pointer is over it.
class StatusOverlay {
public:
    // The button in a message: show the recording in its folder, or take back
    // discarding it.
    enum class Offer { None, Show, Undo };

    explicit StatusOverlay(Host& host) : host_(host) {}
    ~StatusOverlay() { destroy(); }

    // The capsule appears on the monitor nearest to this point.
    void setAnchor(POINT anchor) { anchor_ = anchor; }
    // Call after every change of state or settings.
    void refresh();
    void dismiss() { messageUntil_ = 0; }  // the message; call refresh() afterwards
    RECT workArea() const;  // of its monitor
    bool visible() const { return window_ != nullptr; }
    // Shows a message for a few seconds. False if messages cannot be kept private.
    bool notify(Light light, const std::wstring& title, const std::wstring& detail, Offer offer = Offer::None);
    // True while the message with this offer can still be clicked.
    bool offers(Offer offer) const { return messageUntil_ && offer_ == offer; }

private:
    // Question: save or discard? It stays until it is answered.
    enum class View { Hidden, Recording, Paused, Saving, Question, Message };
    enum class Target { None, Body, Pause, Stop, Show, Save, Discard, Undo };

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    bool create();
    void destroy();
    View wantedView() const;
    void setView(View view);
    void tick();
    void schedule();
    void render();
    void drawContent(gp::Graphics& g, const gp::RectF& pill);
    void drawButton(gp::Graphics& g, const gp::RectF& r, wchar_t symbol, bool hot, gp::Color ink);
    void drawLight(gp::Graphics& g, const gp::RectF& box, float shown) const;
    RECT pillOnScreen() const;
    bool tall() const;
    float pillHeight() const;
    float contentWidth(gp::Graphics& g) const;
    std::wstring caption() const;
    std::wstring facts() const;  // length and size of the last recording
    POINT restingPlace(const RECT& area, UINT dpi) const;
    void drop();
    Target hit(POINT client) const;
    void activate(Target target);

    Host& host_;
    HWND window_ = nullptr;
    std::optional<GraphicsRuntime> graphics_;
    Surface surface_;
    Theme theme_;
    POINT anchor_{};
    UINT dpi_ = 96;
    UINT interval_ = 0;

    View view_ = View::Hidden;
    std::wstring title_, detail_;
    Offer offer_ = Offer::None;
    Light messageLight_ = Light::Brand;
    Ticks messageUntil_ = 0;

    Tween strength_{1}, appear_, width_, reveal_, content_{1}, moveX_, moveY_;
    float level_ = 0;
    Target hot_ = Target::None;
    Target pressed_ = Target::None;
    bool inside_ = false;
    bool dragging_ = false;
    POINT grip_{};
    POINT position_{};
    gp::RectF pill_, pauseButton_, stopButton_, showButton_, saveButton_, discardButton_, undoButton_;  // in 96-DPI units
};

}  // namespace luna::ui
