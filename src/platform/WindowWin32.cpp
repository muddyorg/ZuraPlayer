#include "platform/WindowWin32.h"

#include <shellapi.h>
#include <dwmapi.h>

#include <algorithm>
#include <cstdlib>

#include "core/DragSource.h"
#include "platform/Pal.h"

namespace platform {
namespace {

constexpr wchar_t kWindowClass[] = L"ZuraPlayerWindow";

int lowordSigned(LPARAM value) {
    return static_cast<int>(static_cast<short>(LOWORD(value)));
}

int hiwordSigned(LPARAM value) {
    return static_cast<int>(static_cast<short>(HIWORD(value)));
}

BOOL CALLBACK collectMonitorProc(HMONITOR handle, HDC, LPRECT, LPARAM data) {
    auto* out = reinterpret_cast<std::vector<MonitorInfo>*>(data);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(handle, &info)) return TRUE;

    MonitorInfo entry;
    entry.index = static_cast<int>(out->size());
    entry.bounds = RectI{info.rcMonitor.left, info.rcMonitor.top,
                         info.rcMonitor.right - info.rcMonitor.left,
                         info.rcMonitor.bottom - info.rcMonitor.top};
    entry.work = RectI{info.rcWork.left, info.rcWork.top,
                       info.rcWork.right - info.rcWork.left,
                       info.rcWork.bottom - info.rcWork.top};
    entry.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;

    // "显示 2" in the menus must match the numbering of the OS display
    // settings, so the number comes from \\.\DISPLAYn, not from the
    // EnumDisplayMonitors callback order.
    const wchar_t* device = info.szDevice;
    int digitStart = -1;
    for (int k = 0; device[k] != L'\0'; ++k) {
        if (device[k] >= L'0' && device[k] <= L'9') digitStart = k;
    }
    entry.systemNo = digitStart >= 0 ? _wtoi(device + digitStart) : entry.index + 1;

    out->push_back(entry);
    return TRUE;
}

Key keyFromVirtualCode(WPARAM code) {
    switch (code) {
        case VK_SPACE: return Key::Space;
        case VK_RETURN: return Key::Return;
        case VK_ESCAPE: return Key::Escape;
        case VK_BACK: return Key::Backspace;
        case VK_DELETE: return Key::Delete;
        case VK_LEFT: return Key::Left;
        case VK_RIGHT: return Key::Right;
        case VK_UP: return Key::Up;
        case VK_DOWN: return Key::Down;
        case VK_HOME: return Key::Home;
        case VK_END: return Key::End;
        case VK_PRIOR: return Key::PageUp;
        case VK_NEXT: return Key::PageDown;
        case VK_OEM_4: return Key::BracketLeft;
        case VK_OEM_6: return Key::BracketRight;
        case VK_OEM_5: return Key::Backslash;
        case VK_OEM_COMMA: return Key::Comma;
        case VK_OEM_PERIOD: return Key::Period;
        case VK_F1: return Key::F1;
        case VK_F2: return Key::F2;
        case VK_F3: return Key::F3;
        case VK_F4: return Key::F4;
        case VK_F5: return Key::F5;
        case VK_F6: return Key::F6;
        case VK_F7: return Key::F7;
        case VK_F8: return Key::F8;
        case VK_F9: return Key::F9;
        case VK_F10: return Key::F10;
        case VK_F11: return Key::F11;
        case VK_F12: return Key::F12;
        default: break;
    }
    // Letters and digits use their ASCII value as virtual code.
    if (code >= '0' && code <= '9') {
        return static_cast<Key>(static_cast<int>(Key::Digit0) + int(code - '0'));
    }
    if (code >= 'A' && code <= 'Z') {
        return static_cast<Key>(static_cast<int>(Key::A) + int(code - 'A'));
    }
    return Key::Unknown;
}

}  // namespace

WindowWin32::~WindowWin32() {
    if (m_hwnd) destroy();
}

