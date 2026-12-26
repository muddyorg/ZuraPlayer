#pragma once

#include <memory>
#include <string>
#include <vector>

// Window abstraction (M2).
//
// The app is a frameless, self-drawn window: the client area holds everything,
// and chrome behaviour (caption drag, resize borders, title buttons) is decided
// by the app itself. Therefore the platform layer only has to:
//   * create/destroy the native window and pump its message loop,
//   * translate native events into the neutral WindowEvents callbacks,
//   * ask the app for a hit test (Region) and a cursor where the platform
//     would otherwise apply its own non-client logic.
// Nothing in this header may include windows.h. Coordinates are physical
// pixels unless the name says Dip.
namespace platform {

struct PointI {
    int x = 0;
    int y = 0;
};

struct RectI {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    int right() const { return x + width; }
    int bottom() const { return y + height; }
};

struct MonitorInfo {
    int index = 0;
    // Number shown to the user ("显示 2"), parsed from the OS device name.
    int systemNo = 0;
    RectI bounds;   // full monitor rect, screen coordinates
    RectI work;     // work area, screen coordinates
    bool primary = false;
};

// Result of the app's hit test on a client point of the frameless window.
enum class Region {
    Client,
    BorderLeft,
    BorderRight,
    BorderTop,
    BorderBottom,
    BorderTopLeft,
    BorderTopRight,
    BorderBottomLeft,
    BorderBottomRight,
};

enum class Cursor {
    Arrow,
    ResizeWE,
    ResizeNS,
    Hand,
};

// Neutral key codes: only what the app actually handles. Platform code maps
// its native codes (VK_* on Windows, scancodes/keysyms elsewhere) onto these.
// Digit0..Digit9 and A..Z are contiguous so shortcuts can be expressed as
// `key >= Key::Digit0 && key <= Key::Digit9`.
enum class Key {
    Unknown,
    Space,
    Return,
    Escape,
    Backspace,
    Delete,
    Left,
    Right,
    Up,
    Down,
    Home,
    End,
    PageUp,
    PageDown,
    BracketLeft,
    BracketRight,
    Backslash,
    Comma,
    Period,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
    Digit0,
    Digit1,
    Digit2,
    Digit3,
    Digit4,
    Digit5,
    Digit6,
    Digit7,
    Digit8,
    Digit9,
    A,
    B,
    C,
    D,
    E,
    F,
    G,
    H,
    I,
    J,
    K,
    L,
    M,
    N,
    O,
    P,
    Q,
    R,
    S,
    T,
    U,
    V,
    W,
    X,
    Y,
    Z,
};

// One wheel notch, the neutral equivalent of WHEEL_DELTA.
constexpr int kWheelDelta = 120;

enum class Modifier { Ctrl, Shift, Alt };

// Callbacks implemented by the app. All coordinates are client physical pixels.
class WindowEvents {
public:
    virtual ~WindowEvents() = default;

    virtual void onResize(int width, int height) = 0;
    virtual void onPaint() = 0;
    virtual void onMouseMove(int x, int y) = 0;
    virtual void onLeftDown(int x, int y) = 0;
    virtual void onLeftUp(int x, int y) = 0;
    virtual void onRightDown(int x, int y) = 0;
    virtual void onDoubleClick(int x, int y) = 0;
    virtual void onWheel(int delta) = 0;
    virtual void onKeyDown(Key key) = 0;
    // Files dropped onto the window; (x, y) is the drop point in client
    // physical pixels.
    virtual void onDropFiles(const std::vector<std::wstring>& files, int x, int y) = 0;
    virtual void onDpiChanged(float dpi) = 0;
    // Window is going away (WM_DESTROY). Called once, before pumpEvents ends.
    virtual void onClose() = 0;

    // Frameless hit test. Region::Client means "the app handles it".
    virtual Region regionAt(int x, int y) = 0;
    // Cursor the app wants on a client point (splitter, dock handle, ...).
    virtual Cursor cursorAt(int x, int y) = 0;
};

struct WindowDesc {
    std::wstring title;
    int width = 1280;   // initial client size, physical pixels
    int height = 720;
    int minWidth = 0;   // DIP, 0 = no constraint
    int minHeight = 0;
    bool acceptFileDrop = true;
    bool darkTitleBar = false;
};

class IWindow {
public:
    virtual ~IWindow() = default;

    // ------------------------------------------------------------ lifecycle --
    virtual bool create(const WindowDesc& desc, WindowEvents& events) = 0;
    virtual void destroy() = 0;
    virtual void show() = 0;
    // Brings the window to the foreground and restores it when minimized.
    virtual void raise() = 0;
    // Drains the native queue. Returns false once the window has closed.
    virtual bool pumpEvents() = 0;
    virtual void requestQuit() = 0;
    // Blocks until the compositor's next vblank when the platform has one.
    virtual void waitForVBlank() = 0;

    // Starts a native interactive window move for the drag that began at the
    // last button press. Returns true when the compositor/window manager took
    // over the drag, so the caller must stop moving the window itself.
    virtual bool beginWindowMove() { return false; }

    // Opaque native handle (HWND on Windows). Only the platform-specific
    // shell (D3D11 swap chain, OLE drag source) may use it.
    virtual void* nativeHandle() const = 0;

    // Drags the given files out to other applications (OLE on Windows, XDND on
    // X11). Blocks until dropped or cancelled; returns true when the drag was
    // accepted.
    virtual bool beginDrag(const std::vector<std::wstring>& paths) = 0;
    // Handle of the windowing toolkit itself (SDL_Window* for the SDL backend),
    // for backends that draw through the toolkit instead of the OS API.
    virtual void* toolkitHandle() const { return nullptr; }

    // ------------------------------------------------------------- geometry --
    virtual void clientSize(int& width, int& height) const = 0;
    virtual RectI windowRect() const = 0;
    virtual void moveTo(int x, int y) = 0;
    virtual void setRect(const RectI& rect) = 0;
    virtual float dpi() const = 0;
    // Minimum size in DIP; converted to physical pixels by the implementation,
    // so the chrome stays usable at 125%/150% scaling.
    virtual void setMinSize(int dipWidth, int dipHeight) = 0;
    virtual int dragThreshold() const = 0;

    // ------------------------------------------------------------- monitors --
    virtual std::vector<MonitorInfo> monitors() const = 0;
    virtual int monitorIndexForWindow() const = 0;

    // ---------------------------------------------------------------- state --
    // Returns false when the current desktop/compositor cannot keep a normal
    // window above others (e.g. Wayland's xdg-shell has no such request).
    virtual bool setAlwaysOnTop(bool enabled) = 0;
    virtual bool isMaximized() const = 0;
    virtual bool isMinimized() const = 0;
    virtual void toggleMaximize() = 0;
    virtual void restore() = 0;
    virtual void minimize() = 0;
    // Style and rect are saved/restored inside the implementation.
    virtual void enterFullscreen() = 0;
    virtual void leaveFullscreen() = 0;

    virtual void setTitle(const std::wstring& title) = 0;
    virtual void setDarkTitleBar(bool enabled) = 0;

    // ----------------------------------------------------------------- input --
    virtual void setCapture(bool enabled) = 0;
    virtual void cursorScreenPos(int& x, int& y) const = 0;
    virtual void screenToClient(int& x, int& y) const = 0;
    virtual void clientToScreen(int& x, int& y) const = 0;
    virtual bool modifierDown(Modifier modifier) const = 0;
};

// Creates the native window object for the current platform.
std::unique_ptr<IWindow> createWindow();

}  // namespace platform