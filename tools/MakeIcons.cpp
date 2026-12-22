// Makes Luna's icons from the artwork.
//   MakeIcons <resources\icons> <logo.png>          writes the .ico files
//   MakeIcons <folder> <logo.png> --png             also writes a contact sheet
//
// Every icon is the artwork itself, only scaled. In the tray, a badge in the empty
// corner beside the chin shows the state by colour and mark.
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

// The logo inside the artwork, without the empty margin.
const gp::RectF kLogo(53, 58, 1146, 1159);
std::unique_ptr<gp::Bitmap> artwork;

// The state badge, in pixels of the finished icon.
void drawStatus(gp::Graphics& g, float s, Light light) {
    const float r = std::round(s * (s < 32 ? 0.26f : 0.21f) * 2) / 2;
    const float x = s - r, y = s - r;
    const uint32_t colour = light == Light::Recording ? 0xFF1F3D : light == Light::Paused ? 0xFFB020 : light == Light::Saving ? 0x2F8BFF : 0xFF7A1A;
    g.SetCompositingMode(gp::CompositingModeSourceCopy);  // a gap separates it from the logo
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
    const float margin = s / 128;
    const float scale = (s - 2 * margin) / kLogo.Height;
    const float width = kLogo.Width * scale;
    g.DrawImage(artwork.get(), gp::RectF((s - width) / 2, margin, width, kLogo.Height * scale), kLogo.X, kLogo.Y, kLogo.Width, kLogo.Height, gp::UnitPixel);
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
    if (argc < 4) {
        artwork.reset();  // before GDI+ shuts down
        return 0;
    }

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
