#include "capture/ScreenCapture.h"

#include <algorithm>
#include <cmath>

#include "ScalePS.h"
#include "ScaleVS.h"

namespace luna {
namespace {

constexpr Ticks kReconnectInterval = kTicksPerSecond;
constexpr UINT kFirstFrameTimeoutMs = 200;
constexpr int kMaxCursor = 128;
constexpr int kCursorCanvas = kMaxCursor + 4;

struct ShaderConstants {
    float origin[2];
    float axisX[2];
    float axisY[2];
    float size[2];
    int32_t taps;
    int32_t unused[3];
};
static_assert(sizeof(ShaderConstants) == 48);

uint8_t toByte(int v) { return static_cast<uint8_t>(std::clamp(v, 0, 255)); }

// BT.601 limited range, matching Scale.hlsl.
uint32_t toRgb(int y, int u, int v) {
    const int c = 298 * (y - 16) + 128;
    u -= 128;
    v -= 128;
    return toByte((c + 409 * v) >> 8) << 16 | toByte((c - 100 * u - 208 * v) >> 8) << 8 | toByte((c + 516 * u) >> 8);
}

// While the lock screen or a UAC prompt is up there is nothing to connect to;
// checking first avoids creating a graphics device on every retry.
bool desktopAccessible() {
    const HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (desktop) CloseDesktop(desktop);
    return desktop != nullptr;
}


}  // namespace

ScreenCapture::~ScreenCapture() {
    disconnect();
    if (cursorDc_) {
        SelectObject(cursorDc_, previousBitmap_);
        DeleteObject(cursorBitmap_);
        DeleteDC(cursorDc_);
    }
}

void ScreenCapture::disconnect() {
    monitors_.clear();
    devices_.clear();
}

HRESULT ScreenCapture::open(const std::wstring& deviceName, SIZE limit) {
    deviceName_ = deviceName;
    std::vector<RECT> sources;
    for (const Display& d : enumerateDisplays())
        if (deviceName_.empty() || d.deviceName == deviceName_) sources.push_back(d.rect);
    if (sources.empty()) return DXGI_ERROR_NOT_FOUND;
    output_ = fitOutput(sources, limit);

    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), kCursorCanvas, -kCursorCanvas, 1, 32, BI_RGB};
    cursorDc_ = CreateCompatibleDC(nullptr);
    cursorBitmap_ = CreateDIBSection(cursorDc_, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&cursorPixels_),
                                     nullptr, 0);
    if (!cursorDc_ || !cursorBitmap_) return E_OUTOFMEMORY;
    previousBitmap_ = SelectObject(cursorDc_, cursorBitmap_);
    return connect();
}

bool ScreenCapture::displayMissing() const { return monitors_.empty() && desktopAccessible(); }

HRESULT ScreenCapture::connect() {
    disconnect();
    retryAt_ = nowTicks() + kReconnectInterval;

    struct Found {
        ComPtr<IDXGIAdapter1> adapter;
        ComPtr<IDXGIOutput> output;
    };
    std::vector<Found> found;
    std::vector<RECT> sources;
    ComPtr<IDXGIFactory1> factory;
    LUNA_CHECK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) == S_OK; ++a) {
        ComPtr<IDXGIOutput> output;
        for (UINT o = 0; adapter->EnumOutputs(o, &output) == S_OK; ++o) {
            DXGI_OUTPUT_DESC desc{};
            if (FAILED(output->GetDesc(&desc)) || !desc.AttachedToDesktop) continue;
            if (!deviceName_.empty() && deviceName_ != desc.DeviceName) continue;
            found.push_back({adapter, output});
            sources.push_back(desc.DesktopCoordinates);
        }
    }
    if (found.empty()) return DXGI_ERROR_NOT_FOUND;

    const Layout layout = arrange(sources, output_);
    for (size_t i = 0; i < found.size(); ++i) {
        const HRESULT hr = attach(found[i].adapter.Get(), found[i].output.Get(), layout.targets[i]);
        if (FAILED(hr)) {
            disconnect();
            return hr;
        }
    }
    return S_OK;
}

