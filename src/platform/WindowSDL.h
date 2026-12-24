#pragma once

#include "platform/Window.h"

#include <SDL3/SDL.h>

#include <string>
#include <vector>

// SDL3 implementation of IWindow, used on Linux (and as an alternative backend
// on Windows). The window is borderless; SDL's hit test callback carries the
// app's resize-border answer, so dragging/resizing goes through the native
// window manager on every platform.
namespace platform {

class WindowSdl final : public IWindow {
public:
    ~WindowSdl() override;

    bool create(const WindowDesc& desc, WindowEvents& events) override;
    void destroy() override;
    void show() override;
    void raise() override;
    bool pumpEvents() override;
    void requestQuit() override;
    void waitForVBlank() override;
    void* nativeHandle() const override;
    bool beginWindowMove() override;
    bool beginDrag(const std::vector<std::wstring>& paths) override;
    void* toolkitHandle() const override;

    void clientSize(int& width, int& height) const override;
    RectI windowRect() const override;
    void moveTo(int x, int y) override;
    void setRect(const RectI& rect) override;
    float dpi() const override;
    void setMinSize(int width, int height) override;
    int dragThreshold() const override;

    std::vector<MonitorInfo> monitors() const override;
    int monitorIndexForWindow() const override;

    void setAlwaysOnTop(bool enabled) override;
    bool isMaximized() const override;
    bool isMinimized() const override;
    void toggleMaximize() override;
    void restore() override;
    void minimize() override;
    void enterFullscreen() override;
    void leaveFullscreen() override;

    void setTitle(const std::wstring& title) override;
    void setDarkTitleBar(bool enabled) override;

    void setCapture(bool enabled) override;
    void cursorScreenPos(int& x, int& y) const override;
    void screenToClient(int& x, int& y) const override;
    void clientToScreen(int& x, int& y) const override;
    bool modifierDown(Modifier modifier) const override;

private:
    static SDL_HitTestResult SDLCALL hitTestCallback(SDL_Window* window,
                                                    const SDL_Point* area,
                                                    void* data);
    void handleEvent(const SDL_Event& event);
    void applyCursor(Cursor cursor);
    void updateDpi(bool notify);

    // Points (SDL's logical units) <-> client physical pixels.
    float pixelRatio() const;
    int toPixels(int points) const;
    int toPoints(int pixels) const;

    SDL_Window* m_window = nullptr;
    WindowEvents* m_events = nullptr;

    float m_dpi = 96.0f;
    int m_minWidth = 0;   // DIP
    int m_minHeight = 0;

    bool m_fullscreen = false;
    bool m_quit = false;
    bool m_maximized = false;
    RectI m_savedRect{};

    SDL_Cursor* m_arrow = nullptr;
    SDL_Cursor* m_resizeWE = nullptr;
    SDL_Cursor* m_resizeNS = nullptr;
    SDL_Cursor* m_hand = nullptr;
    Cursor m_currentCursor = Cursor::Arrow;

    // Files arrive one SDL_EVENT_DROP_FILE at a time, then DROP_COMPLETE.
    std::vector<std::wstring> m_pendingDrop;
    int m_dropX = 0;
    int m_dropY = 0;
    // True when our Wayland data device handles incoming drops (SDL's own
    // Wayland data device is shadowed by it in Mutter).
    bool m_waylandDnd = false;

    double m_frameInterval = 1.0 / 60.0;
    double m_nextFrame = 0.0;
};

}  // namespace platform