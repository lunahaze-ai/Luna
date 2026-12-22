#include "ui/Theme.h"

namespace luna::ui {
namespace {

gp::Color system(int index) {
    gp::Color c;
    c.SetFromCOLORREF(GetSysColor(index));
    return c;
}

bool lightApps() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return value != 0;
}

Theme preferences() {
    Theme t;
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
    t.highContrast = (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
    BOOL animate = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
    t.motion = animate != FALSE;
    if (t.highContrast) {
        t.window = t.card = t.field = system(COLOR_WINDOW);
        t.cardHover = t.accent = t.danger = system(COLOR_HIGHLIGHT);
        t.accentText = system(COLOR_HIGHLIGHTTEXT);
        t.stroke = t.text = t.textDim = t.warning = t.track = t.knob = system(COLOR_WINDOWTEXT);
    }
    return t;
}

void setDark(Theme& t) {
    t.dark = true;
    // Night: near-black with a cool cast. Lavender marks what is chosen or pointed
    // at, coral only what records.
    t.window = rgb(0x101218, 0.97f);
    t.card = rgb(0x23252E);
    t.cardHover = rgb(0x2B2838);
    t.stroke = rgb(0xFFFFFF, 0.2f);
    t.field = rgb(0x1A1C24);
    t.track = rgb(0x3A3C47);
    t.knob = rgb(0xB9BAC4);
    t.text = rgb(0xF4F4F7);
    t.textDim = rgb(0xA3A4AF);
    t.accent = rgb(0xB79CFF);
    t.accentText = rgb(0x14121C);
    t.danger = rgb(0xF26B6B);
    t.warning = rgb(0xFFC46B);
}

}  // namespace

Theme Theme::panel() {
    Theme t = preferences();
    if (t.highContrast) return t;
    setDark(t);
    if (!lightApps()) return t;
    t.dark = false;
    t.window = rgb(0xFDFDFE, 0.98f);
    t.card = rgb(0xEFEFF4);
    t.cardHover = rgb(0xEEE9FB);
    t.stroke = rgb(0x1A1530, 0.16f);
    t.field = rgb(0xF5F5F9);
    t.track = rgb(0xD3D3DC);
    t.knob = rgb(0xFFFFFF);
    t.text = rgb(0x1B1B22);
    t.textDim = rgb(0x63636F);
    t.accent = rgb(0x6D45D0);
    t.accentText = rgb(0xFFFFFF);
    t.danger = rgb(0xD23B45);
    t.warning = rgb(0x935600);
    return t;
}

Theme Theme::floating() {
    Theme t = preferences();
    if (!t.highContrast) setDark(t);
    return t;
}

bool canKeepPrivate() {
    // Before Windows 10 version 2004 the same request blacks the window out
    // instead of removing it, so recordings would contain a black box.
    using GetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
    const auto getVersion =
        reinterpret_cast<GetVersion>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    return getVersion && getVersion(&version) == 0 && version.dwBuildNumber >= 19041;
}

bool keepPrivate(HWND window) {
    return canKeepPrivate() && SetWindowDisplayAffinity(window, WDA_EXCLUDEFROMCAPTURE) != FALSE;
}

void Tween::set(float target, int milliseconds) {
    if (target == to_) return;
    from_ = value();
    to_ = target;
    start_ = nowTicks();
    duration_ = milliseconds * kTicksPerMs;
}

bool Tween::active() const { return duration_ && nowTicks() - start_ < duration_; }

float Tween::value() const {
    if (!active()) return to_;
    const float left = 1 - static_cast<float>(nowTicks() - start_) / static_cast<float>(duration_);
    return to_ + (from_ - to_) * left * left * left;  // fast start, soft landing
}

std::wstring formatClock(Ticks duration) {
    const auto s = static_cast<unsigned>(duration / kTicksPerSecond);
    wchar_t text[24];
    if (s >= 3600) {
        swprintf_s(text, L"%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
    } else {
        swprintf_s(text, L"%u:%02u", s / 60, s % 60);
    }
    return text;
}

std::wstring formatSize(uint64_t bytes) {
    wchar_t text[32];
    swprintf_s(text, L"%.1f MB", static_cast<double>(bytes) / (1 << 20));
    return text;
}

float meter(float peak) { return peak < 0.001f ? 0 : std::clamp((20 * std::log10(peak) + 54) / 48, 0.0f, 1.0f); }

}  // namespace luna::ui
