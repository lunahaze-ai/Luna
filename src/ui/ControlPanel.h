#pragma once
#include <memory>
#include <optional>
#include <vector>

#include "ui/Host.h"
#include "ui/Moon.h"
#include "ui/Theme.h"

namespace luna::ui {

std::wstring fileStem(const std::wstring& path);  // the name without folder and extension
std::wstring renameProblem(HRESULT error);         // in a few words

// A small bar with the record button and, above it, the menu. Opens from the tray
// icon or the floating status and closes as soon as the user clicks elsewhere. It
// exists only while it is open.
//
// Everything is drawn into one see-through picture. Every control is nevertheless
// a real, if invisible, Windows control below that picture, so the keyboard,
// screen readers and other assistive tools work as in any native dialog.
class ControlPanel {
public:
    enum class Page { Bar, Menu, Screen, Quality, Settings, Rename };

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
    enum class Style { Orb, Circle, Row, Choice, Switch, Back, Save, Discard };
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
    float measure();                 // height of the menu for the current page
    void buildMenu(float y);
    void buildScreens(float y);
    void buildQualities(float y);
    void buildSettings(float y);
    void buildRename(float y);
    void buildBar();
    float header(float y, const wchar_t* title, bool back = true);
    Control& add(int id, Style style, DWORD type, gp::RectF box, const std::wstring& label, wchar_t symbol = 0);
    Control& row(int id, float y, const std::wstring& label, wchar_t symbol);
    void check(Control& control);
    void focusFirst();

    void onCommand(int id);
    void choose(const Settings& settings);
    void showPage(Page page);
    void chooseFolder();
    bool nameEdited() const;
    void saveName();

    void tick();
    void draw();
    void present();
    void drawCard(gp::Graphics& g, gp::RectF r, float radius);
    void drawMenu(gp::Graphics& g);
    void drawBar(gp::Graphics& g);
    void drawMeter(gp::Graphics& g, float y, const wchar_t* name, wchar_t symbol, float level, bool available, Ticks heard);
    void drawControl(gp::Graphics& g, Control& c);
    void drawScreens(gp::Graphics& g, gp::RectF box, int id, gp::Color ink);
    void drawField();
    RECT pixels(gp::RectF box) const;
    gp::RectF menuCard() const;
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
    Page page_ = Page::Bar;
    State builtFor_ = State::Idle;
    std::vector<std::unique_ptr<Control>> controls_;
    std::vector<Display> displays_;
    std::vector<float> dividers_;

    bool hasBar_ = true;
    bool downwards_ = false;     // near the top of the screen the menu hangs below the bar
    float height_ = 0;           // of the whole picture
    float menuHeight_ = 0;
    float bodyY_ = 0;            // where the parts without controls start
    std::wstring title_;
    gp::RectF bar_;

    // Page::Rename
    HWND edit_ = nullptr;
    HFONT editFont_ = nullptr;
    HBRUSH editBrush_ = nullptr;
    gp::RectF field_;
    Ticks typedAt_ = 0;
    std::wstring target_;   // the file being renamed
    std::wstring problem_;  // why the last attempt failed

    Tween appear_, content_{1}, menuNow_;
    float microphone_ = 0, system_ = 0;
    bool closing_ = false;
    bool browsing_ = false;
    bool showFocus_ = false;
    Ticks closedAt_ = 0;
};

}  // namespace luna::ui
