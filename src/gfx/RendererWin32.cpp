#include "gfx/RendererWin32.h"

#include "gfx/PainterD2D.h"

#include <d2d1helper.h>
#include <dxgi1_3.h>
#include <dxgi1_6.h>

#include <algorithm>

namespace gfx {

bool RendererWin32::init(void* nativeWindow, void* toolkitWindow, int width, int height,
                         float dpi) {
    (void)toolkitWindow;
    (void)dpi;
    m_hwnd = static_cast<HWND>(nativeWindow);
    m_width = width > 0 ? width : 1;
    m_height = height > 0 ? height : 1;

    if (!createDevice()) return false;
    if (!createSwapChains(m_width, m_height)) return false;
    if (!createComposition()) return false;

    m_ok = true;
    return true;
}

bool RendererWin32::createDevice() {
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                   levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
                                   &m_device, nullptr, &m_context);

    if (FAILED(hr)) {
        // The debug layer is not installed, or 11_1 is unavailable. Retry with
        // the lowest common denominator so the app still starts.
        D3D_FEATURE_LEVEL fallback[] = {D3D_FEATURE_LEVEL_11_0};
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                               D3D11_CREATE_DEVICE_BGRA_SUPPORT, fallback,
                               ARRAYSIZE(fallback), D3D11_SDK_VERSION,
                               &m_device, nullptr, &m_context);
    }
    if (FAILED(hr)) return false;

    hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&m_factory));
    if (FAILED(hr)) return false;

    m_hdrAvailable = detectHdr();

    D2D1_FACTORY_OPTIONS options{};
#ifdef _DEBUG
    options.debugLevel = D2D1_DEBUG_LEVEL_INFORMATION;
#endif
    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
                           &options, reinterpret_cast<void**>(m_d2dFactory.GetAddressOf()));
    if (FAILED(hr)) return false;

    ComPtr<IDXGIDevice> dxgiDevice;
    hr = m_device.As(&dxgiDevice);
    if (FAILED(hr)) return false;

    hr = m_d2dFactory->CreateDevice(dxgiDevice.Get(), &m_d2dDevice);
    if (FAILED(hr)) return false;

    hr = m_d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_d2d);
    if (FAILED(hr)) return false;

    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                             reinterpret_cast<IUnknown**>(m_dwrite.GetAddressOf()));
    if (FAILED(hr)) return false;

    return true;
}

bool RendererWin32::createSwapChains(int width, int height) {
    m_width = width;
    m_height = height;

    if (!createVideoSwapChain(m_videoFormat)) return false;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = UINT(width);
    desc.Height = UINT(height);
    desc.Format = m_format;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    desc.Flags = 0;

    if (FAILED(m_factory->CreateSwapChainForComposition(m_device.Get(), &desc, nullptr,
                                                        &m_uiSwap))) {
        return false;
    }

    return true;
}

bool RendererWin32::createVideoSwapChain(DXGI_FORMAT format) {
    m_videoSwap.Reset();

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = m_width;
    desc.Height = m_height;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Flags = 0;

    if (FAILED(m_factory->CreateSwapChainForComposition(m_device.Get(), &desc, nullptr,
                                                        &m_videoSwap))) {
        return false;
    }

    if (m_videoVisual) {
        m_videoVisual->SetContent(m_videoSwap.Get());
    }

    m_videoFormat = format;

    if (format == DXGI_FORMAT_R10G10B10A2_UNORM) {
        ComPtr<IDXGISwapChain3> swapChain3;
        if (SUCCEEDED(m_videoSwap.As(&swapChain3))) {
            swapChain3->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
        }
    }

    return true;
}

bool RendererWin32::setHdrEnabled(bool enabled) {
    if (!m_ok || !m_hdrAvailable) return false;

    const DXGI_FORMAT format =
        enabled ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
    if (format == m_videoFormat) {
        m_hdrEnabled = enabled;
        return true;
    }

    m_gpuBitmap.Reset();
    m_gpuSource = nullptr;
    m_videoBitmap.Reset();
    m_videoWidth = 0;
    m_videoHeight = 0;

    const DXGI_FORMAT previous = m_videoFormat;
    if (!createVideoSwapChain(format)) {
        createVideoSwapChain(previous);
        m_hdrEnabled = false;
        return false;
    }

    m_hdrEnabled = enabled;
    m_compDevice->Commit();
    return true;
}

