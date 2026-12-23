#include "ui/Theme.h"

namespace luna::ui {
namespace {

gp::Color system(int index) {
    gp::Color c;
    c.SetFromCOLORREF(GetSysColor(index));
    return c;
}

// The taskbar and what opens from it have their own light or dark setting.
bool lightTaskbar() {
    DWORD value = 0;
    DWORD size = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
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
        t.window = t.card = system(COLOR_WINDOW);
        t.cardHover = t.accent = t.danger = system(COLOR_HIGHLIGHT);
        t.accentText = system(COLOR_HIGHLIGHTTEXT);
        t.stroke = t.text = t.textDim = t.warning = t.track = t.knob = system(COLOR_WINDOWTEXT);
    }
    return t;
}

// The user's accent colour in the shade Windows uses for buttons on this background.
void setAccent(Theme& t) {
    BYTE shades[32]{};  // eight colours from light to dark: red, green, blue, unused
    DWORD size = sizeof(shades);
    t.accent = t.dark ? rgb(0x4CC2FF) : rgb(0x005FB8);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent", L"AccentPalette",
                     RRF_RT_REG_BINARY, nullptr, shades, &size) == ERROR_SUCCESS && size == sizeof(shades)) {
        const BYTE* c = shades + 4 * (t.dark ? 1 : 4);
        t.accent = gp::Color(255, c[0], c[1], c[2]);
    }
    const int light = (299 * t.accent.GetR() + 587 * t.accent.GetG() + 114 * t.accent.GetB()) / 1000;
    t.accentText = light > 140 ? rgb(0x000000) : rgb(0xFFFFFF);
}

// The neutral colours of Windows 11's own flyouts.
void setDark(Theme& t) {
    t.dark = true;
    t.window = rgb(0x2C2C2C);
    t.card = rgb(0xFFFFFF, 0.07f);
    t.cardHover = rgb(0xFFFFFF, 0.07f);
    t.stroke = rgb(0xFFFFFF, 0.11f);
    t.track = rgb(0x5C5C5C);
    t.knob = rgb(0xD0D0D0);
    t.text = rgb(0xFFFFFF);
    t.textDim = rgb(0xC5C5C5);
    t.danger = rgb(0xFF7B7B);
    t.warning = rgb(0xFFC46B);
    setAccent(t);
}

}  // namespace

Theme Theme::panel() {
    Theme t = preferences();
    if (t.highContrast) return t;
    setDark(t);
    if (!lightTaskbar()) return t;
    t.dark = false;
    t.window = rgb(0xF9F9F9);
    t.card = rgb(0xFFFFFF);
    t.cardHover = rgb(0x000000, 0.05f);
    t.stroke = rgb(0x000000, 0.12f);
    t.track = rgb(0x8A8A8A);
    t.knob = rgb(0xFFFFFF);
    t.text = rgb(0x1B1B1B);
    t.textDim = rgb(0x5D5D5D);
    t.danger = rgb(0xC42B1C);
    t.warning = rgb(0x8A5000);
    setAccent(t);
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