HRESULT ScreenCapture::deviceFor(IDXGIAdapter1* adapter, size_t* index) {
    DXGI_ADAPTER_DESC1 desc{};
    LUNA_CHECK(adapter->GetDesc1(&desc));
    for (size_t i = 0; i < devices_.size(); ++i) {
        if (memcmp(&devices_[i].adapter, &desc.AdapterLuid, sizeof(LUID)) == 0) {
            *index = i;
            return S_OK;
        }
    }
    Device d;
    d.adapter = desc.AdapterLuid;
    // One thread uses the device, so the driver needs no locks or worker threads.
    LUNA_CHECK(D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                 D3D11_CREATE_DEVICE_SINGLETHREADED |
                                     D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS,
                                 nullptr, 0, D3D11_SDK_VERSION, &d.device, nullptr, &d.context));
    LUNA_CHECK(d.device->CreateVertexShader(kScaleVS, sizeof(kScaleVS), nullptr, &d.vertexShader));
    LUNA_CHECK(d.device->CreatePixelShader(kScalePS, sizeof(kScalePS), nullptr, &d.pixelShader));
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    LUNA_CHECK(d.device->CreateSamplerState(&sampler, &d.sampler));
    const D3D11_BUFFER_DESC buffer{sizeof(ShaderConstants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    LUNA_CHECK(d.device->CreateBuffer(&buffer, nullptr, &d.constants));

    // Everything but the source texture stays bound for the whole recording.
    d.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    d.context->VSSetShader(d.vertexShader.Get(), nullptr, 0);
    d.context->PSSetShader(d.pixelShader.Get(), nullptr, 0);
    d.context->PSSetSamplers(0, 1, d.sampler.GetAddressOf());
    d.context->VSSetConstantBuffers(0, 1, d.constants.GetAddressOf());
    d.context->PSSetConstantBuffers(0, 1, d.constants.GetAddressOf());
    *index = devices_.size();
    devices_.push_back(std::move(d));
    return S_OK;
}

HRESULT ScreenCapture::attach(IDXGIAdapter1* adapter, IDXGIOutput* output, const RECT& target) {
    Monitor m;
    LUNA_CHECK(deviceFor(adapter, &m.device));
    ID3D11Device* device = devices_[m.device].device.Get();
    DXGI_OUTPUT_DESC desc{};
    LUNA_CHECK(output->GetDesc(&desc));
    m.source = desc.DesktopCoordinates;
    m.rotation = desc.Rotation;
    m.target = target;
    ComPtr<IDXGIOutput1> output1;
    LUNA_CHECK(output->QueryInterface(IID_PPV_ARGS(&output1)));
    LUNA_CHECK(output1->DuplicateOutput(device, &m.duplication));

    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = static_cast<UINT>(target.right - target.left);
    texture.Height = static_cast<UINT>(target.bottom - target.top) * 3 / 2;  // see Scale.hlsl
    if (!texture.Width || !texture.Height) return E_INVALIDARG;
    texture.MipLevels = texture.ArraySize = 1;
    texture.Format = DXGI_FORMAT_R8_UNORM;
    texture.SampleDesc.Count = 1;
    texture.BindFlags = D3D11_BIND_RENDER_TARGET;
    LUNA_CHECK(device->CreateTexture2D(&texture, nullptr, &m.scaled));
    LUNA_CHECK(device->CreateRenderTargetView(m.scaled.Get(), nullptr, &m.scaledView));
    texture.BindFlags = 0;
    texture.Usage = D3D11_USAGE_STAGING;
    texture.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    LUNA_CHECK(device->CreateTexture2D(&texture, nullptr, &m.readback));
    monitors_.push_back(std::move(m));
    return S_OK;
}

HRESULT ScreenCapture::render(Monitor& m, ID3D11Texture2D* desktop) {
    Device& d = devices_[m.device];
    ComPtr<ID3D11ShaderResourceView> view;
    LUNA_CHECK(d.device->CreateShaderResourceView(desktop, nullptr, &view));

    // Duplicated images are never rotated; map upright picture coordinates back.
    ShaderConstants c{};
    switch (m.rotation) {
        case DXGI_MODE_ROTATION_ROTATE90:
            c = {{0, 1}, {0, -1}, {1, 0}};
            break;
        case DXGI_MODE_ROTATION_ROTATE180:
            c = {{1, 1}, {-1, 0}, {0, -1}};
            break;
        case DXGI_MODE_ROTATION_ROTATE270:
            c = {{1, 0}, {0, 1}, {-1, 0}};
            break;
        default:
            c = {{0, 0}, {1, 0}, {0, 1}};
            break;
    }
    const float width = static_cast<float>(m.target.right - m.target.left);
    const float height = static_cast<float>(m.target.bottom - m.target.top);
    const float shrink = (m.source.right - m.source.left) / width;
    c.size[0] = width;
    c.size[1] = height;
    c.taps = std::clamp(static_cast<int>(std::ceil(shrink - 0.01f)), 1, 6);
    d.context->UpdateSubresource(d.constants.Get(), 0, nullptr, &c, 0, 0);

    const D3D11_VIEWPORT viewport{0, 0, width, height * 1.5f, 0, 1};
    d.context->RSSetViewports(1, &viewport);
    d.context->OMSetRenderTargets(1, m.scaledView.GetAddressOf(), nullptr);
    d.context->PSSetShaderResources(0, 1, view.GetAddressOf());
    d.context->Draw(3, 0);
    ID3D11ShaderResourceView* none = nullptr;
    d.context->PSSetShaderResources(0, 1, &none);
    d.context->CopyResource(m.readback.Get(), m.scaled.Get());
    d.context->Flush();
    return S_OK;
}

HRESULT ScreenCapture::pollMonitor(Monitor& m, UINT timeoutMs, bool* changed) {
    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> resource;
    HRESULT hr = m.duplication->AcquireNextFrame(timeoutMs, &info, &resource);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) return S_OK;
    LUNA_CHECK(hr);
    if (info.LastMouseUpdateTime.QuadPart) m.cursorVisible = info.PointerPosition.Visible != FALSE;
    if (info.LastPresentTime.QuadPart || !m.hasImage) {
        ComPtr<ID3D11Texture2D> desktop;
        hr = resource.As(&desktop);
        if (SUCCEEDED(hr)) hr = render(m, desktop.Get());
        if (SUCCEEDED(hr)) {
            m.hasImage = true;
            *changed = true;
        }
    }
    const HRESULT released = m.duplication->ReleaseFrame();
    return FAILED(hr) ? hr : released;
}

