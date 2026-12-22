#include "ui/Graphics.h"

namespace luna::ui {
namespace {

int runtimeUsers = 0;
ULONG_PTR runtimeToken = 0;

const wchar_t* familyName(Weight weight) {
    switch (weight) {
        case Weight::Semibold:
            return L"Segoe UI Semibold";
        case Weight::Symbol:
            return L"Segoe MDL2 Assets";
        default:
            return L"Segoe UI";
    }
}

template <class Use>
void withFont(float size, Weight weight, Use&& use) {
    const gp::FontFamily family(familyName(weight));
    const gp::FontFamily fluent(weight == Weight::Symbol ? L"Segoe Fluent Icons" : nullptr);  // Windows 11
    if (weight == Weight::Symbol && fluent.IsAvailable()) {
        use(gp::Font(&fluent, size, gp::FontStyleRegular, gp::UnitPixel));
    } else if (family.IsAvailable()) {
        use(gp::Font(&family, size, gp::FontStyleRegular, gp::UnitPixel));
    } else {
        use(gp::Font(gp::FontFamily::GenericSansSerif(), size, gp::FontStyleRegular, gp::UnitPixel));
    }
}

}  // namespace

GraphicsRuntime::GraphicsRuntime() {
    if (runtimeUsers++) return;
    const gp::GdiplusStartupInput input;
    gp::GdiplusStartup(&runtimeToken, &input, nullptr);
}

GraphicsRuntime::~GraphicsRuntime() {
    if (--runtimeUsers == 0) gp::GdiplusShutdown(runtimeToken);
}

bool Surface::resize(int width, int height) {
    if (dc_ && size_.cx == width && size_.cy == height) return true;
    reset();
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    dc_ = CreateCompatibleDC(nullptr);
    bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits_), nullptr, 0);
    if (!bitmap_) {
        reset();
        return false;
    }
    previous_ = SelectObject(dc_, bitmap_);
    size_ = {width, height};
    view_.reset(new gp::Bitmap(width, height, width * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(bits_)));
    return true;
}

void Surface::reset() {
    view_.reset();
    if (previous_) SelectObject(dc_, previous_);
    if (bitmap_) DeleteObject(bitmap_);
    if (dc_) DeleteDC(dc_);
    dc_ = nullptr;
    bitmap_ = nullptr;
    previous_ = nullptr;
    bits_ = nullptr;
    size_ = {};
}

void Surface::makeOpaque(RECT area) {
    const RECT all{0, 0, size_.cx, size_.cy};
    IntersectRect(&area, &area, &all);
    for (LONG y = area.top; y < area.bottom; ++y)
        for (LONG x = area.left; x < area.right; ++x) bits_[y * size_.cx + x] |= 0xFF000000;
}

std::unique_ptr<gp::Graphics> Surface::begin() {
    std::unique_ptr<gp::Graphics> g(new gp::Graphics(view_.get()));
    g->Clear(gp::Color(0, 0, 0, 0));
    g->SetSmoothingMode(gp::SmoothingModeAntiAlias);
    g->SetPixelOffsetMode(gp::PixelOffsetModeHalf);
    g->SetTextRenderingHint(gp::TextRenderingHintAntiAlias);
    return g;
}

gp::Color rgb(uint32_t hex, float alpha) {
    return gp::Color(static_cast<BYTE>(std::clamp(alpha, 0.0f, 1.0f) * 255 + 0.5f), static_cast<BYTE>(hex >> 16),
                     static_cast<BYTE>(hex >> 8), static_cast<BYTE>(hex));
}

gp::Color mix(gp::Color a, gp::Color b, float t) {
    const auto blend = [t](BYTE x, BYTE y) { return static_cast<BYTE>(x + (y - x) * std::clamp(t, 0.0f, 1.0f) + 0.5f); };
    return gp::Color(blend(a.GetA(), b.GetA()), blend(a.GetR(), b.GetR()), blend(a.GetG(), b.GetG()),
                     blend(a.GetB(), b.GetB()));
}

gp::Color fade(gp::Color c, float alpha) {
    return gp::Color(static_cast<BYTE>(c.GetA() * std::clamp(alpha, 0.0f, 1.0f) + 0.5f), c.GetR(), c.GetG(), c.GetB());
}

void addRoundRect(gp::GraphicsPath& path, gp::RectF r, float radius) {
    const float d = (std::min)({radius * 2, r.Width, r.Height});
    if (d <= 0) {
        path.AddRectangle(r);
        return;
    }
    path.StartFigure();
    path.AddArc(r.X, r.Y, d, d, 180, 90);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    path.CloseFigure();
}

void fillRound(gp::Graphics& g, gp::RectF r, float radius, gp::Color color) {
    if (r.Width <= 0 || r.Height <= 0) return;
    gp::GraphicsPath path;
    addRoundRect(path, r, radius);
    const gp::SolidBrush brush(color);
    g.FillPath(&brush, &path);
}

void strokeRound(gp::Graphics& g, gp::RectF r, float radius, gp::Color color, float width) {
    gp::GraphicsPath path;
    r.Inflate(-width / 2, -width / 2);
    addRoundRect(path, r, radius - width / 2);
    const gp::Pen pen(color, width);
    g.DrawPath(&pen, &path);
}

void drawText(gp::Graphics& g, const std::wstring& text, gp::RectF r, float size, Weight weight, gp::Color color,
              Align align) {
    gp::StringFormat format(gp::StringFormat::GenericTypographic());
    format.SetFormatFlags(gp::StringFormatFlagsNoWrap | gp::StringFormatFlagsMeasureTrailingSpaces);
    format.SetTrimming(gp::StringTrimmingEllipsisCharacter);
    format.SetLineAlignment(gp::StringAlignmentCenter);
    format.SetAlignment(align == Align::Left     ? gp::StringAlignmentNear
                        : align == Align::Center ? gp::StringAlignmentCenter
                                                 : gp::StringAlignmentFar);
    const gp::SolidBrush brush(color);
    withFont(size, weight, [&](const gp::Font& font) {
        g.DrawString(text.c_str(), static_cast<INT>(text.size()), &font, r, &format, &brush);
    });
}

float textWidth(gp::Graphics& g, const std::wstring& text, float size, Weight weight) {
    gp::StringFormat format(gp::StringFormat::GenericTypographic());
    format.SetFormatFlags(gp::StringFormatFlagsNoWrap | gp::StringFormatFlagsMeasureTrailingSpaces);
    gp::RectF box;
    withFont(size, weight, [&](const gp::Font& font) {
        g.MeasureString(text.c_str(), static_cast<INT>(text.size()), &font, gp::PointF(0, 0), &format, &box);
    });
    return std::ceil(box.Width);
}

}  // namespace luna::ui
