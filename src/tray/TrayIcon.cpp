#include "tray/TrayIcon.h"

#include <commctrl.h>

namespace luna {

TrayIcon::~TrayIcon() {
    NOTIFYICONDATAW d = data(0);
    Shell_NotifyIconW(NIM_DELETE, &d);
    if (icon_) DestroyIcon(icon_);
}

NOTIFYICONDATAW TrayIcon::data(UINT flags) const {
    NOTIFYICONDATAW d{};
    d.cbSize = sizeof(d);
    d.hWnd = window_;
    d.uID = 1;
    d.uFlags = flags;
    d.uCallbackMessage = message_;
    d.hIcon = icon_;
    wcsncpy_s(d.szTip, tooltip_.c_str(), _TRUNCATE);
    return d;
}

void TrayIcon::loadIcon() {
    HICON icon = nullptr;
    if (FAILED(LoadIconMetric(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(resource_), LIM_SMALL, &icon))) return;
    if (icon_) DestroyIcon(icon_);
    icon_ = icon;
}

void TrayIcon::show() {
    loadIcon();
    NOTIFYICONDATAW d = data(NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP);
    if (!Shell_NotifyIconW(NIM_ADD, &d)) Shell_NotifyIconW(NIM_MODIFY, &d);
    d.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &d);
}

RECT TrayIcon::rect() const {
    NOTIFYICONIDENTIFIER id{};
    id.cbSize = sizeof(id);
    id.hWnd = window_;
    id.uID = 1;
    RECT r{};
    if (SUCCEEDED(Shell_NotifyIconGetRect(&id, &r))) return r;
    POINT p{};
    GetCursorPos(&p);
    return {p.x, p.y, p.x + 1, p.y + 1};
}

void TrayIcon::setIcon(int resource) {
    if (resource == resource_) return;
    resource_ = resource;
    loadIcon();
    NOTIFYICONDATAW d = data(NIF_ICON);
    Shell_NotifyIconW(NIM_MODIFY, &d);
}

void TrayIcon::setTooltip(const std::wstring& text) {
    if (text == tooltip_) return;
    tooltip_ = text;
    NOTIFYICONDATAW d = data(NIF_TIP | NIF_SHOWTIP);
    Shell_NotifyIconW(NIM_MODIFY, &d);
}

void TrayIcon::notify(const std::wstring& title, const std::wstring& text, bool warning) {
    NOTIFYICONDATAW d = data(NIF_INFO);
    wcsncpy_s(d.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(d.szInfo, text.c_str(), _TRUNCATE);
    d.dwInfoFlags = (warning ? NIIF_WARNING : NIIF_NONE) | NIIF_NOSOUND | NIIF_RESPECT_QUIET_TIME;
    Shell_NotifyIconW(NIM_MODIFY, &d);
}

}  // namespace luna
