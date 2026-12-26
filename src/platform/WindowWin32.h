#pragma once

#include "platform/Window.h"

#include <windows.h>

#include <string>
#include <vector>

// Win32 implementation of IWindow: a frameless popup window whose non-client
// behaviour (resize border, cursor, min/max constraints) is answered by the app.
namespace platform {

class WindowWin32 final : public IWindow {
public:
    ~WindowWin32() override;

    bool create(const WindowDesc& desc, WindowEvents& events) override;
    void destroy() override;
    void show() override;
    void raise() override;
    bool pumpEvents() override;
    void requestQuit() override;
    void waitForVBlank() override;
    void* nativeHandle() const override;
    bool beginDrag(const std::vector<std::wstring>& paths) override;

    void clientSize(int& width, int& height) const override;
    RectI windowRect() const override;
    void moveTo(int x, int y) override;
    void setRect(const RectI& rect) override;
    float dpi() const override;
    void setMinSize(int width, int height) override;
    int dragThreshold() const override;

    std::vector<MonitorInfo> monitors() const override;
    int monitorIndexForWindow() const override;

    bool setAlwaysOnTop(bool enabled) override;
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
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

    RECT workAreaOfWindow() const;

    HWND m_hwnd = nullptr;
    HINSTANCE m_instance = nullptr;
    WindowEvents* m_events = nullptr;

    float m_dpi = 96.0f;
    int m_minWidth = 0;
    int m_minHeight = 0;

    bool m_fullscreen = false;
    bool m_alwaysOnTop = false;
    RECT m_savedRect{};
    LONG_PTR m_savedStyle = 0;
};

}  // namespace platform