#pragma once

#include <windows.h>
#include <d2d1_1.h>
#include <dcomp.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <memory>

#include "gfx/Painter.h"
#include "gfx/Renderer.h"

using Microsoft::WRL::ComPtr;

namespace gfx {

// Windows renderer: owns the whole GPU stack
//   D3D11 device -> two composition swap chains -> DirectComposition visuals.
//
// Visual[0] = video layer (opaque). Visual[1] = UI layer (premultiplied alpha).
// The compositor merges them at display refresh, so the UI can animate at its
// own cadence without ever waiting on the video layer.
class RendererWin32 final : public Renderer {
public:
    bool init(void* nativeWindow, void* toolkitWindow, int width, int height,
              float dpi) override;
    void resize(int width, int height) override;
    void render(const UiState& state, const VideoFrame& video, float dpi, Ui& ui) override;
    void shutdown() override;

    [[nodiscard]] bool ok() const override { return m_ok; }
    [[nodiscard]] bool hdrAvailable() const override { return m_hdrAvailable; }
    [[nodiscard]] bool hdrEnabled() const override { return m_hdrEnabled; }
    bool setHdrEnabled(bool enabled) override;
    void clearVideo() override;

    [[nodiscard]] Painter* painter() override;
    [[nodiscard]] void* videoDevice() const override { return m_device.Get(); }

    // Windows-only accessors, used by the mpv D3D11 backend on this side only.
    [[nodiscard]] IDWriteFactory* dwrite() const { return m_dwrite.Get(); }
    [[nodiscard]] ID3D11Device* device() const { return m_device.Get(); }
    [[nodiscard]] ID3D11DeviceContext* context() const { return m_context.Get(); }
    [[nodiscard]] IDXGIFactory2* factory() const { return m_factory.Get(); }
    [[nodiscard]] ID2D1DeviceContext* d2dContext() const { return m_d2d.Get(); }
    [[nodiscard]] IDCompositionDevice* composition() const { return m_compDevice.Get(); }

private:
    bool createDevice();
    bool createSwapChains(int width, int height);
    bool createVideoSwapChain(DXGI_FORMAT format);
    bool createComposition();
    bool detectHdr() const;

    HWND m_hwnd{};
    int m_width{};
    int m_height{};

    ComPtr<ID3D11Device> m_device;
    ComPtr<ID3D11DeviceContext> m_context;
    ComPtr<IDXGIFactory2> m_factory;
    ComPtr<ID2D1Factory1> m_d2dFactory;
    ComPtr<ID2D1Device> m_d2dDevice;
    ComPtr<ID2D1DeviceContext> m_d2d;
    ComPtr<IDWriteFactory> m_dwrite;

    ComPtr<IDCompositionDevice> m_compDevice;
    ComPtr<IDCompositionTarget> m_compTarget;
    ComPtr<IDCompositionVisual> m_rootVisual;
    ComPtr<IDCompositionVisual> m_videoVisual;
    ComPtr<IDCompositionVisual> m_uiVisual;

    ComPtr<IDXGISwapChain1> m_videoSwap;
    ComPtr<IDXGISwapChain1> m_uiSwap;
    DXGI_FORMAT m_format = DXGI_FORMAT_B8G8R8A8_UNORM;
    DXGI_FORMAT m_videoFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
    bool m_hdrAvailable = false;
    bool m_hdrEnabled = false;

    // Latest video frame uploaded to the GPU. Recreated only when the source
    // resolution changes; otherwise refreshed in place via CopyFromMemory.
    ComPtr<ID2D1Bitmap1> m_videoBitmap;
    int m_videoWidth = 0;
    int m_videoHeight = 0;

    // Zero-copy path: a D2D bitmap wrapping libmpv's D3D11 render target.
    ComPtr<ID2D1Bitmap1> m_gpuBitmap;
    void* m_gpuSource = nullptr;

    std::unique_ptr<gfx::Painter> m_painter;
    ID2D1DeviceContext* m_painterContext = nullptr;

    bool m_ok = false;
};

}  // namespace gfx