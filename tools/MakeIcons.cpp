// Draws Luna's icons.
//   MakeIcons <resources\icons> <docs\logo.png>          writes the .ico files and the logo
//   MakeIcons <folder> <logo.png> --png                  also writes a contact sheet
//
// The logo is an L, the corner of a screen, around a record light. Every curve
// next to the light shares its centre. Each size is drawn on its own, with the
// L on whole pixels. In the tray, the light itself shows the state.
#include "ui/Moon.h"

#include <shlwapi.h>

#include <cstdio>
#include <vector>

using namespace luna;
using namespace luna::ui;

namespace {

CLSID pngEncoder() {
    UINT count = 0, bytes = 0;
    gp::GetImageEncodersSize(&count, &bytes);
    std::vector<BYTE> data(bytes);
    auto* codecs = reinterpret_cast<gp::ImageCodecInfo*>(data.data());
    gp::GetImageEncoders(count, bytes, codecs);
    for (UINT i = 0; i < count; ++i)
        if (!wcscmp(codecs[i].MimeType, L"image/png")) return codecs[i].Clsid;
    return {};
}

// The logo in pixels of the finished icon.
struct Shape {
    float a, b;      // the outer edges
    float width;     // of the L
    float gap;       // between the L and the light
    float r, x, y;   // the light
    explicit Shape(int size) {
        const float s = float(size);
        a = std::floor(s / 16);
        b = s - a;
        width = std::round(s / 4);
        gap = (std::max)(1.5f, s * 1.5f / 16);
        r = (b - a - width - gap) / 2;
        x = b - r;
        y = a + r;
    }
};

void corner(gp::GraphicsPath& path, float x0, float y0, float x, float y, float x1, float y1) {
    path.AddBezier(x0, y0, x0 + (x - x0) * 2 / 3, y0 + (y - y0) * 2 / 3, x1 + (x - x1) * 2 / 3, y1 + (y - y1) * 2 / 3, x1, y1);
}

void drawLetter(gp::Graphics& g, const Shape& k, float s) {
    const float a = k.a, b = k.b, end = s * 1.5f / 16, heel = s * 5.5f / 16;
    const float right = a + k.width, top = b - k.width, inner = k.r + k.gap;
    gp::GraphicsPath path;
    corner(path, a, a + end, a, a, a + end, a);
    corner(path, right - end, a, right, a, right, a + end);
    path.AddArc(k.x - inner, k.y - inner, 2 * inner, 2 * inner, 180, -90);
    corner(path, b - end, top, b, top, b, top + end);
    corner(path, b, b - end, b, b, b - end, b);
    path.AddArc(a, b - 2 * heel, 2 * heel, 2 * heel, 90, 90);
    path.CloseFigure();
    gp::LinearGradientBrush base(gp::PointF(0, 0), gp::PointF(s * 0.85f, s), rgb(0x0FA3AD), rgb(0x0B7299));
    g.FillPath(&base, &path);
    // The light falls on the inside of the L.
    const float reach = s * 9.5f / 16;
    gp::GraphicsPath circle;
    circle.AddEllipse(k.x - reach, k.y - reach, 2 * reach, 2 * reach);
    gp::PathGradientBrush glow(&circle);
    const gp::Color colours[] = {gp::Color(0, 0x5F, 0xE6, 0xDC), gp::Color(185, 0x5F, 0xE6, 0xDC), gp::Color(185, 0x5F, 0xE6, 0xDC)};
    const gp::REAL places[] = {0, 0.5f, 1};
    glow.SetInterpolationColors(colours, places, 3);
    g.FillPath(&glow, &path);
}

// Marks sit on whole pixels, or they blur in the tray.
float whole(float length) { return (std::max)(1.f, std::round(length)); }

// Colour and mark say the same, for people who cannot tell the colours apart.
void drawLight(gp::Graphics& g, const Shape& k, Light light) {
    uint32_t from = 0x5FE3D0, to = 0x10A898;
    if (light == Light::Recording) from = 0xFF5C6C, to = 0xF0193A;
    if (light == Light::Paused) from = 0xFFC94D, to = 0xF5A000;
    if (light == Light::Saving) from = 0x6AA8FF, to = 0x2B74F5;
    if (light == Light::Problem) from = 0xFF9A4D, to = 0xF2600C;
    const float r = k.r, x = k.x, y = k.y;
    gp::LinearGradientBrush fill(gp::PointF(x - r, y - r * 1.05f), gp::PointF(x + r * 0.5f, y + r * 1.05f), rgb(from), rgb(to));
    fill.SetWrapMode(gp::WrapModeTileFlipXY);
    g.FillEllipse(&fill, x - r, y - r, 2 * r, 2 * r);
    const gp::SolidBrush white(rgb(0xFFFFFF)), ink(rgb(0x2A1500));
    if (light == Light::Recording) {
        const float d = 0.36f * r;
        g.FillEllipse(&white, x - d, y - d, 2 * d, 2 * d);
    } else if (light == Light::Paused) {
        const float w = whole(0.24f * r), h = whole(0.9f * r), between = whole(0.32f * r);
        const float left = std::round(x - w - between / 2), up = std::round(y - h / 2);
        g.FillRectangle(&ink, left, up, w, h);
        g.FillRectangle(&ink, left + w + between, up, w, h);
    } else if (light == Light::Saving) {
        gp::Pen pen(rgb(0xFFFFFF), 0.24f * r);  // an arrow down
        pen.SetLineCap(gp::LineCapRound, gp::LineCapRound, gp::DashCapFlat);
        pen.SetLineJoin(gp::LineJoinRound);
        g.DrawLine(&pen, x, y - 0.5f * r, x, y + 0.45f * r);
        const gp::PointF tip[] = {{x - 0.4f * r, y + 0.07f * r}, {x, y + 0.47f * r}, {x + 0.4f * r, y + 0.07f * r}};
        g.DrawLines(&pen, tip, 3);
    } else if (light == Light::Problem) {
        const float w = whole(0.26f * r), h = whole(0.72f * r), space = whole(0.16f * r);
        const float left = std::round(x - w / 2), up = std::round(y - (h + space + w) / 2);
        g.FillRectangle(&ink, left, up, w, h);
        g.FillRectangle(&ink, left, up + h + space, w, w);
    }
}

// Drawn eight times as large and averaged: smoother edges than GDI+ makes.
std::unique_ptr<gp::Bitmap> render(int size, Light light) {
    constexpr int kFine = 8;
    const int large = size * kFine;
    gp::Bitmap fine(large, large, PixelFormat32bppPARGB);
    {
        gp::Graphics g(&fine);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
        g.ScaleTransform(float(kFine), float(kFine));
        const Shape shape(size);
        drawLetter(g, shape, float(size));
        drawLight(g, shape, light);
    }
    std::unique_ptr<gp::Bitmap> bitmap(new gp::Bitmap(size, size, PixelFormat32bppPARGB));
    gp::BitmapData in{}, out{};
    const gp::Rect all(0, 0, large, large), target(0, 0, size, size);
    fine.LockBits(&all, gp::ImageLockModeRead, PixelFormat32bppPARGB, &in);
    bitmap->LockBits(&target, gp::ImageLockModeWrite, PixelFormat32bppPARGB, &out);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            for (int c = 0; c < 4; ++c) {
                int sum = 0;
                for (int v = 0; v < kFine; ++v)
                    for (int u = 0; u < kFine; ++u)
                        sum += static_cast<const BYTE*>(in.Scan0)[(y * kFine + v) * in.Stride + (x * kFine + u) * 4 + c];
                static_cast<BYTE*>(out.Scan0)[y * out.Stride + x * 4 + c] = BYTE((sum + kFine * kFine / 2) / (kFine * kFine));
            }
        }
    }
    fine.UnlockBits(&in);
    bitmap->UnlockBits(&out);
    return bitmap;
}

