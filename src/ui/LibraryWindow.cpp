#include "LibraryWindow.h"

#include "gfx/Renderer.h"

#include <d2d1helper.h>
#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <filesystem>

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kClassName[] = L"ZuraPlayerLibraryWindow";

constexpr float kMargin = 40.0f;
constexpr float kGap = 20.0f;
constexpr float kCardWidth = 240.0f;
constexpr float kThumbHeight = 135.0f;
constexpr float kCardHeight = 181.0f;
constexpr float kContentTop = 72.0f;
constexpr float kContentBottomInset = 24.0f;

D2D1_COLOR_F rgb(unsigned color, float alpha = 1.0f) {
    return D2D1::ColorF(color, alpha);
}

}  // namespace

bool LibraryWindow::init(HWND owner, Renderer& renderer, IDWriteFactory* dwrite) {
    m_owner = owner;
    m_renderer = &renderer;
    m_dwrite = dwrite;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &LibraryWindow::WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    RECT rect{0, 0, 1120, 760};
    AdjustWindowRectEx(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0);

    m_hwnd = CreateWindowExW(0, kClassName, L"媒体库 · ZuraPlayer", WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                             rect.bottom - rect.top, owner, nullptr,
                             GetModuleHandleW(nullptr), this);
    if (!m_hwnd) return false;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(m_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

    m_dwrite->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                               DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 18.0f,
                               L"zh-CN", &m_fmtHeader);
    m_fmtHeader->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    m_dwrite->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                               DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f,
                               L"zh-CN", &m_fmtBody);
    m_fmtBody->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    m_dwrite->CreateTextFormat(L"Segoe MDL2 Assets", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                               DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 20.0f,
                               L"zh-CN", &m_fmtIcon);
    m_fmtIcon->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtIcon->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    RECT client{};
    GetClientRect(m_hwnd, &client);
    m_width = UINT(client.right);
    m_height = UINT(client.bottom);

    return ensureResources();
}

