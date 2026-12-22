#include "capture/Displays.h"

#include <algorithm>
#include <cmath>

namespace luna {
namespace {

RECT boundsOf(const std::vector<RECT>& rects) {
    RECT all = rects.front();
    for (const RECT& r : rects) {
        all.left = (std::min)(all.left, r.left);
        all.top = (std::min)(all.top, r.top);
        all.right = (std::max)(all.right, r.right);
        all.bottom = (std::max)(all.bottom, r.bottom);
    }
    return all;
}

double fitScale(LONG w, LONG h, SIZE box) {
    return (std::min)({1.0, static_cast<double>(box.cx) / w, static_cast<double>(box.cy) / h});
}

BOOL CALLBACK onMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM param) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    Display d;
    d.monitor = monitor;
    d.rect = info.rcMonitor;
    d.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    d.deviceName = info.szDevice;
    DISPLAY_DEVICEW device{};
    device.cb = sizeof(device);
    if (EnumDisplayDevicesW(info.szDevice, 0, &device, EDD_GET_DEVICE_INTERFACE_NAME))
        d.stableId = device.DeviceID;
    reinterpret_cast<std::vector<Display>*>(param)->push_back(std::move(d));
    return TRUE;
}

}  // namespace

std::vector<Display> enumerateDisplays() {
    std::vector<Display> displays;
    EnumDisplayMonitors(nullptr, nullptr, onMonitor, reinterpret_cast<LPARAM>(&displays));
    std::sort(displays.begin(), displays.end(), [](const Display& a, const Display& b) {
        return CompareStringOrdinal(a.deviceName.c_str(), -1, b.deviceName.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
    return displays;
}

SIZE fitOutput(const std::vector<RECT>& sources, SIZE limit) {
    const RECT all = boundsOf(sources);
    const LONG w = all.right - all.left;
    const LONG h = all.bottom - all.top;
    if (h > w) std::swap(limit.cx, limit.cy);
    const double scale = fitScale(w, h, limit);
    const auto even = [](double v) { return (std::max)(16L, std::lround(v / 2) * 2); };
    return {even(w * scale), even(h * scale)};
}

Layout arrange(const std::vector<RECT>& sources, SIZE output) {
    Layout layout;
    layout.output = output;
    const RECT all = boundsOf(sources);
    const LONG w = all.right - all.left;
    const LONG h = all.bottom - all.top;
    // fitOutput() rounds to even sizes; absorb that pixel instead of adding a border.
    const auto axis = [](LONG size, double scale, LONG box, double& offset) {
        if (std::fabs(size * scale - box) <= 2) {
            offset = 0;
            return static_cast<double>(box) / size;
        }
        offset = std::floor((box - size * scale) / 2);
        return scale;
    };
    const double scale = fitScale(w, h, output);
    double x0 = 0;
    double y0 = 0;
    const double sx = axis(w, scale, output.cx, x0);
    const double sy = axis(h, scale, output.cy, y0);
    // Even edges, because colour is stored at half resolution.
    const auto even = [](double v) { return std::lround(v / 2) * 2; };
    for (const RECT& r : sources) {
        layout.targets.push_back({even(x0 + (r.left - all.left) * sx), even(y0 + (r.top - all.top) * sy),
                                  even(x0 + (r.right - all.left) * sx), even(y0 + (r.bottom - all.top) * sy)});
    }
    return layout;
}

}  // namespace luna
