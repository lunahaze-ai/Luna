#pragma once
#include <string>

#include "platform/Common.h"

#include <shellapi.h>

namespace luna {

// The notification area icon, its tooltip and balloon notifications.
class TrayIcon {
public:
    TrayIcon(HWND window, UINT message) : window_(window), message_(message) {}
    ~TrayIcon();

    // Shows the icon; call again after Explorer restarts or the DPI changes.
    void show();
    RECT rect() const;  // on the screen; the pointer's position if unknown
    void setIcon(int resource);
    void setTooltip(const std::wstring& text);
    void notify(const std::wstring& title, const std::wstring& text, bool warning);

private:
    NOTIFYICONDATAW data(UINT flags) const;
    void loadIcon();

    HWND window_;
    UINT message_;
    int resource_ = 0;
    HICON icon_ = nullptr;
    std::wstring tooltip_;
};

}  // namespace luna