void RendererWin32::clearVideo() {
    m_gpuBitmap.Reset();
    m_gpuSource = nullptr;
    m_videoBitmap.Reset();
    m_videoWidth = 0;
    m_videoHeight = 0;
}

bool RendererWin32::detectHdr() const {
    if (!m_factory) return false;

    for (UINT adapterIndex = 0;; ++adapterIndex) {
        ComPtr<IDXGIAdapter1> adapter;
        if (m_factory->EnumAdapters1(adapterIndex, &adapter) == DXGI_ERROR_NOT_FOUND) break;

        for (UINT outputIndex = 0;; ++outputIndex) {
            ComPtr<IDXGIOutput> output;
            if (adapter->EnumOutputs(outputIndex, &output) == DXGI_ERROR_NOT_FOUND) break;

            ComPtr<IDXGIOutput6> output6;
            if (SUCCEEDED(output.As(&output6))) {
                DXGI_OUTPUT_DESC1 desc{};
                if (SUCCEEDED(output6->GetDesc1(&desc)) &&
                    desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) {
                    return true;
                }
            }
        }
    }
    return false;
}

bool RendererWin32::createComposition() {
    ComPtr<IDXGIDevice> dxgiDevice;
    if (FAILED(m_device.As(&dxgiDevice))) return false;

    HRESULT hr = DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&m_compDevice));
    if (FAILED(hr)) return false;

    hr = m_compDevice->CreateTargetForHwnd(m_hwnd, TRUE, &m_compTarget);
    if (FAILED(hr)) return false;

    if (FAILED(m_compDevice->CreateVisual(&m_rootVisual))) return false;
    if (FAILED(m_compDevice->CreateVisual(&m_videoVisual))) return false;
    if (FAILED(m_compDevice->CreateVisual(&m_uiVisual))) return false;

    m_videoVisual->SetContent(m_videoSwap.Get());
    m_uiVisual->SetContent(m_uiSwap.Get());

    // Later visuals render on top: video underneath, UI on top.
    m_rootVisual->AddVisual(m_videoVisual.Get(), FALSE, nullptr);
    m_rootVisual->AddVisual(m_uiVisual.Get(), FALSE, nullptr);

    hr = m_compTarget->SetRoot(m_rootVisual.Get());
    if (FAILED(hr)) return false;

    return SUCCEEDED(m_compDevice->Commit());
}

void RendererWin32::resize(int width, int height) {
    if (!m_ok || width == 0 || height == 0) return;
    if (width == m_width && height == m_height) return;

    m_videoSwap->ResizeBuffers(0, UINT(width), UINT(height), DXGI_FORMAT_UNKNOWN, 0);
    m_uiSwap->ResizeBuffers(0, UINT(width), UINT(height), DXGI_FORMAT_UNKNOWN, 0);

    m_width = width;
    m_height = height;
    m_compDevice->Commit();
}