bool ScreenCapture::poll() {
    bool changed = false;
    if (monitors_.empty()) {
        if (nowTicks() < retryAt_ || !desktopAccessible() || FAILED(connect())) return false;
        changed = true;
    }
    for (Monitor& m : monitors_) {
        if (FAILED(pollMonitor(m, m.hasImage ? 0 : kFirstFrameTimeoutMs, &changed))) {
            // Mode change, secure desktop, unplugged monitor or driver reset.
            // Keep showing the last picture until the display is back.
            disconnect();
            retryAt_ = 0;
            if (FAILED(connect())) return false;
            return true;
        }
    }
    return currentCursor() != cursor_ || changed;
}

ScreenCapture::Cursor ScreenCapture::currentCursor() const {
    // Windows sometimes draws the pointer into the desktop image itself. The
    // duplication then reports it as invisible, which avoids drawing it twice.
    if (std::none_of(monitors_.begin(), monitors_.end(), [](const Monitor& m) { return m.cursorVisible; })) return {};
    CURSORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetCursorInfo(&info) || !(info.flags & CURSOR_SHOWING)) return {};
    return {info.hCursor, info.ptScreenPos, true};
}

ScreenCapture::Planes ScreenCapture::planesOf(uint8_t* picture) const {
    const size_t luma = static_cast<size_t>(output_.cx) * output_.cy;
    return {picture, picture + luma, picture + luma + luma / 4};
}

void ScreenCapture::clear(uint8_t* picture) const {
    const size_t luma = static_cast<size_t>(output_.cx) * output_.cy;
    memset(picture, 16, luma);
    memset(picture + luma, 128, luma / 2);
}

void ScreenCapture::compose(uint8_t* picture) {
    if (monitors_.empty()) return;  // keep the previous picture
    LONG covered = 0;
    for (const Monitor& m : monitors_)
        covered += (m.target.right - m.target.left) * (m.target.bottom - m.target.top);
    if (covered < output_.cx * output_.cy) clear(picture);

    const Planes planes = planesOf(picture);
    const size_t stride = output_.cx;
    for (Monitor& m : monitors_) {
        if (!m.hasImage) continue;
        ID3D11DeviceContext* context = devices_[m.device].context.Get();
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(context->Map(m.readback.Get(), 0, D3D11_MAP_READ, 0, &map))) continue;
        const size_t width = m.target.right - m.target.left;
        const size_t height = m.target.bottom - m.target.top;
        const size_t left = m.target.left;
        const size_t top = m.target.top;
        const auto* row = static_cast<const uint8_t*>(map.pData);
        for (size_t y = 0; y < height; ++y, row += map.RowPitch) memcpy(planes.y + (top + y) * stride + left, row, width);
        for (size_t y = 0; y < height / 2; ++y, row += map.RowPitch) {
            const size_t offset = (top / 2 + y) * (stride / 2) + left / 2;
            memcpy(planes.u + offset, row, width / 2);
            memcpy(planes.v + offset, row + width / 2, width / 2);
        }
        context->Unmap(m.readback.Get(), 0);
    }
    cursor_ = currentCursor();
    if (cursor_.visible) drawCursor(planes);
}

