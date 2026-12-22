// Offline encoder benchmark: encodes a synthetic workload through Luna's real
// encoder and writer as fast as possible, then decodes the result again.
//   EncodeBench <out.wmv> <scene> <Extreme|Compact|Clear> <seconds> [dump.bmp]
// Frames are scheduled by the same BitrateGovernor the application uses.
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <psapi.h>
#include <algorithm>
#include "Scenes.h"
#include "encoding/BitrateGovernor.h"
#include "encoding/DetailPolicy.h"
#include "encoding/Encoders.h"
#include "encoding/KeyFramePolicy.h"
#include "encoding/RecordingWriter.h"
#include "recording/Profile.h"
using namespace luna;

#define MUST(e) do { HRESULT h_ = (e); if (FAILED(h_)) { printf("FAIL %s:%d %08lx %s\n", __FILE__, __LINE__, h_, #e); return 1; } } while (0)

static void boxScale(const uint32_t* s, int sw, int sh, uint8_t* d, int w, int h) {
    for (int y = 0; y < h; ++y) {
        const double y0 = double(y) * sh / h, y1 = double(y + 1) * sh / h;
        for (int x = 0; x < w; ++x) {
            const double x0 = double(x) * sw / w, x1 = double(x + 1) * sw / w;
            double a[3] = {}, tw = 0;
            for (int j = int(y0); j < y1 && j < sh; ++j) {
                const double wy = (std::min)(y1, j + 1.0) - (std::max)(y0, double(j));
                for (int i = int(x0); i < x1 && i < sw; ++i) {
                    const double k = wy * ((std::min)(x1, i + 1.0) - (std::max)(x0, double(i)));
                    const uint32_t p = s[j * sw + i];
                    a[0] += k * (p & 255); a[1] += k * (p >> 8 & 255); a[2] += k * (p >> 16 & 255); tw += k;
                }
            }
            for (int c = 0; c < 3; ++c) *d++ = uint8_t(a[c] / tw + .5);
            *d++ = 255;
        }
    }
}
static void toI420(const uint8_t* s, uint8_t* p, UINT32 w, UINT32 h) {
    uint8_t *u = p + w * h, *v = u + w * h / 4;
    for (UINT32 y = 0; y < h; ++y) for (UINT32 x = 0; x < w; ++x) { const uint8_t* q = s + (size_t(y) * w + x) * 4; p[y * w + x] = uint8_t((66 * q[2] + 129 * q[1] + 25 * q[0] + 4224) >> 8); }
    for (UINT32 y = 0; y < h; y += 2) for (UINT32 x = 0; x < w; x += 2) { int B = 0, G = 0, R = 0; for (UINT32 k = 0; k < 4; ++k) { const uint8_t* z = s + ((y + (k >> 1)) * size_t(w) + x + (k & 1)) * 4; B += z[0]; G += z[1]; R += z[2]; }
        *u++ = uint8_t((112 * B - 74 * G - 38 * R + 131584) >> 10); *v++ = uint8_t((112 * R - 94 * G - 18 * B + 131584) >> 10); }
}
static void saveBmp(const char* path, const uint8_t* px, int w, int h, bool topDown) {
    FILE* f; if (fopen_s(&f, path, "wb")) return;
    BITMAPFILEHEADER fh{0x4D42, DWORD(54 + w * h * 4), 0, 0, 54};
    BITMAPINFOHEADER ih{40, w, topDown ? -h : h, 1, 32, BI_RGB};
    fwrite(&fh, 14, 1, f); fwrite(&ih, 40, 1, f); fwrite(px, 4, size_t(w) * h, f); fclose(f);
}
static double cpuSeconds() {
    FILETIME a, b, k, u; GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
    return ((uint64_t(k.dwHighDateTime) << 32 | k.dwLowDateTime) + (uint64_t(u.dwHighDateTime) << 32 | u.dwLowDateTime)) / 1e7;
}
static double privateMB() {
    PROCESS_MEMORY_COUNTERS_EX2 m{sizeof m}; GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&m, sizeof m);
    return m.PrivateWorkingSetSize / 1048576.0;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 5) return printf("usage: see source\n"), 2;
    const int scene = Scenes::indexOf(argv[2]);
    const Quality quality = !strcmp(argv[3], "Extreme") ? Quality::Extreme : !strcmp(argv[3], "Clear") ? Quality::Clear : Quality::Compact;
    const Profile& profile = profileFor(quality);
    const VideoFormat f{UINT32(profile.maxSize.cx), UINT32(profile.maxSize.cy), profile.fps, profile.videoBitrate};
    const int seconds = atoi(argv[4]);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); MUST(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    wchar_t path[512]; MultiByteToWideChar(CP_UTF8, 0, argv[1], -1, path, 512); DeleteFileW(path);
    Scenes scenes;
    const size_t bytes = size_t(f.width) * f.height * 4;
    uint8_t* frame = (uint8_t*)malloc(bytes); uint32_t* previous = (uint32_t*)malloc(Scenes::W * Scenes::H * 4);
    memset(frame, 1, bytes); memset(previous, 1, Scenes::W * Scenes::H * 4);
    scenes.draw(scene, 0);
    const double mem0 = privateMB();
    VideoEncoder ve; AudioEncoder ae; RecordingWriter w;
    MUST(ve.open(f)); MUST(ae.open(profile.audioBitrate)); MUST(w.open(path, ve.outputType(), ae.outputType()));
    BitrateGovernor governor(f.bitrate, f.fps); DetailPolicy detail(f.bitrate, f.fps); int switches = 0, softFrames = 0; Ticks mediaNow = 0; KeyFramePolicy keyFrames; Ticks allowed = 0; double maxGap = 0, encodeCpu = 0, peak = 0, last = -10; uint64_t vb = 0, ab = 0; int submitted = 0, packets = 0, keys = 0; int64_t audioPos = 0; double phase = 0;
    auto pull = [&](MftEncoder& e, bool video) -> HRESULT {
        for (;;) { ComPtr<IMFSample> p; const HRESULT hr = e.next(&p); if (hr != S_OK) return hr;
            DWORD n = 0; p->GetTotalLength(&n); UINT32 k = 0; p->GetUINT32(MFSampleExtension_CleanPoint, &k);
            if (video) vb += n, ++packets, keys += k, keyFrames.onFrame(n, k != 0), detail.onFrame(mediaNow, n, k != 0); else ab += n;
            LUNA_CHECK(video ? w.writeVideo(p.Get()) : w.writeAudio(p.Get())); } };
    for (int i = 0; i < seconds * int(f.fps); ++i) {
        const double t = double(i) / f.fps;
        scenes.draw(scene, t);
        const bool ready = Ticks(t * 1e7) >= allowed - 10;
        const bool changed = memcmp(previous, scenes.px, Scenes::W * Scenes::H * 4) != 0;
        if (ready && (changed || t - last >= 1 - 1e-6 || (detail.soft() && detail.shouldSwitch(Ticks(t * 1e7), 0)))) {
            memcpy(previous, scenes.px, Scenes::W * Scenes::H * 4);
            if (changed) boxScale(scenes.px, Scenes::W, Scenes::H, frame, f.width, f.height);
            ComPtr<IMFSample> s; ComPtr<IMFMediaBuffer> b; BYTE* p;
            MUST(MFCreateMemoryBuffer(DWORD(bytes * 3 / 8), &b)); MUST(b->Lock(&p, nullptr, nullptr));
            toI420(frame, p, f.width, f.height);
            b->Unlock(); b->SetCurrentLength(DWORD(bytes * 3 / 8)); MUST(MFCreateSample(&s)); s->AddBuffer(b.Get());
            s->SetSampleTime(Ticks(t * 1e7)); s->SetSampleDuration(kTicksPerSecond / f.fps);
            const uint64_t vb0 = vb; const double c0 = cpuSeconds(); mediaNow = Ticks(t * 1e7); if (detail.shouldSwitch(mediaNow, governor.pressure())) { detail.onSwitch(); ++switches; MUST(ve.setSoft(detail.soft())); } else if (!detail.soft() && keyFrames.shouldRefresh(!changed)) MUST(ve.requestKeyFrame()); softFrames += detail.soft(); MUST(ve.submit(s.Get())); MUST(pull(ve, true)); allowed = governor.onFrame(Ticks(t * 1e7), uint32_t(vb - vb0)); if (last >= 0) maxGap = (std::max)(maxGap, t - last); encodeCpu += cpuSeconds() - c0; last = t; ++submitted;
        }
        const int64_t until = int64_t((t + 1.0 / f.fps) * AudioEncoder::kSampleRate); const DWORD n = DWORD(until - audioPos);
        ComPtr<IMFSample> s; ComPtr<IMFMediaBuffer> b; BYTE* p; MUST(MFCreateMemoryBuffer(n * 2, &b)); b->Lock(&p, nullptr, nullptr);
        for (DWORD k = 0; k < n; ++k) { phase += 0.03 + 0.01 * sin((audioPos + k) * 0.0002); ((int16_t*)p)[k] = int16_t(6000 * sin(phase) + rand() % 400); }
        b->Unlock(); b->SetCurrentLength(n * 2); MUST(MFCreateSample(&s)); s->AddBuffer(b.Get()); s->SetSampleTime(audioPos * kTicksPerSecond / AudioEncoder::kSampleRate); s->SetSampleDuration(int64_t(n) * kTicksPerSecond / AudioEncoder::kSampleRate);
        audioPos = until; MUST(ae.submit(s.Get())); MUST(pull(ae, false));
        if (i % 20 == 0) peak = (std::max)(peak, privateMB());
    }
    MUST(ve.drain()); MUST(pull(ve, true)); MUST(ae.drain()); MUST(pull(ae, false)); MUST(w.finalize());
    WIN32_FILE_ATTRIBUTE_DATA a; GetFileAttributesExW(path, GetFileExInfoStandard, &a); const double size = (uint64_t(a.nFileSizeHigh) << 32) + a.nFileSizeLow;

    // Decode the file and compare the last frame with what was drawn.
    ComPtr<IMFSourceReader> r; ComPtr<IMFAttributes> at; MFCreateAttributes(&at, 1); at->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    MUST(MFCreateSourceReaderFromURL(path, at.Get(), &r));
    ComPtr<IMFMediaType> mt; MFCreateMediaType(&mt); mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video); mt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    MUST(r->SetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, mt.Get()));
    ComPtr<IMFMediaType> cur; r->GetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &cur); UINT32 stride = 0; cur->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride);
    r->SetStreamSelection(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM), FALSE);
    int decoded = 0; LONGLONG lastTime = 0; ComPtr<IMFSample> lastSample;
    for (;;) { DWORD fl = 0; LONGLONG ts = 0; ComPtr<IMFSample> s; MUST(r->ReadSample(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &fl, &ts, &s)); if (s) lastSample = s, lastTime = ts, ++decoded; if (fl & MF_SOURCE_READERF_ENDOFSTREAM) break; }
    PROPVARIANT d; PropVariantInit(&d); r->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &d);
    double psnr = 0;
    if (lastSample) { ComPtr<IMFMediaBuffer> b; lastSample->ConvertToContiguousBuffer(&b); BYTE* p; b->Lock(&p, nullptr, nullptr); double e = 0; const bool up = int(stride) < 0;
        for (UINT32 y = 0; y < f.height; ++y) for (UINT32 x = 0; x < f.width; ++x) for (int c = 0; c < 3; ++c) { const int q = p[(size_t(up ? f.height - 1 - y : y) * f.width + x) * 4 + c] - frame[(size_t(y) * f.width + x) * 4 + c]; e += q * q; }
        psnr = 10 * log10(255.0 * 255 / (e / (f.width * f.height * 3.0) + 1e-9)); if (argc > 5) saveBmp(argv[5], p, f.width, f.height, !up); b->Unlock(); }
    printf("[%d switches, %d soft] ", switches, softFrames); printf("%-9s %s %ux%u@%u %3ukbps | size %5.1f MB/h video %6.1f audio %4.1f mux %4.1f kbps | gap %.1fs in %d out %d dec %d keys %d | psnr %4.1f | dur %.2f last %.2f | cpu %.2f%% (%.1f ms/f) mem +%.1f MB\n", argv[2], argv[3], f.width, f.height, f.fps, f.bitrate / 1000,
           size / 1048576 * 3600 / seconds, vb * 8 / 1000.0 / seconds, ab * 8 / 1000.0 / seconds, (size - vb - ab) * 8 / 1000 / seconds, maxGap, submitted, packets, decoded, keys, psnr, d.uhVal.QuadPart / 1e7, lastTime / 1e7, encodeCpu / seconds * 100 / 12, encodeCpu * 1000 / (std::max)(1, submitted), peak - mem0);
    return 0;
}
