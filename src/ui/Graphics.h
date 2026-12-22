#pragma once
// GDI+ with the few helpers Luna's interface needs. It ships with Windows, draws
// anti-aliased vector shapes in software and is loaded only while something of
// Luna is on screen.
#include "platform/Common.h"

#include <objidl.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>

namespace luna::ui {

namespace gp = Gdiplus;

// Keeps GDI+ running while at least one instance exists. UI thread only.
class GraphicsRuntime {
public:
    GraphicsRuntime();
    ~GraphicsRuntime();
    GraphicsRuntime(const GraphicsRuntime&) = delete;
    GraphicsRuntime& operator=(const GraphicsRuntime&) = delete;
};

// A 32-bit premultiplied bitmap that GDI and GDI+ can both draw into.
class Surface {
public:
    ~Surface() { reset(); }
    bool resize(int width, int height);
    void reset();
    HDC dc() const { return dc_; }
    int width() const { return size_.cx; }
    int height() const { return size_.cy; }
    void makeOpaque(RECT area);
    const uint32_t* pixels() const { return bits_; }
    std::unique_ptr<gp::Graphics> begin();  // cleared to transparent

private:
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ previous_ = nullptr;
    uint32_t* bits_ = nullptr;
    SIZE size_{};
    std::unique_ptr<gp::Bitmap> view_;
};

gp::Color rgb(uint32_t hex, float alpha = 1);
gp::Color mix(gp::Color a, gp::Color b, float t);
gp::Color fade(gp::Color c, float alpha);

void addRoundRect(gp::GraphicsPath& path, gp::RectF r, float radius);
void fillRound(gp::Graphics& g, gp::RectF r, float radius, gp::Color color);
void strokeRound(gp::Graphics& g, gp::RectF r, float radius, gp::Color color, float width);

enum class Weight { Regular, Semibold, Symbol };
enum class Align { Left, Center, Right };
// One line, vertically centred in `r`, shortened with an ellipsis if necessary.
void drawText(gp::Graphics& g, const std::wstring& text, gp::RectF r, float size, Weight weight, gp::Color color,
              Align align = Align::Left);
float textWidth(gp::Graphics& g, const std::wstring& text, float size, Weight weight);

}  // namespace luna::ui