std::vector<BYTE> png(gp::Bitmap& bitmap) {
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(nullptr, 0));
    const CLSID id = pngEncoder();
    bitmap.Save(stream.Get(), &id);
    STATSTG stat{};
    stream->Stat(&stat, STATFLAG_NONAME);
    std::vector<BYTE> data(stat.cbSize.LowPart);
    stream->Seek({}, STREAM_SEEK_SET, nullptr);
    ULONG read = 0;
    stream->Read(data.data(), ULONG(data.size()), &read);
    return data;
}

void writeIcon(const std::wstring& path, Light light, const std::vector<int>& sizes) {
    std::vector<std::vector<BYTE>> images;
    for (int size : sizes) images.push_back(png(*render(size, light)));
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb")) exit(1);
    const WORD header[] = {0, 1, WORD(sizes.size())};
    fwrite(header, 1, sizeof(header), f);
    DWORD offset = DWORD(6 + 16 * sizes.size());
    for (size_t i = 0; i < sizes.size(); ++i) {
        const BYTE side = BYTE(sizes[i] >= 256 ? 0 : sizes[i]);
        const BYTE bytes[] = {side, side, 0, 0, 1, 0, 32, 0};
        const DWORD words[] = {DWORD(images[i].size()), offset};
        fwrite(bytes, 1, 8, f);
        fwrite(words, 1, 8, f);
        offset += words[0];
    }
    for (const auto& image : images) fwrite(image.data(), 1, image.size(), f);
    fclose(f);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) return 2;
    const std::wstring folder = std::wstring(argv[1]) + L"\\";
    const GraphicsRuntime runtime;
    const std::vector<int> tray = {16, 20, 24, 28, 32, 40, 48};
    writeIcon(folder + L"luna.ico", Light::Brand, {16, 20, 24, 32, 40, 48, 64, 128, 256});
    writeIcon(folder + L"ready.ico", Light::Ready, tray);
    writeIcon(folder + L"recording.ico", Light::Recording, tray);
    writeIcon(folder + L"paused.ico", Light::Paused, tray);
    writeIcon(folder + L"saving.ico", Light::Saving, tray);
    writeIcon(folder + L"error.ico", Light::Problem, tray);
    const CLSID id = pngEncoder();
    if (render(512, Light::Brand)->Save(argv[2], &id) != gp::Ok) return 1;
    if (argc < 4) return 0;

    gp::Bitmap sheet(1240, 680, PixelFormat32bppARGB);
    gp::Graphics g(&sheet);
    const gp::SolidBrush dark(rgb(0x1C1C1C)), light(rgb(0xF3F3F3));
    g.FillRectangle(&light, 0, 0, 1240, 340);
    g.FillRectangle(&dark, 0, 340, 1240, 340);
    g.SetInterpolationMode(gp::InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
    const Light lights[] = {Light::Ready, Light::Recording, Light::Paused, Light::Saving, Light::Problem};
    for (int half = 0; half < 2; ++half) {
        for (int i = 0; i < 5; ++i) {
            float x = 20.f + i * 244;
            const float y = 14.f + half * 340;
            g.DrawImage(render(128, lights[i]).get(), x, y, 128.f, 128.f);
            for (int s : {16, 20, 24}) {  // enlarged to check the pixels
                g.DrawImage(render(s, lights[i]).get(), x + (s == 16 ? 0 : s == 20 ? 74 : 150), y + 140, s * 4.f - (s == 24 ? 16 : 0), s * 4.f - (s == 24 ? 16 : 0));
            }
            for (int s : {16, 20, 24, 32, 40, 48}) {
                g.DrawImage(render(s, lights[i]).get(), x, y + 260, float(s), float(s));
                x += s + 8;
            }
        }
    }
    sheet.Save((folder + L"sheet.png").c_str(), &id);
    return 0;
}
