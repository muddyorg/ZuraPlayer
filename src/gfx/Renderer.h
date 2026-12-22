#pragma once

#include <windows.h>
#include <d2d1_1.h>
#include <dcomp.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <memory>

#include "core/VideoFrame.h"
#include "gfx/Painter.h"
#include "ui/Ui.h"

using Microsoft::WRL::ComPtr;

// Owns the whole GPU stack:
//   D3D11 device -> two composition swap chains -> DirectComposition visuals.
//
// Visual[0] = video layer (opaque). Visual[1] = UI layer (premultiplied alpha).
// The compositor merges them at display refresh, so the UI can animate at its
// own cadence without ever waiting on the video layer.
class Renderer {
public:
    	// nativeWindow is the platform window handle (HWND on Windows). It is
    // void* so this shell stays behind the platform boundary.
    bool init(void* nativeWindow, UINT width, UINT height, float dpi);
    void resize(UINT width, UINT height);
    void render(const UiState& state, const VideoFrame& video, float dpi, Ui& ui);
    void shutdown();

    [[nodiscard]] bool ok() const { return m_ok; }
    [[nodiscard]] bool hdrAvailable() const { return m_hdrAvailable; }
    [[nodiscard]] bool hdrEnabled() const { return m_hdrEnabled; }
    bool setHdrEnabled(bool enabled);
    void clearVideo();

    [[nodiscard]] IDWriteFactory* dwrite() const { return m_dwrite.Get(); }
    [[nodiscard]] ID3D11Device* device() const { return m_device.Get(); }
    [[nodiscard]] ID3D11DeviceContext* context() const { return m_context.Get(); }
    [[nodiscard]] IDXGIFactory2* factory() const { return m_factory.Get(); }
    [[nodiscard]] ID2D1DeviceContext* d2dContext() const { return m_d2d.Get(); }
    [[nodiscard]] IDCompositionDevice* composition() const { return m_compDevice.Get(); }

    // Platform-neutral drawing surface handed to the UI. Created on first use
    // and rebuilt if the underlying D2D context is ever recreated.
    gfx::Painter* painter();

private:
    bool createDevice();
    bool createSwapChains(UINT width, UINT height);
    bool createVideoSwapChain(DXGI_FORMAT format);
    bool createComposition();
    bool detectHdr() const;

    HWND m_hwnd{};
    UINT m_width{};
    UINT m_height{};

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
