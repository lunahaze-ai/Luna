#pragma once
#include <memory>
#include <optional>
#include <vector>

#include "ui/Host.h"
#include "ui/Theme.h"

namespace luna::ui {

// What opens from the tray icon, in the manner of Windows' own flyouts: a click
// shows one small sheet with the record button and the choices for it, a right
// click a plain menu. Either closes as soon as the user clicks elsewhere, and
// exists only while it is open.
//
// Everything is drawn into one picture. Every control is nevertheless a real, if
// invisible, Windows control below that picture, so the keyboard, screen readers
// and other assistive tools work as in any native dialog.
class ControlPanel {
public:
    enum class Page { Home, Menu, Screen, Quality, Settings };

    explicit ControlPanel(Host& host) : host_(host) {}
    ~ControlPanel() { destroy(); }

    // Opens next to `beside`, a rectangle on the screen.
    void open(const RECT& beside, Page page);
    bool isOpen() const { return window_ && !closing_; }
    // True shortly after it closed, when the click that closed it was on the icon.
    bool justClosed() const { return nowTicks() - closedAt_ < 300 * kTicksPerMs; }
    void refresh();
    // Keyboard navigation; returns true if the message was used.
    bool translate(MSG& message);

private:
    enum class Style { Primary, Button, Icon, Row, Choice, Switch, Back };
    struct Control {
        int id = 0;
        HWND window = nullptr;
        Style style{};
        gp::RectF box;  // in 96-DPI units
        std::wstring label, detail;
        wchar_t symbol = 0;
        bool opensPage = false;
        Tween hover, on;
    };

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK controlProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR self);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void destroy();
    void close();

    void build(bool animate);
    float measure();  // height of the sheet for the current page
    void buildHome(float y);
    void buildMenu(float y);
    void buildScreens(float y);
    void buildQualities(float y);
    void buildSettings(float y);
    void addPause(Style style, gp::RectF box);
    float divide(float y);
    float header(float y, const wchar_t* title);
    Control& add(int id, Style style, DWORD type, gp::RectF box, const std::wstring& label, wchar_t symbol = 0);
    Control& row(int id, float y, const std::wstring& label, wchar_t symbol);
    void check(Control& control);
    void focusFirst();

    void onCommand(int id);
    void choose(const Settings& settings);
    void showPage(Page page);
    void chooseFolder();

    void tick();
    void draw();
    void present();
    void drawCard(gp::Graphics& g, gp::RectF r, float radius);
    void drawPage(gp::Graphics& g);
    void drawStatus(gp::Graphics& g);
    void drawButton(gp::Graphics& g, Control& c, float hover, bool pressed, bool enabled);
    void drawMeter(gp::Graphics& g, float y, const wchar_t* name, wchar_t symbol, float level, bool available, Ticks heard);
    void drawControl(gp::Graphics& g, Control& c);
    void drawScreens(gp::Graphics& g, gp::RectF box, int id, gp::Color ink);
    RECT pixels(gp::RectF box) const;
    gp::RectF sheet() const;
    // The control under the pointer, or the one the keyboard is on.
    const Control* pointedAt() const;
    std::wstring screenName() const;
    int chosenScreen() const;  // the control id of the selected display

    Host& host_;
    HWND window_ = nullptr;
    std::optional<GraphicsRuntime> graphics_;
    Surface surface_;
    Theme theme_;
    UINT dpi_ = 96;
    UINT interval_ = 0;
    RECT beside_{};
    Page page_ = Page::Home;
    State builtFor_ = State::Idle;
    bool builtUndecided_ = false;
    std::vector<std::unique_ptr<Control>> controls_;
    std::vector<Display> displays_;
    std::vector<float> dividers_;

    bool downwards_ = false;     // the taskbar is at the top
    float height_ = 0;           // of the whole picture
    float sheetHeight_ = 0;
    float bodyY_ = 0;            // where the parts without controls start
    std::wstring title_;

    Tween appear_, content_{1}, sheetNow_;
    float microphone_ = 0, system_ = 0;
    bool closing_ = false;
    bool browsing_ = false;
    bool showFocus_ = false;
    Ticks closedAt_ = 0;
};

}  // namespace luna::ui
