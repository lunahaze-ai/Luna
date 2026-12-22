// Unit tests, plus a driver that exercises the real Luna.exe and checks its files.
//   LunaTest unit
//   LunaTest verify <file.wmv> [frame.bmp atSeconds]      decode and check a file
//   LunaTest audio                                        levels of every microphone, nothing is stored
//   LunaTest sync <file.wmv>                              offsets of flashes against beeps
//   LunaTest show <scene|sync> <seconds> <x> <y> <w> <h>  on-screen workload window
//   LunaTest record <Luna.exe> <folder> <seconds> [pauses]  one recording with measurements
//   LunaTest robust <Luna.exe> <folder> [crash]           failure handling; rewrites Luna.ini next to the exe
//   LunaTest cycles <Luna.exe> <folder> <count>           repeated start/stop, leak check
// With SoundOnly=1 in the Luna.ini next to Luna.exe, record, robust and cycles expect .mp3 files.
// The driver talks to Luna through the same window messages Windows sends.
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <mmsystem.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>

#include <algorithm>
#include <string>
#include <vector>

#include "Scenes.h"
#include "audio/AudioSource.h"
#include "capture/Displays.h"
#include "encoding/BitrateGovernor.h"
#include "encoding/DetailPolicy.h"
#include "encoding/Encoders.h"
#include "encoding/KeyFramePolicy.h"
#include "encoding/RecordingWriter.h"
#include "recording/Fingerprint.h"
#include "recording/Profile.h"
#include "recording/RecordingFile.h"
using namespace luna;

static int failures = 0;
static bool soundOnly = false;  // files are .mp3 and have no pictures
static std::wstring named(const wchar_t* stem) { return std::wstring(stem) + (soundOnly ? L".mp3" : L".wmv"); }
#define EXPECT(c) do { if (!(c)) { ++failures; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)

