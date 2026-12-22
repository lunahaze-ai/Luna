// Draws Luna's icons with the same code the interface uses.
//   MakeIcons <resources\icons>          writes the .ico files
//   MakeIcons <folder> --png             also writes a large logo and contact sheet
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

std::unique_ptr<gp::Bitmap> render(int size, Light light) {
    std::unique_ptr<gp::Bitmap> bitmap(new gp::Bitmap(size, size, PixelFormat32bppARGB));
    gp::Graphics g(bitmap.get());
    g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
    drawMoon(g, gp::RectF(0, 0, float(size), float(size)), light);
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
    if (argc < 2) return 2;
    const std::wstring folder = std::wstring(argv[1]) + L"\\";
    const GraphicsRuntime runtime;
    const std::vector<int> tray = {16, 20, 24, 28, 32, 40, 48};
    writeIcon(folder + L"luna.ico", Light::Brand, {16, 20, 24, 32, 40, 48, 64, 128, 256});
    writeIcon(folder + L"ready.ico", Light::Ready, tray);
    writeIcon(folder + L"recording.ico", Light::Recording, tray);
    writeIcon(folder + L"paused.ico", Light::Paused, tray);
    writeIcon(folder + L"saving.ico", Light::Saving, tray);
    writeIcon(folder + L"error.ico", Light::Problem, tray);
    if (argc < 3) return 0;

    const CLSID id = pngEncoder();
    render(1024, Light::Brand)->Save((folder + L"logo.png").c_str(), &id);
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
    return 0;
}
