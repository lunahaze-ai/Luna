// Makes Luna's icons from the artwork.
//   MakeIcons <resources\icons> <logo.png>          writes the .ico files
//   MakeIcons <folder> <logo.png> --png             also writes a contact sheet
//
// From 40 pixels up, an icon is the artwork itself. Below that its lashes and
// outlines would blur, so it is redrawn from the same shapes with fewer, larger
// details. In the tray her hair clip is the status light: it grows, changes
// colour and carries a mark, so that states differ by more than colour.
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

constexpr int kArtworkFrom = 40;
// The logo inside the artwork, and the units of the shapes below.
const gp::RectF kLogo(62, 106, 1123, 1047);
std::unique_ptr<gp::Bitmap> artwork;

using Curve = std::initializer_list<gp::PointF>;  // a start, then three points per Bezier curve
void fill(gp::Graphics& g, Curve points, uint32_t colour) {
    gp::GraphicsPath path;
    path.AddBeziers(points.begin(), int(points.size()));
    path.CloseFigure();
    const gp::SolidBrush brush(rgb(colour));
    g.FillPath(&brush, &path);
}
void disc(gp::Graphics& g, float x, float y, float rx, float ry, uint32_t colour) {
    const gp::SolidBrush brush(rgb(colour));
    g.FillEllipse(&brush, x - rx, y - ry, 2 * rx, 2 * ry);
}

constexpr uint32_t kOutline = 0x38005E, kHair = 0x460080, kShine = 0xC086FF, kSkin = 0xFDE3D1, kCheek = 0xFBAFA4, kClip = 0xFF0020;

void silhouette(gp::GraphicsPath& path) {
    const gp::PointF points[] = {{625, 106}, {320, 106}, {62, 430}, {62, 745}, {62, 985}, {205, 1145}, {405, 1129}, {398, 1118}, {392, 1108}, {387, 1098},
                                 {460, 1138}, {530, 1152}, {618, 1152}, {705, 1152}, {780, 1138}, {851, 1104}, {846, 1112}, {840, 1121}, {835, 1130},
                                 {1045, 1142}, {1185, 985}, {1185, 745}, {1185, 430}, {940, 106}, {625, 106}};
    path.AddBeziers(points, ARRAYSIZE(points));
    path.CloseFigure();
}

// A pale edge keeps the dark hair visible on a dark taskbar. `px` is the size of
// one pixel in logo units.
void drawEdge(gp::Graphics& g, float px) {
    gp::GraphicsPath head;
    silhouette(head);
    gp::Pen edge(rgb(0xD9C2FF), 1.7f * px);
    edge.SetLineJoin(gp::LineJoinRound);
    g.DrawPath(&edge, &head);
}

void drawSmall(gp::Graphics& g, float px, bool clip) {
    gp::GraphicsPath head;
    silhouette(head);
    const gp::SolidBrush hair(rgb(kHair));
    g.FillPath(&hair, &head);
    fill(g, {{220, 556}, {420, 560}, {480, 250}, {770, 250}, {880, 250}, {935, 330}, {915, 420}, {890, 560}, {700, 675}, {500, 675}, {390, 672}, {290, 630}, {220, 556}}, kShine);
    fill(g, {{830, 485}, {775, 600}, {670, 700}, {495, 700}, {425, 700}, {370, 685}, {318, 660}, {285, 705}, {268, 750}, {268, 805}, {268, 985}, {430, 1118}, {622, 1118},
             {815, 1118}, {976, 985}, {976, 805}, {976, 690}, {850, 610}, {830, 485}}, kSkin);
    const float eye = (std::max)(74.f, 1.0f * px);
    for (const float x : {462.f, 788.f}) {
        disc(g, x, 850, eye, (std::max)(112.f, 1.5f * px), kOutline);
        if (px < 50) disc(g, x + (x < 600 ? 20 : -20), 812, 0.5f * px, 0.5f * px, 0xFFFFFF);
    }
    if (px < 58) {
        disc(g, 372, 985, 62, 44, kCheek);
        disc(g, 878, 985, 62, 44, kCheek);
    }
    if (px < 50) {
        gp::Pen smile(rgb(kOutline), (std::max)(18.f, 0.8f * px));
        smile.SetLineCap(gp::LineCapRound, gp::LineCapRound, gp::DashCapFlat);
        g.DrawArc(&smile, 570, 925, 110, 66, 25, 130);
    }
    if (clip) {
        const float r = (std::max)(112.f, 1.75f * px);
        disc(g, 965, 430, r + 0.7f * px, r + 0.7f * px, kOutline);
        disc(g, 965, 430, r, r, kClip);
        if (px < 50) disc(g, 965 - 0.35f * r, 430 - 0.4f * r, 0.3f * r, 0.25f * r, 0xFFE9E4);
    }
}