void ScreenCapture::drawCursor(const Planes& planes) {
    const auto monitor = std::find_if(monitors_.begin(), monitors_.end(),
                                      [&](const Monitor& m) { return PtInRect(&m.source, cursor_.position); });
    if (monitor == monitors_.end()) return;
    ICONINFO icon{};
    if (!GetIconInfo(cursor_.handle, &icon)) return;
    BITMAP shape{};
    GetObjectW(icon.hbmMask, sizeof(shape), &shape);
    if (!icon.hbmColor) shape.bmHeight /= 2;  // monochrome cursors stack two masks
    if (icon.hbmColor) DeleteObject(icon.hbmColor);
    DeleteObject(icon.hbmMask);

    const double scale = static_cast<double>(monitor->target.right - monitor->target.left) /
                         (monitor->source.right - monitor->source.left);
    const int width = std::clamp(static_cast<int>(std::lround(shape.bmWidth * scale)), 1, kMaxCursor);
    const int height = std::clamp(static_cast<int>(std::lround(shape.bmHeight * scale)), 1, kMaxCursor);
    const double hotX = static_cast<double>(icon.xHotspot) * width / (std::max)(1L, shape.bmWidth);
    const double hotY = static_cast<double>(icon.yHotspot) * height / (std::max)(1L, shape.bmHeight);
    const int left = monitor->target.left +
                     static_cast<int>(std::lround((cursor_.position.x - monitor->source.left) * scale - hotX));
    const int top = monitor->target.top +
                    static_cast<int>(std::lround((cursor_.position.y - monitor->source.top) * scale - hotY));

    // GDI understands every cursor format, including inverting masks. Convert the
    // pixels underneath to RGB, let GDI blend the cursor, and convert them back.
    const int x0 = (std::max)(left, 0) & ~1;
    const int y0 = (std::max)(top, 0) & ~1;
    const int x1 = (std::min)(left + width + 1, static_cast<int>(output_.cx)) & ~1;
    const int y1 = (std::min)(top + height + 1, static_cast<int>(output_.cy)) & ~1;
    if (x0 >= x1 || y0 >= y1) return;
    const size_t stride = output_.cx;
    const auto canvas = [&](int x, int y) -> uint32_t& { return cursorPixels_[(y - y0) * kCursorCanvas + (x - x0)]; };
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const size_t chroma = y / 2 * (stride / 2) + x / 2;
            canvas(x, y) = toRgb(planes.y[y * stride + x], planes.u[chroma], planes.v[chroma]);
        }
    }
    DrawIconEx(cursorDc_, left - x0, top - y0, cursor_.handle, width, height, 0, nullptr, DI_NORMAL);
    GdiFlush();
    for (int y = y0; y < y1; y += 2) {
        for (int x = x0; x < x1; x += 2) {
            int red = 0;
            int green = 0;
            int blue = 0;
            for (int i = 0; i < 4; ++i) {
                const uint32_t c = canvas(x + (i & 1), y + (i >> 1));
                const int r = c >> 16 & 255;
                const int g = c >> 8 & 255;
                const int b = c & 255;
                planes.y[(y + (i >> 1)) * stride + x + (i & 1)] =
                    static_cast<uint8_t>((66 * r + 129 * g + 25 * b + 4224) >> 8);
                red += r;
                green += g;
                blue += b;
            }
            const size_t chroma = y / 2 * (stride / 2) + x / 2;
            planes.u[chroma] = static_cast<uint8_t>((112 * blue - 74 * green - 38 * red + 131584) >> 10);
            planes.v[chroma] = static_cast<uint8_t>((112 * red - 94 * green - 18 * blue + 131584) >> 10);
        }
    }
}

}  // namespace luna
