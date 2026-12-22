#pragma once
#include "ui/Graphics.h"

namespace luna::ui {

// Colours and motion preferences, taken from the Windows settings.
struct Theme {
    bool dark = true;
    bool highContrast = false;
    bool motion = true;  // false when the user turned animation effects off

    gp::Color window, card, cardHover, stroke;
    gp::Color field;                 // text input; opaque
    gp::Color track, knob;           // switches and meters
    gp::Color text, textDim;
    gp::Color accent, accentText;    // selected items
    gp::Color danger, warning;

    static Theme panel();     // follows light, dark and high contrast
    static Theme floating();  // the floating status is always dark, except in high contrast
};

// Hides a window from recordings, screenshots and screen sharing. False if this
// version of Windows cannot do so; the window must then not be shown.
bool keepPrivate(HWND window);
bool canKeepPrivate();

// A value that glides to its target.
class Tween {
public:
    explicit Tween(float value = 0) : from_(value), to_(value) {}
    void set(float target, int milliseconds);
    void jump(float value) { from_ = to_ = value; duration_ = 0; }
    float value() const;
    float target() const { return to_; }
    bool active() const;

private:
    float from_, to_;
    Ticks start_ = 0;
    Ticks duration_ = 0;
};

std::wstring formatClock(Ticks duration);  // 4:05 or 1:04:05
std::wstring formatSize(uint64_t bytes);
// Maps a linear peak to 0..1 on a scale that matches hearing.
float meter(float peak);

}  // namespace luna::ui