void RendererWin32::render(const UiState& state, const VideoFrame& video, float dpi, Ui& ui) {
    if (!m_ok || m_width == 0 || m_height == 0) return;

    const float widthDip = float(m_width) * 96.0f / dpi;
    const float heightDip = float(m_height) * 96.0f / dpi;
    const float viewWidth = std::max(1.0f, widthDip - state.dockWidth);
    const D2D1_RECT_F bounds = D2D1::RectF(0.0f, 0.0f, widthDip, heightDip);

    if (video.fresh && video.texture) {
        // Zero copy: wrap libmpv's render target directly. The texture is
        // written by mpv on the same device, so no upload is needed.
        if (m_gpuSource != video.texture) {
            m_gpuBitmap.Reset();

            ComPtr<IDXGISurface> surface;
            auto* unknown = static_cast<IUnknown*>(video.texture);
            if (unknown && SUCCEEDED(unknown->QueryInterface(IID_PPV_ARGS(&surface)))) {
                const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
                    D2D1_BITMAP_OPTIONS_NONE,
                    D2D1::PixelFormat(m_videoFormat, D2D1_ALPHA_MODE_IGNORE));
                m_d2d->CreateBitmapFromDxgiSurface(surface.Get(), &props, &m_gpuBitmap);
            }
            m_gpuSource = video.texture;
        }

        m_videoBitmap.Reset();
        m_videoWidth = video.width;
        m_videoHeight = video.height;
    } else if (video.fresh && video.pixels && video.width > 0 && video.height > 0) {
        m_gpuBitmap.Reset();
        m_gpuSource = nullptr;

        if (!m_videoBitmap || m_videoWidth != video.width || m_videoHeight != video.height) {
            m_videoBitmap.Reset();
            const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
                D2D1_BITMAP_OPTIONS_NONE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
            if (SUCCEEDED(m_d2d->CreateBitmap(D2D1::SizeU(UINT32(video.width), UINT32(video.height)),
                                              video.pixels, UINT32(video.stride), props,
                                              &m_videoBitmap))) {
                m_videoWidth = video.width;
                m_videoHeight = video.height;
            }
        } else if (m_videoBitmap) {
            m_videoBitmap->CopyFromMemory(nullptr, video.pixels, UINT32(video.stride));
        }
    }

    auto drawLayer = [&](IDXGISwapChain1* swapChain, DXGI_FORMAT format,
                         D2D1_ALPHA_MODE alpha, bool clearTransparent, auto&& draw) {
        ComPtr<IDXGISurface> surface;
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&surface)))) return;

        // Flip-model composition buffers are render-only: D2D requires
        // CANNOT_DRAW in addition to TARGET, otherwise the debug layer rejects
        // the bitmap with "options must be a subset of the DXGI surface flags".
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(format, alpha));

        ComPtr<ID2D1Bitmap1> target;
        if (FAILED(m_d2d->CreateBitmapFromDxgiSurface(surface.Get(), &props, &target))) return;

        m_d2d->SetTarget(target.Get());
        m_d2d->SetDpi(dpi, dpi);

        m_d2d->BeginDraw();
        if (clearTransparent) {
            m_d2d->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
        }
        draw();
        m_d2d->EndDraw();

        m_d2d->SetTarget(nullptr);
    };

    m_d2d->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    drawLayer(m_videoSwap.Get(), m_videoFormat, D2D1_ALPHA_MODE_IGNORE, false, [&] {
        ID2D1Bitmap* source = m_gpuBitmap ? m_gpuBitmap.Get() : m_videoBitmap.Get();
        if (source) {
            m_d2d->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f));

            const float vw = float(m_videoWidth);
            const float vh = float(m_videoHeight);
            const float scale = std::min(viewWidth / vw, heightDip / vh);
            const float dw = vw * scale;
            const float dh = vh * scale;
            const D2D1_RECT_F dest = D2D1::RectF((viewWidth - dw) * 0.5f,
                                                 (heightDip - dh) * 0.5f,
                                                 (viewWidth + dw) * 0.5f,
                                                 (heightDip + dh) * 0.5f);

            m_d2d->DrawBitmap(source, dest, 1.0f, D2D1_INTERPOLATION_MODE_LINEAR, nullptr,
                              nullptr);
        } else {
            ui.drawBackdrop(*painter(), state, gfx::Rect{0.0f, 0.0f, widthDip, heightDip});
        }
    });

    m_d2d->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    drawLayer(m_uiSwap.Get(), m_format, D2D1_ALPHA_MODE_PREMULTIPLIED, true, [&] {
        ui.draw(*painter(), state, gfx::Rect{0.0f, 0.0f, widthDip, heightDip});
    });

    m_videoSwap->Present(0, 0);
    m_uiSwap->Present(0, 0);
    m_compDevice->Commit();
}

// The UI draws through gfx::Painter; on Windows that is the Direct2D backend.
// Rebuilt only if the device context underneath changes.
gfx::Painter* RendererWin32::painter() {
    if (!m_d2d || !m_dwrite) return nullptr;
    if (!m_painter || m_painterContext != m_d2d.Get()) {
        m_painter = gfx::createPainterD2D(m_d2d.Get(), m_dwrite.Get());
        m_painterContext = m_d2d.Get();
    }
    return m_painter.get();
}

void RendererWin32::shutdown() {
    m_ok = false;
    m_painter.reset();
    m_painterContext = nullptr;
    m_gpuBitmap.Reset();
    m_gpuSource = nullptr;
    m_videoBitmap.Reset();
    m_videoSwap.Reset();
    m_uiSwap.Reset();
    m_uiVisual.Reset();
    m_videoVisual.Reset();
    m_rootVisual.Reset();
    m_compTarget.Reset();
    m_compDevice.Reset();
    m_dwrite.Reset();
    m_d2d.Reset();
    m_d2dDevice.Reset();
    m_d2dFactory.Reset();
    m_factory.Reset();
    m_context.Reset();
    m_device.Reset();
}

std::unique_ptr<Renderer> createRenderer() {
    return std::make_unique<RendererWin32>();
}

}  // namespace gfx