void LibraryWindow::shutdown() {
    m_thumbs.clear();
    m_swap.Reset();
    m_root.Reset();
    m_target.Reset();
    m_fmtHeader.Reset();
    m_fmtBody.Reset();
    m_fmtIcon.Reset();
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

bool LibraryWindow::ensureResources() {
    if (!m_hwnd || !m_renderer) return false;
    if (m_swap) return true;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = m_width ? m_width : 800;
    desc.Height = m_height ? m_height : 600;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

    if (FAILED(m_renderer->factory()->CreateSwapChainForComposition(
            m_renderer->device(), &desc, nullptr, &m_swap))) {
        return false;
    }

    if (FAILED(m_renderer->composition()->CreateTargetForHwnd(m_hwnd, TRUE, &m_target))) {
        return false;
    }
    if (FAILED(m_renderer->composition()->CreateVisual(&m_root))) {
        return false;
    }

    m_root->SetContent(m_swap.Get());
    m_target->SetRoot(m_root.Get());
    m_renderer->composition()->Commit();
    return true;
}

void LibraryWindow::resize(UINT width, UINT height) {
    if (!m_hwnd || width == 0 || height == 0) return;
    if (!ensureResources()) return;
    if (width == m_width && height == m_height) return;

    m_swap->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
    m_width = width;
    m_height = height;
    m_renderer->composition()->Commit();
}

void LibraryWindow::show(std::vector<std::wstring> files) {
    if (!m_hwnd) return;

    m_files = std::move(files);
    m_scroll = 0.0f;
    m_hover = -1;

    RECT client{};
    GetClientRect(m_hwnd, &client);
    resize(UINT(client.right), UINT(client.bottom));

    ShowWindow(m_hwnd, SW_SHOW);
    SetForegroundWindow(m_hwnd);
}

void LibraryWindow::hide() {
    if (m_hwnd) ShowWindow(m_hwnd, SW_HIDE);
}

void LibraryWindow::toggle(const std::vector<std::wstring>& files) {
    if (visible()) {
        hide();
    } else {
        show(files);
    }
}

bool LibraryWindow::visible() const {
    return m_hwnd && IsWindowVisible(m_hwnd);
}

void LibraryWindow::setSelectionHandler(std::function<void(int)> handler) {
    m_onSelect = std::move(handler);
}

int LibraryWindow::columns() const {
    const float dpi = float(GetDpiForWindow(m_hwnd));
    const float widthDip = float(m_width) * 96.0f / dpi;
    return std::max(1, int((widthDip - 2.0f * kMargin + kGap) / (kCardWidth + kGap)));
}

float LibraryWindow::maxScroll() const {
    if (m_files.empty()) return 0.0f;

    const float dpi = float(GetDpiForWindow(m_hwnd));
    const float heightDip = float(m_height) * 96.0f / dpi;
    const float view = (heightDip - kContentBottomInset) - kContentTop;

    const int cols = columns();
    const int rows = (int(m_files.size()) + cols - 1) / cols;
    const float total = float(rows) * (kCardHeight + kGap) - kGap;
    return std::max(0.0f, total - view);
}

void LibraryWindow::visibleRange(int& first, int& last) const {
    first = 0;
    last = -1;
    if (m_files.empty()) return;

    const float dpi = float(GetDpiForWindow(m_hwnd));
    const float heightDip = float(m_height) * 96.0f / dpi;
    const float view = (heightDip - kContentBottomInset) - kContentTop;

    const int cols = columns();
    const int firstRow = std::max(0, int(m_scroll / (kCardHeight + kGap)));
    const int rows = std::max(1, int(view / (kCardHeight + kGap)) + 2);

    first = firstRow * cols;
    if (first >= int(m_files.size())) return;
    last = std::min(int(m_files.size()) - 1, (firstRow + rows) * cols - 1);
}

int LibraryWindow::indexAt(float x, float y) const {
    if (m_files.empty()) return -1;

    const float dpi = float(GetDpiForWindow(m_hwnd));
    const float heightDip = float(m_height) * 96.0f / dpi;
    const float contentBottom = heightDip - kContentBottomInset;

    if (y < kContentTop || y > contentBottom) return -1;

    const int cols = columns();
    const float localX = x - kMargin;
    const float localY = y - kContentTop + m_scroll;
    if (localX < 0.0f || localY < 0.0f) return -1;

    const float columnStride = kCardWidth + kGap;
    const float rowStride = kCardHeight + kGap;

    const int col = int(localX / columnStride);
    const int row = int(localY / rowStride);
    if (col < 0 || col >= cols) return -1;

    const float cellX = localX - float(col) * columnStride;
    const float cellY = localY - float(row) * rowStride;
    if (cellX > kCardWidth || cellY > kCardHeight) return -1;

    const int index = row * cols + col;
    return index < int(m_files.size()) ? index : -1;
}

void LibraryWindow::updateThumbnails() {
    if (m_files.empty()) return;

    int first = 0;
    int last = -1;
    visibleRange(first, last);

    for (int i = first; i <= last && i < int(m_files.size()); ++i) {
        m_loader.request(m_files[size_t(i)], 320, 180);
    }

    auto* d2d = m_renderer->d2dContext();
    int taken = 0;
    for (int i = first; i <= last && i < int(m_files.size()) && taken < 4; ++i) {
        Thumbnail thumbnail;
        if (!m_loader.take(m_files[size_t(i)], thumbnail) || thumbnail.width <= 0) continue;

        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));

        ComPtr<ID2D1Bitmap1> bitmap;
        if (SUCCEEDED(d2d->CreateBitmap(D2D1::SizeU(UINT32(thumbnail.width),
                                                    UINT32(thumbnail.height)),
                                        thumbnail.bgra.data(), UINT32(thumbnail.width * 4),
                                        props, &bitmap))) {
            m_thumbs[m_files[size_t(i)]] = bitmap;
        }
        ++taken;
    }
}