bool WindowWin32::create(const WindowDesc& desc, WindowEvents& events) {
    m_events = &events;
    m_instance = GetModuleHandleW(nullptr);

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        // CS_DBLCLKS is required for WM_LBUTTONDBLCLK: title-bar
        // maximize/restore and playlist "double-click to play" depend on it.
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = &WindowWin32::wndProc;
        wc.hInstance = m_instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        // 101 comes from assets/zuraplayer.rc.
        wc.hIcon = static_cast<HICON>(LoadImageW(
            m_instance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
            GetSystemMetrics(SM_CYICON), LR_SHARED));
        wc.hIconSm = static_cast<HICON>(LoadImageW(
            m_instance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
            GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kWindowClass;
        if (!RegisterClassExW(&wc)) return false;
        classRegistered = true;
    }

    // The window is frameless (WM_NCCALCSIZE removes the non-client area), but
    // WS_THICKFRAME/WS_MAXIMIZEBOX are kept because they give real resize and
    // snap behaviour handled by DefWindowProc.
    RECT rect{0, 0, desc.width, desc.height};
    const DWORD style =
        WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
    AdjustWindowRectExForDpi(&rect, style, FALSE, WS_EX_APPWINDOW, 96);

    m_minWidth = desc.minWidth;
    m_minHeight = desc.minHeight;

    m_hwnd = CreateWindowExW(WS_EX_APPWINDOW, kWindowClass, desc.title.c_str(), style,
                             CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                             rect.bottom - rect.top, nullptr, nullptr, m_instance, this);
    if (!m_hwnd) return false;

    HICON icon = static_cast<HICON>(LoadImageW(
        m_instance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
        GetSystemMetrics(SM_CYICON), LR_SHARED));
    if (icon) {
        SendMessageW(m_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
    }

    HICON smallIcon = static_cast<HICON>(LoadImageW(
        m_instance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
        GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    if (smallIcon) {
        SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon));
    }

    // Center inside the work area of the monitor the window landed on.
    RECT current{};
    GetWindowRect(m_hwnd, &current);
    const int width = current.right - current.left;
    const int height = current.bottom - current.top;
    const RECT work = workAreaOfWindow();
    SetWindowPos(m_hwnd, nullptr,
                 work.left + (work.right - work.left - width) / 2,
                 work.top + (work.bottom - work.top - height) / 2, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    m_dpi = float(GetDpiForWindow(m_hwnd));

    if (desc.darkTitleBar) setDarkTitleBar(true);
    if (desc.acceptFileDrop) DragAcceptFiles(m_hwnd, TRUE);
    return true;
}

void WindowWin32::destroy() {
    if (!m_hwnd) return;
    HWND hwnd = m_hwnd;
    m_hwnd = nullptr;
    DestroyWindow(hwnd);
}

void WindowWin32::show() {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, SW_SHOWNORMAL);
    UpdateWindow(m_hwnd);
}

void WindowWin32::raise() {
    if (!m_hwnd) return;
    if (IsIconic(m_hwnd)) {
        ShowWindow(m_hwnd, SW_RESTORE);
    } else {
        ShowWindow(m_hwnd, SW_SHOW);
    }
    SetForegroundWindow(m_hwnd);
}

bool WindowWin32::pumpEvents() {
    if (!m_hwnd) return false;
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) return false;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return m_hwnd != nullptr;
}

void WindowWin32::requestQuit() {
    if (m_hwnd) PostMessageW(m_hwnd, WM_CLOSE, 0, 0);
    PostQuitMessage(0);
}

void WindowWin32::waitForVBlank() {
    // Pace the loop to the compositor's vertical blank: smooth without a
    // busy-wait and without blocking for longer than a single frame.
    DwmFlush();
}

void* WindowWin32::nativeHandle() const { return m_hwnd; }

bool WindowWin32::beginDrag(const std::vector<std::wstring>& paths) {
    return startFileDrag(m_hwnd, paths);
}

void WindowWin32::clientSize(int& width, int& height) const {
    RECT client{};
    if (m_hwnd) GetClientRect(m_hwnd, &client);
    width = client.right - client.left;
    height = client.bottom - client.top;
}

RectI WindowWin32::windowRect() const {
    RECT rect{};
    if (m_hwnd) GetWindowRect(m_hwnd, &rect);
    return RectI{rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top};
}

void WindowWin32::moveTo(int x, int y) {
    if (!m_hwnd) return;
    SetWindowPos(m_hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void WindowWin32::setRect(const RectI& rect) {
    if (!m_hwnd) return;
    SetWindowPos(m_hwnd, nullptr, rect.x, rect.y, rect.width, rect.height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

float WindowWin32::dpi() const { return m_dpi; }

void WindowWin32::setMinSize(int width, int height) {
    m_minWidth = width;
    m_minHeight = height;
}

int WindowWin32::dragThreshold() const {
    return std::max(4, int(std::max(GetSystemMetrics(SM_CXDRAG),
                                    GetSystemMetrics(SM_CYDRAG))));
}

std::vector<MonitorInfo> WindowWin32::monitors() const {
    std::vector<MonitorInfo> out;
    EnumDisplayMonitors(nullptr, nullptr, collectMonitorProc,
                        reinterpret_cast<LPARAM>(&out));
    return out;
}

int WindowWin32::monitorIndexForWindow() const {
    if (!m_hwnd) return 0;
    const HMONITOR current = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
    const auto entries = monitors();
    // monitors() drops the handles, so compare rects instead: the window's
    // monitor is the one that contains its center.
    const RectI rect = windowRect();
    const int cx = rect.x + rect.width / 2;
    const int cy = rect.y + rect.height / 2;
    RECT target{};
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(current, &info)) target = info.rcMonitor;
    for (const auto& entry : entries) {
        if (entry.bounds.x == target.left && entry.bounds.y == target.top &&
            entry.bounds.width == target.right - target.left &&
            entry.bounds.height == target.bottom - target.top) {
            return entry.index;
        }
    }
    for (const auto& entry : entries) {
        if (cx >= entry.bounds.x && cx < entry.bounds.right() && cy >= entry.bounds.y &&
            cy < entry.bounds.bottom()) {
            return entry.index;
        }
    }
    return 0;
}

bool WindowWin32::setAlwaysOnTop(bool enabled) {
    m_alwaysOnTop = enabled;
    if (!m_hwnd) return true;
    return SetWindowPos(m_hwnd, enabled ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) != FALSE;
}

bool WindowWin32::isMaximized() const { return m_hwnd ? IsZoomed(m_hwnd) != FALSE : false; }

bool WindowWin32::isMinimized() const { return m_hwnd ? IsIconic(m_hwnd) != FALSE : false; }

void WindowWin32::toggleMaximize() {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, IsZoomed(m_hwnd) ? SW_RESTORE : SW_MAXIMIZE);
}

void WindowWin32::restore() {
    if (m_hwnd) ShowWindow(m_hwnd, SW_RESTORE);
}

void WindowWin32::minimize() {
    if (m_hwnd) ShowWindow(m_hwnd, SW_MINIMIZE);
}

void WindowWin32::enterFullscreen() {
    if (!m_hwnd || m_fullscreen) return;
    GetWindowRect(m_hwnd, &m_savedRect);
    m_savedStyle = GetWindowLongPtrW(m_hwnd, GWL_STYLE);

    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST), &info);

    SetWindowLongPtrW(m_hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowPos(m_hwnd, m_alwaysOnTop ? HWND_TOPMOST : HWND_TOP,
                 info.rcMonitor.left, info.rcMonitor.top,
                 info.rcMonitor.right - info.rcMonitor.left,
                 info.rcMonitor.bottom - info.rcMonitor.top,
                 SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    m_fullscreen = true;
}

void WindowWin32::leaveFullscreen() {
    if (!m_hwnd || !m_fullscreen) return;
    SetWindowLongPtrW(m_hwnd, GWL_STYLE, m_savedStyle);
    SetWindowPos(m_hwnd, nullptr, m_savedRect.left, m_savedRect.top,
                 m_savedRect.right - m_savedRect.left,
                 m_savedRect.bottom - m_savedRect.top,
                 SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOOWNERZORDER);
    m_fullscreen = false;
    if (m_alwaysOnTop) {
        SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void WindowWin32::setTitle(const std::wstring& title) {
    if (m_hwnd) SetWindowTextW(m_hwnd, title.c_str());
}

void WindowWin32::setDarkTitleBar(bool enabled) {
    if (!m_hwnd) return;
    BOOL dark = enabled ? TRUE : FALSE;
    DwmSetWindowAttribute(m_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
}

void WindowWin32::setCapture(bool enabled) {
    if (enabled) {
        SetCapture(m_hwnd);
    } else {
        ReleaseCapture();
    }
}

void WindowWin32::cursorScreenPos(int& x, int& y) const {
    POINT point{};
    GetCursorPos(&point);
    x = point.x;
    y = point.y;
}

void WindowWin32::screenToClient(int& x, int& y) const {
    POINT point{x, y};
    if (m_hwnd) ::ScreenToClient(m_hwnd, &point);
    x = point.x;
    y = point.y;
}

void WindowWin32::clientToScreen(int& x, int& y) const {
    POINT point{x, y};
    if (m_hwnd) ::ClientToScreen(m_hwnd, &point);
    x = point.x;
    y = point.y;
}

bool WindowWin32::modifierDown(Modifier modifier) const {
    int key = VK_CONTROL;
    if (modifier == Modifier::Shift) key = VK_SHIFT;
    if (modifier == Modifier::Alt) key = VK_MENU;
    return (GetKeyState(key) & 0x8000) != 0;
}

RECT WindowWin32::workAreaOfWindow() const {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (m_hwnd && GetMonitorInfoW(MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST),
                                  &info)) {
        return info.rcWork;
    }
    RECT fallback{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    return fallback;
}

LRESULT CALLBACK WindowWin32::wndProc(HWND hwnd, UINT message, WPARAM wParam,
                                      LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<WindowWin32*>(create->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->m_hwnd = hwnd;
    }
    auto* self = reinterpret_cast<WindowWin32*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}

LRESULT WindowWin32::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_NCCALCSIZE:
            // Frameless: drop the whole non-client area, the app paints it.
            if (wParam == TRUE) return 0;
            break;

        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            const float scale = m_dpi / 96.0f;
            if (m_minWidth > 0) info->ptMinTrackSize.x = int(m_minWidth * scale);
            if (m_minHeight > 0) info->ptMinTrackSize.y = int(m_minHeight * scale);
            const RECT work = workAreaOfWindow();
            RECT monitor{};
            MONITORINFO monitorInfo{};
            monitorInfo.cbSize = sizeof(monitorInfo);
            if (GetMonitorInfoW(MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST),
                                &monitorInfo)) {
                monitor = monitorInfo.rcMonitor;
            }
            // Maximizing must fill the work area, not the whole screen.
            info->ptMaxPosition.x = work.left - monitor.left;
            info->ptMaxPosition.y = work.top - monitor.top;
            info->ptMaxSize.x = work.right - work.left;
            info->ptMaxSize.y = work.bottom - work.top;
            return 0;
        }

        case WM_NCHITTEST: {
            if (isMaximized()) return HTCLIENT;
            POINT screen{lowordSigned(lParam), hiwordSigned(lParam)};
            POINT client = screen;
            ::ScreenToClient(m_hwnd, &client);
            const Region region = m_events->regionAt(client.x, client.y);
            switch (region) {
                case Region::BorderLeft: return HTLEFT;
                case Region::BorderRight: return HTRIGHT;
                case Region::BorderTop: return HTTOP;
                case Region::BorderBottom: return HTBOTTOM;
                case Region::BorderTopLeft: return HTTOPLEFT;
                case Region::BorderTopRight: return HTTOPRIGHT;
                case Region::BorderBottomLeft: return HTBOTTOMLEFT;
                case Region::BorderBottomRight: return HTBOTTOMRIGHT;
                case Region::Client: break;
            }
            return HTCLIENT;
        }

        case WM_SETCURSOR: {
            if (LOWORD(lParam) != HTCLIENT) break;
            POINT point{};
            GetCursorPos(&point);
            ::ScreenToClient(m_hwnd, &point);
            switch (m_events->cursorAt(point.x, point.y)) {
                case Cursor::ResizeWE:
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return TRUE;
                case Cursor::ResizeNS:
                    SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
                    return TRUE;
                case Cursor::Hand:
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                case Cursor::Arrow:
                    break;
            }
            break;
        }

        case WM_NCLBUTTONDBLCLK:
            if (wParam == HTCAPTION) {
                toggleMaximize();
                return 0;
            }
            break;

        case WM_SIZE: {
            RECT client{};
            GetClientRect(m_hwnd, &client);
            m_events->onResize(int(client.right - client.left),
                               int(client.bottom - client.top));
            return 0;
        }

        case WM_DPICHANGED: {
            m_dpi = float(HIWORD(wParam));
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(m_hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            m_events->onDpiChanged(m_dpi);
            return 0;
        }

        case WM_MOUSEMOVE:
            m_events->onMouseMove(lowordSigned(lParam), hiwordSigned(lParam));
            return 0;

        case WM_LBUTTONDOWN:
            SetCapture(m_hwnd);
            m_events->onLeftDown(lowordSigned(lParam), hiwordSigned(lParam));
            return 0;

        case WM_LBUTTONUP:
            ReleaseCapture();
            m_events->onLeftUp(lowordSigned(lParam), hiwordSigned(lParam));
            return 0;

        case WM_RBUTTONDOWN:
            m_events->onRightDown(lowordSigned(lParam), hiwordSigned(lParam));
            return 0;

        case WM_LBUTTONDBLCLK:
            m_events->onDoubleClick(lowordSigned(lParam), hiwordSigned(lParam));
            return 0;

        case WM_MOUSEWHEEL:
            m_events->onWheel(hiwordSigned(wParam));
            return 0;

        case WM_KEYDOWN: {
            const Key key = keyFromVirtualCode(wParam);
            if (key != Key::Unknown) m_events->onKeyDown(key);
            return 0;
        }

        case WM_DROPFILES: {
            auto drop = reinterpret_cast<HDROP>(wParam);
            POINT dropPoint{};
            DragQueryPoint(drop, &dropPoint);
            const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            std::vector<std::wstring> files;
            files.reserve(count);
            for (UINT i = 0; i < count; ++i) {
                const UINT length = DragQueryFileW(drop, i, nullptr, 0);
                std::wstring path(length, L'\0');
                DragQueryFileW(drop, i, path.data(), length + 1);
                files.push_back(std::move(path));
            }
            DragFinish(drop);
            m_events->onDropFiles(files, dropPoint.x, dropPoint.y);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(m_hwnd, &paint);
            EndPaint(m_hwnd, &paint);
            m_events->onPaint();
            return 0;
        }

        case WM_CLOSE:
            DestroyWindow(m_hwnd);
            return 0;

        case WM_DESTROY:
            m_hwnd = nullptr;
            m_events->onClose();
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(m_hwnd, message, wParam, lParam);
}

std::unique_ptr<IWindow> createWindow() { return std::make_unique<WindowWin32>(); }

}  // namespace platform