// The hair clip as a status light, in pixels of the finished icon.
void drawStatus(gp::Graphics& g, float s, Light light) {
    const float r = std::round(s * (s < 24 ? 0.29f : 0.26f) * 2) / 2;
    const float x = s - r, y = r;
    const uint32_t colour = light == Light::Recording ? 0xFF1F3D : light == Light::Paused ? 0xFFB020 : light == Light::Saving ? 0x2F8BFF : 0xFF7A1A;
    g.SetCompositingMode(gp::CompositingModeSourceCopy);  // a gap separates it from the hair
    const gp::SolidBrush nothing(gp::Color(0, 0, 0, 0));
    const float gap = (std::max)(1.f, s / 20);
    g.FillEllipse(&nothing, x - r - gap, y - r - gap, 2 * (r + gap), 2 * (r + gap));
    g.SetCompositingMode(gp::CompositingModeSourceOver);
    const gp::SolidBrush base(rgb(colour)), white(rgb(0xFFFFFF)), ink(rgb(0x2A1500));
    g.FillEllipse(&base, x - r, y - r, 2 * r, 2 * r);
    if (light == Light::Recording) {
        const float d = 0.42f * r;
        g.FillEllipse(&white, x - d, y - d, 2 * d, 2 * d);
    } else if (light == Light::Paused) {
        const float w = 0.26f * r, h = 0.95f * r;
        g.FillRectangle(&ink, x - 0.16f * r - w, y - h / 2, w, h);
        g.FillRectangle(&ink, x + 0.16f * r, y - h / 2, w, h);
    } else if (light == Light::Saving) {
        gp::Pen pen(rgb(0xFFFFFF), 0.26f * r);  // an arrow down
        pen.SetLineCap(gp::LineCapRound, gp::LineCapRound, gp::DashCapFlat);
        pen.SetLineJoin(gp::LineJoinRound);
        g.DrawLine(&pen, x, y - 0.5f * r, x, y + 0.45f * r);
        const gp::PointF tip[] = {{x - 0.42f * r, y + 0.05f * r}, {x, y + 0.47f * r}, {x + 0.42f * r, y + 0.05f * r}};
        g.DrawLines(&pen, tip, 3);
    } else {
        g.FillRectangle(&ink, x - 0.14f * r, y - 0.62f * r, 0.28f * r, 0.75f * r);
        g.FillRectangle(&ink, x - 0.14f * r, y + 0.3f * r, 0.28f * r, 0.28f * r);
    }
}

std::unique_ptr<gp::Bitmap> render(int size, Light light) {
    std::unique_ptr<gp::Bitmap> bitmap(new gp::Bitmap(size, size, PixelFormat32bppPARGB));
    gp::Graphics g(bitmap.get());
    g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
    g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
    const float s = float(size);
    const bool status = light != Light::Brand && light != Light::Ready;
    const float margin = size < 64 ? 0.5f : s / 64;
    const float scale = (s - 2 * margin) / kLogo.Width;
    const gp::GraphicsState state = g.Save();
    g.TranslateTransform(margin, (s - kLogo.Height * scale) / 2);
    g.ScaleTransform(scale, scale);
    g.TranslateTransform(-kLogo.X, -kLogo.Y);
    if (size < 64) drawEdge(g, 1 / scale);
    if (size >= kArtworkFrom) {
        g.DrawImage(artwork.get(), gp::RectF(0, 0, float(artwork->GetWidth()), float(artwork->GetHeight())), 0, 0, float(artwork->GetWidth()), float(artwork->GetHeight()), gp::UnitPixel);
    } else {
        drawSmall(g, 1 / scale, !status);
    }
    g.Restore(state);
    if (status) drawStatus(g, s, light);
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
    artwork.reset(new gp::Bitmap(argv[2]));
    if (artwork->GetLastStatus() != gp::Ok) return 1;
    const std::vector<int> tray = {16, 20, 24, 28, 32, 40, 48};
    writeIcon(folder + L"luna.ico", Light::Brand, {16, 20, 24, 32, 40, 48, 64, 128, 256});
    writeIcon(folder + L"ready.ico", Light::Ready, tray);
    writeIcon(folder + L"recording.ico", Light::Recording, tray);
    writeIcon(folder + L"paused.ico", Light::Paused, tray);
    writeIcon(folder + L"saving.ico", Light::Saving, tray);
    writeIcon(folder + L"error.ico", Light::Problem, tray);
    artwork.reset(argc < 4 ? nullptr : artwork.release());
    if (argc < 4) return 0;

    const CLSID id = pngEncoder();
    render(512, Light::Brand)->Save((folder + L"logo.png").c_str(), &id);
    gp::Bitmap sheet(1240, 900, PixelFormat32bppARGB);
    gp::Graphics g(&sheet);
    const gp::SolidBrush dark(rgb(0x1C1C1C)), light(rgb(0xF3F3F3));
    g.FillRectangle(&light, 0, 0, 1240, 450);
    g.FillRectangle(&dark, 0, 450, 1240, 450);
    g.SetInterpolationMode(gp::InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
    const Light lights[] = {Light::Ready, Light::Recording, Light::Paused, Light::Saving, Light::Problem};
    for (int half = 0; half < 2; ++half) {
        for (int i = 0; i < 5; ++i) {
            float x = 20.f + i * 244;
            const float y = 14.f + half * 450;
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
    const Orb orbs[] = {{Light::Ready, Mark::Dot}, {Light::Recording, Mark::Stop, 1}, {Light::Recording, Mark::Dot, 0.6f}, {Light::Paused, Mark::Pause}, {Light::Saving, Mark::None, 0.5f, 0, 0.3f}, {Light::Saved, Mark::Tick}, {Light::Problem, Mark::Alert}};
    g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
    for (int half = 0; half < 2; ++half)
        for (int i = 0; i < 7; ++i) {
            drawOrb(g, {20.f + i * 170, 355.f + half * 450, 84, 84}, orbs[i]);
            drawOrb(g, {112.f + i * 170, 355.f + half * 450, 34, 34}, orbs[i]);
            drawOrb(g, {118.f + i * 170, 410.f + half * 450, 18, 18}, orbs[i]);
        }
    sheet.Save((folder + L"sheet.png").c_str(), &id);
    artwork.reset();  // before GDI+ shuts down
    return 0;
}
