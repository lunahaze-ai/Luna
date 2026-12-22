#pragma once
#include <d3d11.h>
#include <dxgi1_2.h>

#include <string>
#include <vector>

#include "capture/Displays.h"
#include "platform/Common.h"

namespace luna {

// Captures one monitor or the whole desktop through DXGI desktop duplication.
// Monitors are scaled on the GPU, so only picture-sized pixels reach the CPU.
// Used from a single thread.
class ScreenCapture {
public:
    ~ScreenCapture();

    // An empty device name selects the entire desktop. Fixes the picture size.
    HRESULT open(const std::wstring& deviceName, SIZE limit);
    SIZE outputSize() const { return output_; }

    // Collects pending desktop updates. Returns true if the picture changed.
    bool poll();
    // Writes the current picture in I420 format: Y, U and V planes, 1.5 bytes per pixel.
    void compose(uint8_t* picture);
    void clear(uint8_t* picture) const;
    // True while no recorded display is connected. The lock screen and UAC prompts
    // also interrupt capture, but briefly and by the user's choice.
    bool displayMissing() const;

private:
    struct Device {
        LUID adapter{};
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        ComPtr<ID3D11VertexShader> vertexShader;
        ComPtr<ID3D11PixelShader> pixelShader;
        ComPtr<ID3D11SamplerState> sampler;
        ComPtr<ID3D11Buffer> constants;
    };
    struct Monitor {
        size_t device = 0;
        RECT source{};
        RECT target{};
        DXGI_MODE_ROTATION rotation = DXGI_MODE_ROTATION_IDENTITY;
        ComPtr<IDXGIOutputDuplication> duplication;
        ComPtr<ID3D11Texture2D> scaled;
        ComPtr<ID3D11RenderTargetView> scaledView;
        ComPtr<ID3D11Texture2D> readback;
        bool hasImage = false;
        bool cursorVisible = false;
    };
    struct Cursor {
        HCURSOR handle = nullptr;
        POINT position{};
        bool visible = false;
        bool operator==(const Cursor& o) const {
            return handle == o.handle && position.x == o.position.x && position.y == o.position.y && visible == o.visible;
        }
    };

    struct Planes {
        uint8_t* y;
        uint8_t* u;
        uint8_t* v;
    };

    HRESULT connect();
    HRESULT deviceFor(IDXGIAdapter1* adapter, size_t* index);
    HRESULT attach(IDXGIAdapter1* adapter, IDXGIOutput* output, const RECT& target);
    HRESULT render(Monitor& monitor, ID3D11Texture2D* desktop);
    HRESULT pollMonitor(Monitor& monitor, UINT timeoutMs, bool* changed);
    Cursor currentCursor() const;
    Planes planesOf(uint8_t* picture) const;
    void drawCursor(const Planes& planes);
    void disconnect();

    std::wstring deviceName_;
    SIZE output_{};
    std::vector<Device> devices_;
    std::vector<Monitor> monitors_;
    Cursor cursor_;
    Ticks retryAt_ = 0;

    HDC cursorDc_ = nullptr;
    HBITMAP cursorBitmap_ = nullptr;
    HGDIOBJ previousBitmap_ = nullptr;
    uint32_t* cursorPixels_ = nullptr;
};

}  // namespace luna