// ---------------------------------------------------------------- unit tests
static void testLayout() {
    const RECT hd{0, 0, 1920, 1080}, left{-1920, 0, 0, 1080}, tall{1920, -400, 3000, 1520}, uhd{0, 0, 3840, 2160};
    SIZE s = fitOutput({hd}, {1280, 720}); EXPECT(s.cx == 1280 && s.cy == 720);
    s = fitOutput({hd, left}, {1280, 720}); EXPECT(s.cx == 1280 && s.cy == 360);
    s = fitOutput({{0, 0, 1080, 1920}}, {1280, 720}); EXPECT(s.cx == 720 && s.cy == 1280);
    s = fitOutput({{0, 0, 1024, 600}}, {1280, 720}); EXPECT(s.cx == 1024 && s.cy == 600);  // no upscaling
    s = fitOutput({{0, 0, 1366, 768}}, {1280, 720}); EXPECT(s.cx % 2 == 0 && s.cy % 2 == 0 && s.cy <= 720);
    Layout l = arrange({hd, left}, {1280, 360});
    EXPECT(l.targets[0].left == 640 && l.targets[0].right == 1280 && l.targets[1].left == 0 && l.targets[1].right == 640);
    // Mixed sizes, negative coordinates, portrait: every target stays inside and keeps its shape.
    const std::vector<RECT> mixed{uhd, left, {3840, -400, 4920, 1520}, tall};
    s = fitOutput({mixed[0], mixed[1], mixed[2]}, {1920, 1080}); l = arrange({mixed[0], mixed[1], mixed[2]}, s);
    for (size_t i = 0; i < 3; ++i) {
        const RECT& t = l.targets[i]; const RECT& r = mixed[i];
        EXPECT(t.left >= 0 && t.top >= 0 && t.right <= s.cx && t.bottom <= s.cy);
        EXPECT(fabs(double(t.right - t.left) / (t.bottom - t.top) - double(r.right - r.left) / (r.bottom - r.top)) < 0.02);
    }
    l = arrange({{0, 0, 1024, 768}}, {1280, 720});  // mode change while recording: centred, not stretched
    EXPECT(l.targets[0].left > 0 && l.targets[0].top == 0 && l.targets[0].bottom == 720);
}
static void testKeyFrames() {
    KeyFramePolicy p; p.onFrame(100'000, true); EXPECT(!p.shouldRefresh(true));
    for (int i = 0; i < 1000; ++i) p.onFrame(1500, false);  // caret or webcam tile
    EXPECT(!p.shouldRefresh(false) && !p.shouldRefresh(true));
    p.onFrame(80'000, false); EXPECT(!p.shouldRefresh(false) && p.shouldRefresh(true));  // new page
    p.onFrame(300, false); EXPECT(p.shouldRefresh(false));  // only the caret moves now
    p.onFrame(100'000, true); EXPECT(!p.shouldRefresh(true) && !p.shouldRefresh(false));
    for (int i = 0; i < 100; ++i) { p.onFrame(40'000, false); EXPECT(!p.shouldRefresh(false)); }  // scrolling
    KeyFramePolicy blank; blank.onFrame(2'000, true); blank.onFrame(90'000, false); blank.onFrame(1'500, false);
    EXPECT(blank.shouldRefresh(false));  // the first key frame showed an empty screen
}
static void testGovernor() {
    const auto simulate = [](uint32_t bytes, int seconds, double* gap) {
        BitrateGovernor g(80'000, 5); Ticks t = 0, last = 0; uint64_t total = 0; *gap = 0;
        while (t < seconds * kTicksPerSecond) { total += bytes; *gap = (std::max)(*gap, (t - last) / 1e7); last = t; t = g.onFrame(t, bytes); }
        return total * 8.0 / seconds;
    };
    double gap;
    EXPECT(simulate(500, 3600, &gap) < 21'000 && gap < 0.21);    // cheap content: full frame rate
    EXPECT(simulate(1'700, 3600, &gap) < 84'000 && gap < 0.21);  // costly content: settles at the target
    EXPECT(simulate(100'000, 3600, &gap) > 0 && gap < 0.21);     // extreme content: the video never stands still
    BitrateGovernor g(80'000, 5); EXPECT(g.onFrame(0, 100'000) == kTicksPerSecond / 5);  // a page flip costs nothing
}
static void testDetail() {
    const Ticks frame = kTicksPerSecond / 20; Ticks t = 0; DetailPolicy d(160'000, 20);  // 1000 bytes per frame can be sustained
    for (int i = 0; i < 100; ++i) { d.onFrame(t += frame, 50'000, false); EXPECT(!d.shouldSwitch(t, 0.2)); }  // plenty saved: stays sharp
    EXPECT(d.shouldSwitch(t, 0.8)); d.onSwitch(); EXPECT(d.soft());
    for (int i = 0; i < 100; ++i) { d.onFrame(t += frame, 9'000, false); EXPECT(!d.shouldSwitch(t, 0)); }  // still moving
    for (int i = 0; i < 9; ++i) { d.onFrame(t += frame, 200, false); EXPECT(!d.shouldSwitch(t, 1)); }
    d.onFrame(t += 2 * frame, 200, false); EXPECT(d.shouldSwitch(t, 1)); d.onSwitch(); EXPECT(!d.soft());  // settled for half a second
    d.onFrame(t += frame, 90'000, true); d.onFrame(t += frame, 50'000, false); d.onFrame(t += frame, 200, false); EXPECT(!d.shouldSwitch(t, 1));  // a page flip is not motion
}
static void testTimeline() {
    // A device clock 300 ppm fast with 3 ms timestamp jitter must not drift away.
    AudioTimeline t; t.restart(0); double worst = 0, phase = 0; float in[441], out[441]; int64_t device = 0;
    for (int i = 0; i < 60'000; ++i) {
        for (float& s : in) s = float(0.5 * sin(phase += 2 * 3.14159265358979 * 440 / 44100));
        const double position = device / 1.0003; device += 441;
        t.push(in, 441, position + (rand() % 265 - 132), false);
        if (i > 2000) worst = (std::max)(worst, fabs(t.writePosition() - device / 1.0003));
        t.read(out, int((std::max)(int64_t(0), (std::min)(int64_t(441), t.writePosition() - 2000 - t.readPosition()))));
    }
    printf("  drift: worst offset %.2f ms over 10 min, gaps %u\n", worst / 44.1, t.gaps());
    EXPECT(worst < 441 && t.gaps() == 0);
    // A pause in playback becomes silence of the right length.
    AudioTimeline u; u.restart(1000); for (float& s : in) s = 1;
    u.push(in, 441, 1000, false); u.push(in, 441, 1000 + 4410, false);
    std::vector<float> all(6000); u.read(all.data(), 6000);
    EXPECT(all[100] > 0.9f && all[2000] == 0 && all[4405] == 0 && all[4420] > 0.9f && all[5900] == 0);
    // Late data is trimmed instead of shifting later audio.
    AudioTimeline v; v.restart(0); v.read(all.data(), 4410 + 220); v.push(in, 441, 4410, false); EXPECT(v.writePosition() <= 4410 + 441 + 1);
    // Stalled reader: the buffer stays bounded.
    AudioTimeline w; w.restart(0); for (int i = 0; i < 1000; ++i) w.push(in, 441, i * 441.0, false);
    EXPECT(w.writePosition() - w.readPosition() <= AudioTimeline::kCapacity);
    AutoGain quiet(4); std::vector<float> s(4410); float peak = 0;
    for (int k = 0; k < 300; ++k) { for (int i = 0; i < 4410; ++i) s[i] = 0.02f * sinf(i * 0.06f); quiet.apply(s.data(), 4410); peak = *std::max_element(s.begin(), s.end()); }
    EXPECT(peak > 0.06f && peak <= 0.081f);
}

static void testFingerprint() {
    std::vector<uint8_t> a(1280 * 720 * 3 / 2 + 5, 128); const uint64_t base = fingerprint(a.data(), a.size()); EXPECT(base == fingerprint(a.data(), a.size()));
    for (size_t at = 0; at < a.size(); at += at < 64 || at > a.size() - 70 ? 1 : 9973) { a[at] ^= 1; EXPECT(fingerprint(a.data(), a.size()) != base); a[at] ^= 1; }
    a[100] = 1; a[132] = 2; const uint64_t x = fingerprint(a.data(), a.size()); std::swap(a[100], a[132]); EXPECT(fingerprint(a.data(), a.size()) != x);
    std::vector<uint8_t> big(1920 * 1080 * 3 / 2); uint64_t sum = 0; const Ticks t = nowTicks(); for (int i = 0; i < 50; ++i) big[i] = uint8_t(i + 1), sum += fingerprint(big.data(), big.size());
    printf("  fingerprint of a 1080p picture: %.2f ms (%llx)\n", (nowTicks() - t) / 1e4 / 50, sum);
}

static void testRename() {
    const auto is = [](const wchar_t* typed, const wchar_t* expected) { const std::wstring got = cleanFileName(typed); if (got != expected) printf("  '%ls' -> '%ls'\n", typed, got.c_str()); EXPECT(got == expected); };
    is(L"  Team call 10:30? ", L"Team call 10-30"); is(L"a/b\\c|d", L"a-b-c-d"); is(L"..\\..\\evil", L"..-..-evil"); is(L"Demo.WMV", L"Demo"); is(L"v1.2", L"v1.2"); is(L"end. . .", L"end"); is(L" ?*\"<> ", L""); is(L"Memo.mp3", L"Memo"); is(L".wmv", L""); is(L"", L"");
    is(L"con", L"_con"); is(L"COM1.x", L"_COM1.x"); is(L"Console", L"Console"); is(L"\u6708 \u00e9", L"\u6708 \u00e9"); EXPECT(cleanFileName(std::wstring(500, L'x')).size() == 120);
    wchar_t temp[MAX_PATH]; GetTempPathW(MAX_PATH, temp); const std::wstring dir = std::wstring(temp) + L"LunaRename" + std::to_wstring(GetCurrentProcessId()) + L"\\"; CreateDirectoryW(dir.c_str(), nullptr);
    const auto make = [&](const wchar_t* n) { CloseHandle(CreateFileW((dir + n).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr)); return dir + n; };
    const auto there = [&](const wchar_t* n) { return GetFileAttributesW((dir + n).c_str()) != INVALID_FILE_ATTRIBUTES; };
    std::wstring path = make(L"one.wmv"); make(L"two.wmv");
    EXPECT(renameRecording(path, L"two") == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS) && there(L"one.wmv") && path == dir + L"one.wmv");
    EXPECT(renameRecording(path, L"one") == S_FALSE); EXPECT(renameRecording(path, L"One") == S_OK && path == dir + L"One.wmv"); EXPECT(renameRecording(path, L" ") == HRESULT_FROM_WIN32(ERROR_INVALID_NAME));
    HANDLE open = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); EXPECT(renameRecording(path, L"three") == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)); CloseHandle(open);
    EXPECT(renameRecording(path, L"\u6708 call 9:00") == S_OK && there(L"\u6708 call 9-00.wmv") && !there(L"one.wmv")); DeleteFileW(path.c_str()); EXPECT(renameRecording(path, L"x") == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
    path = make(L"sound.mp3"); EXPECT(renameRecording(path, L"Interview") == S_OK && path == dir + L"Interview.mp3"); DeleteFileW(path.c_str());
    DeleteFileW((dir + L"two.wmv").c_str()); EXPECT(RemoveDirectoryW(dir.c_str()));
}

// ------------------------------------------------------------ file checking
struct Track { std::vector<LONGLONG> times; std::vector<int16_t> pcm; std::vector<float> luma; double duration = 0; UINT32 w = 0, h = 0, rate = 0, ch = 0; bool ok = false; };
static double tone(const int16_t* s, int n, double f, double rate) {
    double re = 0, im = 0; for (int i = 0; i < n; ++i) { re += s[i] * cos(2 * 3.14159265 * f * i / rate); im += s[i] * sin(2 * 3.14159265 * f * i / rate); }
    return 2 * sqrt(re * re + im * im) / n / 32768;
}
static Track decode(const wchar_t* path, const char* dump = nullptr, double at = 0) {
    Track t; ComPtr<IMFSourceReader> r; ComPtr<IMFAttributes> a; MFCreateAttributes(&a, 1); a->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, 1);
    HRESULT hr = MFCreateSourceReaderFromURL(path, a.Get(), &r); if (FAILED(hr)) { printf("  open failed %08lx\n", hr); return t; }
    ComPtr<IMFMediaType> v, au, cv, ca; MFCreateMediaType(&v); v->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video); v->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    MFCreateMediaType(&au); au->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); au->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM); au->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    const DWORD V = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), A = DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    const std::wstring name = path; const bool pictures = !name.ends_with(L".mp3");
    if ((pictures && FAILED(r->SetCurrentMediaType(V, nullptr, v.Get()))) || FAILED(r->SetCurrentMediaType(A, nullptr, au.Get()))) { printf("  streams missing\n"); return t; }
    if (pictures) { r->GetCurrentMediaType(V, &cv); MFGetAttributeSize(cv.Get(), MF_MT_FRAME_SIZE, &t.w, &t.h); } r->GetCurrentMediaType(A, &ca); ca->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &t.rate); ca->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &t.ch);
    UINT32 stride = 0; if (cv) cv->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride); PROPVARIANT d; PropVariantInit(&d); r->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &d); t.duration = d.uhVal.QuadPart / 1e7;
    for (int open = pictures ? 2 : 1; open;) {
        DWORD stream = 0, flags = 0; LONGLONG ts = 0; ComPtr<IMFSample> s; hr = r->ReadSample(DWORD(MF_SOURCE_READER_ANY_STREAM), 0, &stream, &flags, &ts, &s);
        if (FAILED(hr)) { printf("  decode error %08lx\n", hr); return t; } if (flags & MF_SOURCE_READERF_ENDOFSTREAM) --open; if (!s) continue;
        ComPtr<IMFMediaBuffer> b; s->ConvertToContiguousBuffer(&b); BYTE* p; DWORD n; b->Lock(&p, nullptr, &n); GUID major{}; ComPtr<IMFMediaType> mt; r->GetCurrentMediaType(stream, &mt); mt->GetGUID(MF_MT_MAJOR_TYPE, &major);
        if (major == MFMediaType_Audio) t.pcm.insert(t.pcm.end(), (int16_t*)p, (int16_t*)(p + n));
        else {
            double sum = 0; for (DWORD i = 0; i + 3 < n; i += 404) sum += p[i + 1]; t.luma.push_back(float(sum / (n / 404))); t.times.push_back(ts);
            if (dump && ts / 1e7 >= at) { FILE* f; if (!fopen_s(&f, dump, "wb")) { const int h = int(stride) < 0 ? int(t.h) : -int(t.h); BITMAPFILEHEADER fh{0x4D42, 54 + n, 0, 0, 54}; BITMAPINFOHEADER ih{40, LONG(t.w), h, 1, 32}; fwrite(&fh, 14, 1, f); fwrite(&ih, 40, 1, f); fwrite(p, 1, n, f); fclose(f); } dump = nullptr; }
        }
        b->Unlock();
    }
    // Seeking must land close to the requested position.
    if (t.duration > 4) { PROPVARIANT pos; PropVariantInit(&pos); pos.vt = VT_I8; pos.hVal.QuadPart = LONGLONG(t.duration / 2 * 1e7); hr = r->SetCurrentPosition(GUID_NULL, pos); LONGLONG ts = 0; DWORD f; ComPtr<IMFSample> s; if (SUCCEEDED(hr)) hr = r->ReadSample(pictures ? V : A, 0, nullptr, &f, &ts, &s); printf("  seek to %.1f s: %s, landed at %.1f s\n", t.duration / 2, SUCCEEDED(hr) && s ? "ok" : "FAILED", ts / 1e7); EXPECT(SUCCEEDED(hr) && s && (pictures || fabs(ts / 1e7 - t.duration / 2) < 0.5)); }
    t.ok = true; return t;
}
// Writes 40 s of pictures and sound. `lag` seconds of sound (or, if negative, of pictures) arrive late.
// A copy taken after 25 s is what a crash would leave behind.
static void testWriter(int lag) {
    wchar_t temp[MAX_PATH]; GetTempPathW(MAX_PATH, temp); const std::wstring path = std::wstring(temp) + L"LunaWriter" + std::to_wstring(GetCurrentProcessId()) + L".wmv", cut = path + L".cut.wmv";
    const auto sample = [](const void* data, size_t n, Ticks time, Ticks length) { ComPtr<IMFMediaBuffer> b; MFCreateMemoryBuffer(DWORD(n), &b); BYTE* p; b->Lock(&p, nullptr, nullptr); memcpy(p, data, n); b->Unlock(); b->SetCurrentLength(DWORD(n)); ComPtr<IMFSample> s; MFCreateSample(&s); s->AddBuffer(b.Get()); s->SetSampleTime(time); s->SetSampleDuration(length); return s; };
    {
        VideoEncoder video; AudioEncoder audio; RecordingWriter w; EXPECT(SUCCEEDED(video.open({640, 360, 5, 80'000})) && SUCCEEDED(audio.open(32'000))); EXPECT(SUCCEEDED(w.open(path.c_str(), video.outputType(), audio.outputType())));
        std::vector<uint8_t> picture(640 * 360 * 3 / 2, 128); std::vector<int16_t> sound(8820); std::vector<ComPtr<IMFSample>> late; int bad = 0;
        const auto put = [&](MftEncoder& e, bool pictures, bool hold) {
            const auto write = [&](IMFSample* p) { bad += FAILED(pictures ? w.writeVideo(p) : w.writeAudio(p)); };
            if (!hold && pictures == (lag < 0)) { for (auto& p : late) write(p.Get()); late.clear(); }
            for (ComPtr<IMFSample> p; e.next(&p) == S_OK; p.Reset()) hold ? late.push_back(p) : write(p.Get());
        };
        for (int i = 0; i < 200; ++i) {
            const Ticks t = i * kTicksPerSecond / 5; const bool hold = i >= 50 && i < 50 + abs(lag) * 5;
            for (int k = 0; k < 500; ++k) picture[(i * 7919 + k * 37) % (640 * 360)] = uint8_t(i * 31 + k);
            for (int k = 0; k < 8820; ++k) sound[k] = int16_t(3000 * sin(k * 0.05));
            video.submit(sample(picture.data(), picture.size(), t, kTicksPerSecond / 5).Get()); put(video, true, hold && lag < 0);
            audio.submit(sample(sound.data(), 17640, t, kTicksPerSecond / 5).Get()); put(audio, false, hold && lag > 0);
            if (i == 124) {
                HANDLE in = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr), out = CreateFileW(cut.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
                char b[4096]; DWORD n, m; while (ReadFile(in, b, sizeof b, &n, nullptr) && n) WriteFile(out, b, n, &m, nullptr); CloseHandle(in); CloseHandle(out);
            }
        }
        video.drain(); put(video, true, false); audio.drain(); put(audio, false, false); EXPECT(!bad); EXPECT(SUCCEEDED(w.finalize()));
    }
    const Track all = decode(path.c_str()), part = decode(cut.c_str()); const auto seconds = [](const Track& t) { return t.rate ? double(t.pcm.size()) / t.ch / t.rate : 0; };
    printf("  writer, %+d s late: %zu frames, %.1f s; after 25 s a crash keeps %.1f s of pictures and %.1f s of sound\n", lag, all.times.size(), all.duration, part.times.empty() ? 0 : part.times.back() / 1e7, seconds(part));
    EXPECT(all.ok && all.times.size() == 200 && fabs(all.duration - 40) < 0.3 && fabs(seconds(all) - 40) < 0.3);
    EXPECT(part.ok && !part.times.empty() && part.times.back() / 1e7 > 25 - 6 && seconds(part) > 25 - 6);
    DeleteFileW(path.c_str()); DeleteFileW(cut.c_str());
}

static Track verify(const wchar_t* path, double expected, const char* dump = nullptr, double at = 0) {
    WIN32_FILE_ATTRIBUTE_DATA fa{}; GetFileAttributesExW(path, GetFileExInfoStandard, &fa); Track t = decode(path, dump, at); EXPECT(t.ok); if (!t.ok) return t;
    double gap = 0; bool ordered = true; for (size_t i = 1; i < t.times.size(); ++i) { gap = (std::max)(gap, (t.times[i] - t.times[i - 1]) / 1e7); ordered &= t.times[i] > t.times[i - 1]; }
    const double audio = double(t.pcm.size()) / t.ch / t.rate; double rms = 0; for (int16_t s : t.pcm) rms += double(s) * s; rms = sqrt(rms / (std::max)(size_t(1), t.pcm.size())) / 32768;
    printf("  %ls: %ux%u, %.2f s, %zu frames (first %.2f, last %.2f, max gap %.2f), audio %.2f s %u Hz x%u rms %.4f, %.2f MB = %.1f MB/h\n", wcsrchr(path, L'\\') ? wcsrchr(path, L'\\') + 1 : path, t.w, t.h, t.duration, t.times.size(), t.times.empty() ? -1 : t.times.front() / 1e7, t.times.empty() ? -1 : t.times.back() / 1e7, gap, audio, t.rate, t.ch, rms, fa.nFileSizeLow / 1048576., fa.nFileSizeLow / 1048576. / t.duration * 3600);
    EXPECT(ordered); if (t.w) EXPECT(!t.times.empty() && fabs(t.times.back() / 1e7 - audio) < 0.6); else EXPECT(fabs(t.duration - audio) < 0.2); if (expected > 0) EXPECT(fabs(t.duration - expected) < 0.7); return t;
}
static void sync(const wchar_t* path) {
    const Track t = verify(path, 0); if (!t.ok) return; const int block = t.rate / 200; std::vector<double> beeps, flashes; double top = 0; std::vector<double> level;
    for (size_t i = 0; i + block * t.ch <= t.pcm.size(); i += block * t.ch) level.push_back(tone(&t.pcm[i], block * t.ch, 1000.0 / t.ch, t.rate)), top = (std::max)(top, level.back());
    for (size_t i = 20; i < level.size(); ++i) if (level[i] > top * 0.3 && *std::max_element(&level[i - 20], &level[i]) < top * 0.3) beeps.push_back(i * 0.005);
    const float hi = *std::max_element(t.luma.begin(), t.luma.end()), lo = *std::min_element(t.luma.begin(), t.luma.end());
    for (size_t i = 1; i < t.luma.size(); ++i) if (t.luma[i] > (hi + lo) / 2 && t.luma[i - 1] <= (hi + lo) / 2) flashes.push_back(t.times[i] / 1e7);
    printf("  %zu flashes, %zu beeps; picture minus sound (ms):", flashes.size(), beeps.size()); double sum = 0; int n = 0;
    for (double f : flashes) { double best = 1e9; for (double b : beeps) if (fabs(f - b) < fabs(best)) best = f - b; if (fabs(best) < 1) { printf(" %.0f", best * 1000); sum += best; ++n; } }
    printf("\n  mean %.0f ms over %d pairs\n", n ? sum / n * 1000 : 0, n); EXPECT(n >= 2 && fabs(sum / n) < 0.15);
}

// ------------------------------------------------------- on-screen workload
static void beep(HWAVEOUT out, std::vector<int16_t>& pcm, WAVEHDR& h) { h = {}; h.lpData = (LPSTR)pcm.data(); h.dwBufferLength = DWORD(pcm.size() * 2); waveOutPrepareHeader(out, &h, sizeof h); waveOutWrite(out, &h, sizeof h); }
static int show(const char* name, double seconds, int x, int y, int w, int h) {
    const bool isSync = !strcmp(name, "sync"); const int scene = isSync ? 0 : Scenes::indexOf(name); if (scene < 0) return 2; Scenes s;
    WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"LunaWorkload"; RegisterClassW(&wc);
    HWND window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, wc.lpszClassName, L"Luna test workload", WS_POPUP, x, y, w, h, nullptr, nullptr, wc.hInstance, nullptr); ShowWindow(window, SW_SHOWNOACTIVATE);
    HWAVEOUT out = nullptr; WAVEHDR hdr{}; WAVEFORMATEX f{WAVE_FORMAT_PCM, 1, 48000, 96000, 2, 16, 0}; std::vector<int16_t> pcm(24000); for (int i = 0; i < 24000; ++i) pcm[i] = int16_t(1300 * sin(2 * 3.14159265 * 1000 * i / 48000));
    if (isSync) waveOutOpen(&out, WAVE_MAPPER, &f, 0, 0, 0);
    HDC dc = GetDC(window); SetStretchBltMode(dc, HALFTONE); const Ticks start = nowTicks(); int lastBeat = -1; bool flash = false, drawn = false; MSG m;
    for (double t; (t = (nowTicks() - start) / 1e7) < seconds;) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        if (isSync) { const int beat = int(t / 3); const bool on = t - beat * 3 < 0.5 && beat > 0; if (on != flash || !drawn) { flash = on; drawn = true; RECT r{0, 0, w, h}; if (on && beat != lastBeat) { lastBeat = beat; if (hdr.dwFlags) waveOutUnprepareHeader(out, &hdr, sizeof hdr); beep(out, pcm, hdr); } FillRect(dc, &r, HBRUSH(GetStockObject(on ? WHITE_BRUSH : BLACK_BRUSH))); GdiFlush(); } Sleep(5); }
        else { s.draw(scene, t); StretchBlt(dc, 0, 0, w, h, s.dc, 0, 0, Scenes::W, Scenes::H, SRCCOPY); GdiFlush(); Sleep(5); }
    }
    if (out) { waveOutReset(out); waveOutClose(out); } DestroyWindow(window); return 0;
}

// ---------------------------------------------------------- driving Luna.exe
struct Luna {
    PROCESS_INFORMATION p{}; HWND window = nullptr; std::wstring folder;
    static double ticks(FILETIME a) { return (uint64_t(a.dwHighDateTime) << 32 | a.dwLowDateTime) / 1e7; }
    double cpu() const { FILETIME a, b, k, u; GetProcessTimes(p.hProcess, &a, &b, &k, &u); return ticks(k) + ticks(u); }
    PROCESS_MEMORY_COUNTERS_EX2 memory() const { PROCESS_MEMORY_COUNTERS_EX2 m{sizeof m}; GetProcessMemoryInfo(p.hProcess, (PROCESS_MEMORY_COUNTERS*)&m, sizeof m); return m; }
    DWORD handles() const { DWORD n = 0; GetProcessHandleCount(p.hProcess, &n); return n; }
    int threads() const { int n = 0; HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 e{sizeof e}; for (BOOL b = Thread32First(s, &e); b; b = Thread32Next(s, &e)) n += e.th32OwnerProcessID == p.dwProcessId; CloseHandle(s); return n; }
    void print(const char* label) const { const auto m = memory(); printf("  %-12s private WS %5.1f MB, WS %5.1f, commit %5.1f, peak commit %5.1f, handles %lu, threads %d, GDI %lu\n", label, m.PrivateWorkingSetSize / 1048576., m.WorkingSetSize / 1048576., m.PrivateUsage / 1048576., m.PeakPagefileUsage / 1048576., handles(), threads(), GetGuiResources(p.hProcess, GR_GDIOBJECTS)); }
    bool launch(const wchar_t* exe) { const Ticks t0 = nowTicks(); STARTUPINFOW si{sizeof si}; std::wstring c = exe; if (!CreateProcessW(exe, c.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &p)) return false; WaitForInputIdle(p.hProcess, 5000);
        for (int i = 0; i < 500 && !window; ++i, Sleep(2)) { DWORD id = 0; HWND w = FindWindowW(L"LunaTrayWindow", nullptr); if (w && GetWindowThreadProcessId(w, &id) && id == p.dwProcessId) window = w; } printf("  launched in %.0f ms\n", (nowTicks() - t0) / 1e4); return window != nullptr; }
    std::vector<std::wstring> files(const wchar_t* pattern) const { std::vector<std::wstring> r; WIN32_FIND_DATAW d; HANDLE h = FindFirstFileW((folder + L"\\" + pattern).c_str(), &d); if (h != INVALID_HANDLE_VALUE) { do r.push_back(folder + L"\\" + d.cFileName); while (FindNextFileW(h, &d)); FindClose(h); } std::sort(r.begin(), r.end()); return r; }
    void startStop() const { PostMessageW(window, WM_HOTKEY, 1, 0); }
    void pauseResume() const { PostMessageW(window, WM_HOTKEY, 2, 0); }
    double waitFor(bool recording, int timeoutMs) const { const Ticks t0 = nowTicks(); while (files(named(L"*.recording").c_str()).empty() == recording) { if (nowTicks() - t0 > timeoutMs * kTicksPerMs) return -1; Sleep(2); } return (nowTicks() - t0) / 1e4; }
    bool quit() { PostMessageW(window, WM_CLOSE, 0, 0); const bool ok = WaitForSingleObject(p.hProcess, 15000) == WAIT_OBJECT_0; DWORD code = 99; GetExitCodeProcess(p.hProcess, &code); if (!ok) TerminateProcess(p.hProcess, 1); return ok && code == 0; }
};
static void record(const wchar_t* exe, const wchar_t* folder, int seconds, int pauses) {
    Luna l; l.folder = folder; const auto before = l.files(named(L"*").c_str()); EXPECT(l.launch(exe)); if (!l.window) return; Sleep(1500); l.print("idle"); { const double c = l.cpu(); Sleep(2000); printf("  idle CPU %.3f s in 2 s\n", l.cpu() - c); }
    l.startStop(); const double began = l.waitFor(true, 5000); printf("  file opened after %.0f ms\n", began); EXPECT(began >= 0); Sleep(500); const Ticks t0 = nowTicks(); const double c0 = l.cpu(); SIZE_T peak = 0, sum = 0; int n = 0; double paused = 0;
    for (int i = 0; i < pauses; ++i) { Sleep(seconds * 1000 / (pauses + 1)); l.pauseResume(); const Ticks a = nowTicks(); Sleep(1500); l.pauseResume(); paused += (nowTicks() - a) / 1e7; Sleep(400); }
    double peakCpu = 0, lastCpu = l.cpu(); while (nowTicks() - t0 < (seconds + paused) * 1e7) { const auto m = l.memory(); peak = (std::max)(peak, m.PrivateWorkingSetSize); sum += m.PrivateWorkingSetSize; ++n; Sleep(500); const double c = l.cpu(); peakCpu = (std::max)(peakCpu, (c - lastCpu) / 0.5); lastCpu = c; }
    SYSTEM_INFO si; GetSystemInfo(&si); const double wall = (nowTicks() - t0) / 1e7, cores = si.dwNumberOfProcessors; l.print("recording"); printf("  recording: private WS avg %.1f MB, peak %.1f MB; CPU avg %.2f%% of machine (%.1f%% of one core), peak %.2f%%\n", n ? sum / n / 1048576. : 0, peak / 1048576., (l.cpu() - c0) / wall * 100 / cores, (l.cpu() - c0) / wall * 100, peakCpu * 100 / cores);
    EXPECT(peak < 50u << 20); l.startStop(); const double done = l.waitFor(false, 15000); printf("  saved after %.0f ms\n", done); EXPECT(done >= 0); Sleep(1500); l.print("after"); { const double c = l.cpu(); Sleep(2000); printf("  idle CPU %.3f s in 2 s\n", l.cpu() - c); }
    EXPECT(l.quit()); for (const auto& f : l.files(named(L"*").c_str())) if (std::find(before.begin(), before.end(), f) == before.end()) verify(f.c_str(), wall + 0.5 - paused);
}
static void cycles(const wchar_t* exe, const wchar_t* folder, int count) {
    Luna l; l.folder = folder; EXPECT(l.launch(exe)); if (!l.window) return; Sleep(1000); l.print("idle"); int bad = 0; DWORD earlyHandles = 0; const size_t had = l.files(named(L"*").c_str()).size();
    for (int i = 1; i <= count; ++i) { l.startStop(); if (l.waitFor(true, 5000) < 0) { ++bad; break; } Sleep(250); l.startStop(); if (l.waitFor(false, 10000) < 0) { ++bad; break; } Sleep(350); if (i == 5 || i % 20 == 0) { char s[16]; sprintf_s(s, "cycle %d", i); l.print(s); } if (i == count / 2) earlyHandles = l.handles(); }
    // Memory warms up over the first 200 or so recordings and then stays level, so check a ceiling rather than a slope.
    // The driver keeps one event per recording (docs/PERFORMANCE.md).
    { const double mb = l.memory().PrivateUsage / 1048576., h = (double(l.handles()) - double(earlyHandles)) / (count - count / 2); printf("  finally %.1f MB committed; %+.2f handles per cycle\n", mb, h); EXPECT(mb < 24 && h < 1.5); }
    const auto made = l.files(named(L"*").c_str()); printf("  %zu files from %d cycles\n", made.size() - had, count); EXPECT(!bad && made.size() - had == size_t(count)); int broken = 0; EXPECT(l.quit());
    for (size_t i = had; i < made.size(); i += (std::max)(size_t(1), made.size() / 10)) { const Track t = decode(made[i].c_str()); broken += !t.ok || (!soundOnly && t.times.empty()) || t.pcm.empty(); } EXPECT(broken == 0);
}

static void robust(const std::wstring& exe, const std::wstring& root, bool crashOnly) {
    const std::wstring ini = exe.substr(0, exe.find_last_of(L'\\') + 1) + L"Luna.ini";
    const auto folder = [&](const std::wstring& f) { WritePrivateProfileStringW(L"Luna", L"OutputDirectory", f.c_str(), ini.c_str()); };
    const auto fresh = [&](const wchar_t* name) { const std::wstring f = root + L"\\" + name; folder(f); Luna l; l.folder = f; return l; };
    const auto only = [&](Luna& l, double seconds) { const auto f = l.files(named(L"*").c_str()); EXPECT(f.size() == 1); if (f.size() == 1) verify(f[0].c_str(), seconds); };
    const auto recordFor = [](Luna& l, int ms) { l.startStop(); EXPECT(l.waitFor(true, 5000) >= 0); Sleep(ms); };

    if (!crashOnly) {
    printf("unicode folder, created on demand; exit while recording saves the file\n");
    { Luna l = fresh(L"\u6708 \u041b\u0443\u043d\u0430 \u00e9\\nested"); EXPECT(l.launch(exe.c_str())); recordFor(l, 2000); EXPECT(l.quit()); only(l, 2.1); }
    printf("second instance exits, first keeps running; Explorer restart; unusual commands\n");
    { Luna l = fresh(L"instance"); EXPECT(l.launch(exe.c_str())); STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION q{}; std::wstring c = exe; CreateProcessW(exe.c_str(), c.data(), 0, 0, 0, 0, 0, 0, &si, &q);
      EXPECT(WaitForSingleObject(q.hProcess, 3000) == WAIT_OBJECT_0); EXPECT(WaitForSingleObject(l.p.hProcess, 0) == WAIT_TIMEOUT);
      l.pauseResume(); PostMessageW(l.window, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0); Sleep(300); EXPECT(l.files(L"*").empty()); recordFor(l, 1500); PostMessageW(l.window, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0); PostMessageW(l.window, WM_COMMAND, 12, 0); l.startStop(); EXPECT(l.waitFor(false, 8000) >= 0); Sleep(300); EXPECT(l.quit()); only(l, 1.6);
      wchar_t q2[32]; GetPrivateProfileStringW(L"Luna", L"Quality", L"", q2, 32, ini.c_str()); EXPECT(!wcscmp(q2, L"Compact")); }
    printf("unavailable folder: no recording, still usable afterwards\n");
    { folder(L"Q:\\missing\\folder"); Luna l; l.folder = root; EXPECT(l.launch(exe.c_str())); l.startStop(); Sleep(1500); EXPECT(WaitForSingleObject(l.p.hProcess, 0) == WAIT_TIMEOUT); l.print("after failure"); EXPECT(l.quit()); }
    printf("system shutdown while recording\n");
    { Luna l = fresh(L"shutdown"); EXPECT(l.launch(exe.c_str())); recordFor(l, 2000); EXPECT(SendMessageW(l.window, WM_QUERYENDSESSION, 0, 0)); SendMessageW(l.window, WM_ENDSESSION, TRUE, 0); EXPECT(l.files(named(L"*.recording").c_str()).empty()); only(l, 2.1); EXPECT(l.quit()); }
    printf("sleep and wake-up: slept time is not in the file\n");
    { Luna l = fresh(L"sleep"); EXPECT(l.launch(exe.c_str())); recordFor(l, 2000); PostMessageW(l.window, WM_POWERBROADCAST, PBT_APMSUSPEND, 0); Sleep(2500); PostMessageW(l.window, WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0); Sleep(1500); l.startStop(); EXPECT(l.waitFor(false, 8000) >= 0); EXPECT(l.quit()); only(l, 3.6); }
    printf("stop while paused; stop during start; key mashing\n");
    { Luna l = fresh(L"mash"); EXPECT(l.launch(exe.c_str())); recordFor(l, 1500); l.pauseResume(); Sleep(700); l.startStop(); EXPECT(l.waitFor(false, 8000) >= 0); Sleep(400); only(l, 1.6); l.startStop(); l.startStop(); Sleep(1500); EXPECT(l.files(named(L"*.recording").c_str()).empty()); for (const auto& x : l.files(L"*")) if (!x.ends_with(L".")) EXPECT(decode(x.c_str()).ok);
      srand(7); for (int i = 0; i < 60; ++i) { rand() % 3 ? l.pauseResume() : l.startStop(); Sleep(rand() % 120); } Sleep(1500); EXPECT(WaitForSingleObject(l.p.hProcess, 0) == WAIT_TIMEOUT); EXPECT(l.quit()); EXPECT(l.files(named(L"*.recording").c_str()).empty()); int bad = 0; const auto f = l.files(named(L"*").c_str()); for (const auto& x : f) bad += !decode(x.c_str()).ok; printf("  %zu files, %d unreadable\n", f.size(), bad); EXPECT(!bad); }
    }
    printf("killed while recording: the partial file survives\n");
    { Luna l = fresh(L"crash"); EXPECT(l.launch(exe.c_str())); recordFor(l, 25'000); TerminateProcess(l.p.hProcess, 1); Sleep(300); const auto f = l.files(named(L"*.recording").c_str()); EXPECT(f.size() == 1); if (f.size() == 1) { const Track t = decode(f[0].c_str()); printf("  readable %d, %zu frames up to %.1f s, %.1f s of audio, reported duration %.1f s\n", t.ok, t.times.size(), t.times.empty() ? 0 : t.times.back() / 1e7, t.rate ? double(t.pcm.size()) / t.ch / t.rate : 0, t.duration); EXPECT(t.ok && (soundOnly ? double(t.pcm.size()) / t.ch / t.rate : t.times.empty() ? 0 : t.times.back() / 1e7) > 25 - 8); } }
}

// Lets the probe present any endpoint as the "default" without changing the system.
struct PickedDevice : IMMDeviceEnumerator {
    IMMDevice* device; explicit PickedDevice(IMMDevice* d) : device(d) {}
    STDMETHODIMP QueryInterface(REFIID, void**) override { return E_NOINTERFACE; } STDMETHODIMP_(ULONG) AddRef() override { return 1; } STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP EnumAudioEndpoints(EDataFlow, DWORD, IMMDeviceCollection**) override { return E_NOTIMPL; } STDMETHODIMP GetDefaultAudioEndpoint(EDataFlow, ERole, IMMDevice** d) override { device->AddRef(); *d = device; return S_OK; }
    STDMETHODIMP GetDevice(LPCWSTR, IMMDevice**) override { return E_NOTIMPL; } STDMETHODIMP RegisterEndpointNotificationCallback(IMMNotificationClient*) override { return S_OK; } STDMETHODIMP UnregisterEndpointNotificationCallback(IMMNotificationClient*) override { return S_OK; }
};
static void level(const char* label, IMMDevice* d, AudioSource::Kind kind) {
    ComPtr<IPropertyStore> p; PROPVARIANT name; PropVariantInit(&name); d->OpenPropertyStore(STGM_READ, &p); p->GetValue(PKEY_Device_FriendlyName, &name); PickedDevice picked(d);
    AudioSource s(kind); HRESULT hr = s.open(&picked); const Ticks t0 = nowTicks(); s.timeline.restart(0); if (SUCCEEDED(hr)) hr = s.start(); std::vector<float> all(44100 * 2); int64_t got = 0;
    for (int i = 0; i < 22 && SUCCEEDED(hr); ++i) { Sleep(100); hr = s.pump(t0, 0); const int n = int((std::min)(int64_t(all.size()) - got, s.timeline.writePosition() - got)); if (n > 0) s.timeline.read(&all[got], n), got += n; }
    double sum = 0, top = 0; for (float x : all) sum += x * x, top = (std::max)(top, double(fabs(x)));
    printf("  %-18s %-44ls hr=%08lx samples=%lld rms=%.6f peak=%.6f gaps=%u\n", label, name.vt == VT_LPWSTR ? name.pwszVal : L"?", hr, got, sqrt(sum / all.size()), top, s.timeline.gaps());
}
static void audio() {
    ComPtr<IMMDeviceEnumerator> e; CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e)); ComPtr<IMMDevice> d;
    if (SUCCEEDED(e->GetDefaultAudioEndpoint(eRender, eConsole, &d))) level("default playback", d.Get(), AudioSource::Kind::System); d.Reset();
    if (SUCCEEDED(e->GetDefaultAudioEndpoint(eCapture, eConsole, &d))) level("default microphone", d.Get(), AudioSource::Kind::Microphone);
    ComPtr<IMMDeviceCollection> all; UINT n = 0; if (SUCCEEDED(e->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &all))) all->GetCount(&n);
    for (UINT i = 0; i < n; ++i) { d.Reset(); if (SUCCEEDED(all->Item(i, &d))) level("microphone", d.Get(), AudioSource::Kind::Microphone); }
}

// 40 s of a 440 Hz tone as .mp3 in each quality, and what a crash after 25 s leaves of it.
static void testSound() {
    wchar_t temp[MAX_PATH]; GetTempPathW(MAX_PATH, temp); const std::wstring stem = std::wstring(temp) + L"LunaSound" + std::to_wstring(GetCurrentProcessId()), path = stem + L".mp3", cut = stem + L".cut.mp3";
    for (const Quality q : {Quality::Extreme, Quality::Compact, Quality::Clear}) {
        const uint32_t rate = profileFor(q).soundBitrate; int bad = 0; uint64_t size = 0;
        {
            AudioEncoder audio; RecordingWriter w; EXPECT(SUCCEEDED(audio.open(rate, AudioEncoder::Format::Mp3))); EXPECT(SUCCEEDED(w.openMp3(path.c_str())));
            const auto put = [&] { for (ComPtr<IMFSample> p; audio.next(&p) == S_OK; p.Reset()) bad += FAILED(w.writeAudio(p.Get())); };
            for (int i = 0; i < 400; ++i) {
                ComPtr<IMFMediaBuffer> b; MFCreateMemoryBuffer(8820, &b); BYTE* p; b->Lock(&p, nullptr, nullptr); for (int k = 0; k < 4410; ++k) ((int16_t*)p)[k] = int16_t(8000 * sin(2 * 3.14159265 * 440 * (i * 4410 + k) / 44100)); b->Unlock(); b->SetCurrentLength(8820);
                ComPtr<IMFSample> s; MFCreateSample(&s); s->AddBuffer(b.Get()); s->SetSampleTime(i * kTicksPerSecond / 10); s->SetSampleDuration(kTicksPerSecond / 10); bad += FAILED(audio.submit(s.Get())); put();
                if (i == 249) {
                    HANDLE in = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr), out = CreateFileW(cut.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
                    char c[4096]; DWORD n, m; while (ReadFile(in, c, sizeof c, &n, nullptr) && n) WriteFile(out, c, n, &m, nullptr); CloseHandle(in); CloseHandle(out);
                }
            }
            EXPECT(SUCCEEDED(audio.drain())); put(); EXPECT(!bad); EXPECT(SUCCEEDED(w.finalize())); size = w.bytesWritten();
        }
        const Track all = decode(path.c_str()), part = decode(cut.c_str()); const auto seconds = [](const Track& t) { return t.rate ? double(t.pcm.size()) / t.ch / t.rate : 0; };
        const double level = all.pcm.size() > 132300 ? tone(&all.pcm[88200], 44100, 440, 44100) : 0;
        printf("  mp3 %u kbps: %.2f s, %llu bytes, tone %.3f; after 25 s a crash keeps %.2f s\n", rate / 1000, seconds(all), size, level, seconds(part));
        EXPECT(all.ok && fabs(seconds(all) - 40) < 0.15 && fabs(all.duration - 40) < 0.15); EXPECT(fabs(level - 8000 / 32768.0) < 0.02); EXPECT(fabs(size * 8.0 / 40 / rate - 1) < 0.02); EXPECT(part.ok && seconds(part) > 24);
        DeleteFileW(path.c_str()); DeleteFileW(cut.c_str());
    }
}

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0); SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); CoInitializeEx(nullptr, COINIT_MULTITHREADED); MFStartup(MF_VERSION); timeBeginPeriod(1);
    const std::wstring mode = argc > 1 ? argv[1] : L""; char text[512] = ""; if (argc > 2) WideCharToMultiByte(CP_UTF8, 0, argv[2], -1, text, 512, nullptr, nullptr);
    if (argc > 3) { const std::wstring exe = argv[2]; soundOnly = GetPrivateProfileIntW(L"Luna", L"SoundOnly", 0, (exe.substr(0, exe.find_last_of(L'\\') + 1) + L"Luna.ini").c_str()) != 0; }
    if (mode == L"unit") { testLayout(); testKeyFrames(); testGovernor(); testDetail(); testTimeline(); testFingerprint(); testRename(); testSound(); for (int lag : {0, 8, -8}) testWriter(lag); }
    else if (mode == L"verify" && argc > 2) { char dump[512] = ""; if (argc > 4) WideCharToMultiByte(CP_UTF8, 0, argv[3], -1, dump, 512, nullptr, nullptr); verify(argv[2], 0, *dump ? dump : nullptr, argc > 4 ? _wtof(argv[4]) : 0); }
    else if (mode == L"audio") audio();
    else if (mode == L"sync" && argc > 2) sync(argv[2]);
    else if (mode == L"show" && argc > 7) return show(text, _wtof(argv[3]), _wtoi(argv[4]), _wtoi(argv[5]), _wtoi(argv[6]), _wtoi(argv[7]));
    else if (mode == L"record" && argc > 4) record(argv[2], argv[3], _wtoi(argv[4]), argc > 5 ? _wtoi(argv[5]) : 0);
    else if (mode == L"robust" && argc > 3) robust(argv[2], argv[3], argc > 4);
    else if (mode == L"cycles" && argc > 4) cycles(argv[2], argv[3], _wtoi(argv[4]));
    else return printf("see the comment at the top of LunaTest.cpp\n"), 2;
    printf(failures ? "%d FAILED\n" : "PASS\n", failures); return failures != 0;
}