void LibraryWindow::draw() {
    if (!m_swap || m_width == 0 || m_height == 0) return;

    ComPtr<IDXGISurface> surface;
    if (FAILED(m_swap->GetBuffer(0, IID_PPV_ARGS(&surface)))) return;

    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));

    auto* d2d = m_renderer->d2dContext();
    ComPtr<ID2D1Bitmap1> target;
    if (FAILED(d2d->CreateBitmapFromDxgiSurface(surface.Get(), &props, &target))) return;

    const float dpi = float(GetDpiForWindow(m_hwnd));
    const float widthDip = float(m_width) * 96.0f / dpi;
    const float heightDip = float(m_height) * 96.0f / dpi;
    const float contentBottom = heightDip - kContentBottomInset;

    d2d->SetTarget(target.Get());
    d2d->SetDpi(dpi, dpi);
    d2d->BeginDraw();
    d2d->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    d2d->Clear(D2D1::ColorF(0x0B0D12));

    ComPtr<ID2D1SolidColorBrush> headerBrush;
    d2d->CreateSolidColorBrush(rgb(0xF2F3F7, 0.95f), &headerBrush);
    const std::wstring header =
        L"媒体库     ·     " + std::to_wstring(m_files.size()) + L" 个视频";
    d2d->DrawTextW(header.c_str(), (UINT32)header.size(), m_fmtHeader.Get(),
                   D2D1::RectF(kMargin, 16.0f, widthDip - kMargin, 60.0f),
                   headerBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                   DWRITE_MEASURING_MODE_NATURAL);

    d2d->PushAxisAlignedClip(
        D2D1::RectF(0.0f, kContentTop, widthDip, contentBottom),
        D2D1_ANTIALIAS_MODE_ALIASED);

    const int cols = columns();
    const float columnStride = kCardWidth + kGap;
    const float rowStride = kCardHeight + kGap;

    for (int i = 0; i < int(m_files.size()); ++i) {
        const int row = i / cols;
        const int col = i % cols;
        const float x = kMargin + float(col) * columnStride;
        const float y = kContentTop + float(row) * rowStride - m_scroll;
        if (y + kCardHeight < kContentTop || y > contentBottom) continue;

        const D2D1_RECT_F card =
            D2D1::RectF(x, y, x + kCardWidth, y + kCardHeight);
        const D2D1_RECT_F thumb =
            D2D1::RectF(x, y, x + kCardWidth, y + kThumbHeight);

        ComPtr<ID2D1SolidColorBrush> cardBrush;
        d2d->CreateSolidColorBrush(rgb(0xFFFFFF, i == m_hover ? 0.09f : 0.05f),
                                   &cardBrush);
        d2d->FillRoundedRectangle(D2D1::RoundedRect(card, 10.0f, 10.0f), cardBrush.Get());

        const auto found = m_thumbs.find(m_files[size_t(i)]);
        if (found != m_thumbs.end() && found->second) {
            ID2D1Bitmap* bitmap = found->second.Get();
            const D2D1_SIZE_F size = bitmap->GetSize();
            if (size.width > 0.0f && size.height > 0.0f) {
                const float scale = std::min(kCardWidth / size.width,
                                             kThumbHeight / size.height);
                const float width = size.width * scale;
                const float height = size.height * scale;
                const D2D1_RECT_F destination = D2D1::RectF(
                    x + (kCardWidth - width) * 0.5f, y + (kThumbHeight - height) * 0.5f,
                    x + (kCardWidth + width) * 0.5f, y + (kThumbHeight + height) * 0.5f);
                d2d->DrawBitmap(bitmap, destination, 1.0f,
                                D2D1_INTERPOLATION_MODE_LINEAR, nullptr, nullptr);
            }
        } else {
            D2D1_GRADIENT_STOP stops[2] = {
                {0.0f, rgb(0x1C2030)},
                {1.0f, rgb(0x11131B)},
            };
            ComPtr<ID2D1GradientStopCollection> collection;
            d2d->CreateGradientStopCollection(stops, 2, &collection);
            ComPtr<ID2D1LinearGradientBrush> placeholder;
            d2d->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(thumb.left, thumb.top),
                                                    D2D1::Point2F(thumb.right, thumb.bottom)),
                collection.Get(), &placeholder);
            d2d->FillRectangle(thumb, placeholder.Get());

            ComPtr<ID2D1SolidColorBrush> glyph;
            d2d->CreateSolidColorBrush(rgb(0xF2F3F7, 0.18f), &glyph);
            d2d->DrawTextW(L"\uE768", 1, m_fmtIcon.Get(), thumb, glyph.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
        }

        const std::wstring display =
            std::filesystem::path(m_files[size_t(i)]).filename().wstring();
        ComPtr<ID2D1SolidColorBrush> text;
        d2d->CreateSolidColorBrush(rgb(0xF2F3F7, 0.82f), &text);
        d2d->DrawTextW(display.c_str(), (UINT32)display.size(), m_fmtBody.Get(),
                       D2D1::RectF(x + 12.0f, thumb.bottom + 4.0f,
                                   x + kCardWidth - 12.0f, y + kCardHeight - 6.0f),
                       text.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                       DWRITE_MEASURING_MODE_NATURAL);

        if (i == m_hover) {
            ComPtr<ID2D1SolidColorBrush> border;
            d2d->CreateSolidColorBrush(rgb(0x9A8CFF, 0.85f), &border);
            d2d->DrawRoundedRectangle(D2D1::RoundedRect(card, 10.0f, 10.0f),
                                      border.Get(), 1.5f);
        }
    }

    d2d->PopAxisAlignedClip();
    d2d->EndDraw();
    d2d->SetTarget(nullptr);

    m_swap->Present(0, 0);
    m_renderer->composition()->Commit();
}

