#pragma once

#include <windows.h>
#include <d2d1_1.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/Thumbnail.h"

class Renderer;

// Standalone media library window: its own top-level window, composition
// swapchain and cover-wall grid. Clicking a card invokes the selection handler
// and hides the window; playback happens in the main player window.
class LibraryWindow {
public:
    bool init(HWND owner, Renderer& renderer, IDWriteFactory* dwrite);
    void shutdown();

    void show(std::vector<std::wstring> files);
    void hide();
    void toggle(const std::vector<std::wstring>& files);
    [[nodiscard]] bool visible() const;

    // Called once per frame from the main loop.
    void render();

    void setSelectionHandler(std::function<void(int)> handler);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

    bool ensureResources();
    void resize(UINT width, UINT height);
    void draw();
    void updateThumbnails();

    [[nodiscard]] int columns() const;
    [[nodiscard]] int indexAt(float x, float y) const;
    [[nodiscard]] float maxScroll() const;
    void visibleRange(int& first, int& last) const;

    HWND m_hwnd{};
    HWND m_owner{};
    Renderer* m_renderer{};
    IDWriteFactory* m_dwrite{};

    Microsoft::WRL::ComPtr<IDXGISwapChain1> m_swap;
    Microsoft::WRL::ComPtr<IDCompositionTarget> m_target;
    Microsoft::WRL::ComPtr<IDCompositionVisual> m_root;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_fmtHeader;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_fmtBody;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_fmtIcon;

    ThumbnailLoader m_loader;
    std::map<std::wstring, Microsoft::WRL::ComPtr<ID2D1Bitmap1>> m_thumbs;

    std::vector<std::wstring> m_files;
    int m_hover = -1;
    float m_scroll = 0.0f;
    UINT m_width = 0;
    UINT m_height = 0;
    std::function<void(int)> m_onSelect;
};