void LibraryWindow::render() {
    if (!visible()) return;
    updateThumbnails();
    draw();
}

LRESULT CALLBACK LibraryWindow::WndProc(HWND hwnd, UINT message, WPARAM wParam,
                                        LPARAM lParam) {
    auto* self = reinterpret_cast<LibraryWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<LibraryWindow*>(create->lpCreateParams);
        self->m_hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self) return self->handle(message, wParam, lParam);
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT LibraryWindow::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_SIZE:
            resize(LOWORD(lParam), HIWORD(lParam));
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(m_hwnd, &paint);
            EndPaint(m_hwnd, &paint);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_MOUSEMOVE: {
            const float dpi = float(GetDpiForWindow(m_hwnd));
            m_hover = indexAt(float(GET_X_LPARAM(lParam)) * 96.0f / dpi,
                              float(GET_Y_LPARAM(lParam)) * 96.0f / dpi);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            const float dpi = float(GetDpiForWindow(m_hwnd));
            const int index = indexAt(float(GET_X_LPARAM(lParam)) * 96.0f / dpi,
                                      float(GET_Y_LPARAM(lParam)) * 96.0f / dpi);
            if (index >= 0 && m_onSelect) {
                m_onSelect(index);
                hide();
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            m_scroll -= float(GET_WHEEL_DELTA_WPARAM(wParam)) / float(WHEEL_DELTA) * 96.0f;
            m_scroll = std::clamp(m_scroll, 0.0f, maxScroll());
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) hide();
            return 0;

        case WM_CLOSE:
            hide();
            return 0;

        case WM_DPICHANGED: {
            auto* suggested = reinterpret_cast<RECT*>(lParam);
            SetWindowPos(m_hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }

        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize.x = 640;
            info->ptMinTrackSize.y = 480;
            return 0;
        }

        default:
            break;
    }
    return DefWindowProcW(m_hwnd, message, wParam, lParam);
}
