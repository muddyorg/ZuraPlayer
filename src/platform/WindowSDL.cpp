// SDL3 implementation of IWindow (Linux / macOS, and an alternative Windows
// backend for testing the abstraction).
//
// Frameless windows: SDL is asked for SDL_WINDOW_BORDERLESS and the app's
// Region answer is delivered through SDL_SetWindowHitTest, so the window
// manager still performs resizing and edge snapping on every platform, while
// everything else reaches the app as ordinary mouse/keyboard events.

#include "platform/WindowSDL.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "platform/Pal.h"

#if defined(_WIN32)
#include <windows.h>
#include "core/DragSource.h"
#else
#if defined(ZURA_HAVE_X11)
#include "platform/DragSourceX11.h"
#endif
#if defined(ZURA_HAVE_WAYLAND)
#include "platform/DragSourceWayland.h"
#endif
#endif

namespace platform {
namespace {

// SDL reports window coordinates in points; the app works in physical pixels.
int roundToInt(float value) { return static_cast<int>(std::lround(value)); }

Key keyFromSdl(SDL_Keycode key) {
    switch (key) {
        case SDLK_SPACE: return Key::Space;
        case SDLK_RETURN: return Key::Return;
        case SDLK_ESCAPE: return Key::Escape;
        case SDLK_BACKSPACE: return Key::Backspace;
        case SDLK_DELETE: return Key::Delete;
        case SDLK_LEFT: return Key::Left;
        case SDLK_RIGHT: return Key::Right;
        case SDLK_UP: return Key::Up;
        case SDLK_DOWN: return Key::Down;
        case SDLK_HOME: return Key::Home;
        case SDLK_END: return Key::End;
        case SDLK_PAGEUP: return Key::PageUp;
        case SDLK_PAGEDOWN: return Key::PageDown;
        case SDLK_LEFTBRACKET: return Key::BracketLeft;
        case SDLK_RIGHTBRACKET: return Key::BracketRight;
        case SDLK_BACKSLASH: return Key::Backslash;
        case SDLK_COMMA: return Key::Comma;
        case SDLK_PERIOD: return Key::Period;
        case SDLK_F1: return Key::F1;
        case SDLK_F2: return Key::F2;
        case SDLK_F3: return Key::F3;
        case SDLK_F4: return Key::F4;
        case SDLK_F5: return Key::F5;
        case SDLK_F6: return Key::F6;
        case SDLK_F7: return Key::F7;
        case SDLK_F8: return Key::F8;
        case SDLK_F9: return Key::F9;
        case SDLK_F10: return Key::F10;
        case SDLK_F11: return Key::F11;
        case SDLK_F12: return Key::F12;
        default: break;
    }

    // Digits and letters are contiguous in Key, so ranges map arithmetically.
    if (key >= SDLK_0 && key <= SDLK_9) {
        return static_cast<Key>(static_cast<int>(Key::Digit0) + int(key - SDLK_0));
    }
    if (key >= SDLK_A && key <= SDLK_Z) {
        return static_cast<Key>(static_cast<int>(Key::A) + int(key - SDLK_A));
    }
    return Key::Unknown;
}

SDL_HitTestResult resultForRegion(Region region) {
    switch (region) {
        case Region::BorderLeft: return SDL_HITTEST_RESIZE_LEFT;
        case Region::BorderRight: return SDL_HITTEST_RESIZE_RIGHT;
        case Region::BorderTop: return SDL_HITTEST_RESIZE_TOP;
        case Region::BorderBottom: return SDL_HITTEST_RESIZE_BOTTOM;
        case Region::BorderTopLeft: return SDL_HITTEST_RESIZE_TOPLEFT;
        case Region::BorderTopRight: return SDL_HITTEST_RESIZE_TOPRIGHT;
        case Region::BorderBottomLeft: return SDL_HITTEST_RESIZE_BOTTOMLEFT;
        case Region::BorderBottomRight: return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
        case Region::Client: break;
    }
    return SDL_HITTEST_NORMAL;
}

}  // namespace

WindowSdl::~WindowSdl() { destroy(); }

// ------------------------------------------------------------- lifecycle ---

bool WindowSdl::create(const WindowDesc& desc, WindowEvents& events) {
    if (m_window) return true;

    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL_InitSubSystem(VIDEO) failed: %s\n", SDL_GetError());
        return false;
    }

    m_events = &events;
    m_minWidth = desc.minWidth;
    m_minHeight = desc.minHeight;

    // The window is created hidden and shown by show(), so the first frame can
    // be drawn before it appears (matches the Win32 backend).
    SDL_WindowFlags flags = SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE |
                            SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
#if !defined(_WIN32)
    // Linux RendererSkia draws through an OpenGL context owned by SDL.
    flags |= SDL_WINDOW_OPENGL;
#endif

    // desc sizes are physical pixels; SDL wants points.
    const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
    const float primaryScale = std::max(1.0f, SDL_GetDisplayContentScale(primary));
    const int widthPoints = std::max(1, roundToInt(float(desc.width) / primaryScale));
    const int heightPoints = std::max(1, roundToInt(float(desc.height) / primaryScale));

    const std::string title = pal::toUtf8(desc.title);
    m_window = SDL_CreateWindow(title.c_str(), widthPoints, heightPoints, flags);
    if (!m_window) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return false;
    }

#if !defined(_WIN32) && defined(ZURA_HAVE_WAYLAND)
    // SDL3 has no drag-out API on Wayland: observe the pointer press serial via
    // our own wl_pointer while SDL pumps the default Wayland event queue.
    if (const SDL_PropertiesID props = SDL_GetWindowProperties(m_window)) {
        void* wlDisplay =
            SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
        void* wlSurface =
            SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
        if (wlDisplay && wlSurface) {
            m_waylandDnd = waylandDragInit(wlDisplay, wlSurface);
        }
    }
#endif

    SDL_SetWindowHitTest(m_window, &WindowSdl::hitTestCallback, this);

    if (desc.minWidth > 0 || desc.minHeight > 0) {
        SDL_SetWindowMinimumSize(m_window, std::max(0, desc.minWidth),
                                 std::max(0, desc.minHeight));
    }

    // Centre on the primary display's work area, like the Win32 backend.
    SDL_Rect usable{};
    if (SDL_GetDisplayUsableBounds(primary, &usable)) {
        SDL_SetWindowPosition(m_window, usable.x + (usable.w - widthPoints) / 2,
                              usable.y + (usable.h - heightPoints) / 2);
    }

    m_arrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
    m_resizeWE = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
    m_resizeNS = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NS_RESIZE);
    m_hand = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);

    updateDpi(false);

    // Frame pacing follows the display's refresh rate when it is known.
    if (const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(m_window))) {
        if (mode->refresh_rate > 1.0f) m_frameInterval = 1.0 / double(mode->refresh_rate);
    }
    m_nextFrame = pal::monotonicSeconds();
    return true;
}

void WindowSdl::destroy() {
    if (m_arrow) SDL_DestroyCursor(m_arrow);
    if (m_resizeWE) SDL_DestroyCursor(m_resizeWE);
    if (m_resizeNS) SDL_DestroyCursor(m_resizeNS);
    if (m_hand) SDL_DestroyCursor(m_hand);
    m_arrow = m_resizeWE = m_resizeNS = m_hand = nullptr;

    if (m_window) {
#if !defined(_WIN32) && defined(ZURA_HAVE_WAYLAND)
        waylandDragShutdown();
#endif
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
    m_waylandDnd = false;
    m_events = nullptr;
}

void WindowSdl::show() {
    if (m_window) SDL_ShowWindow(m_window);
}

void WindowSdl::raise() {
    if (!m_window) return;
    if ((SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED) != 0) {
        SDL_RestoreWindow(m_window);
    }
    SDL_ShowWindow(m_window);
    SDL_RaiseWindow(m_window);
}

bool WindowSdl::pumpEvents() {
    if (!m_window) return false;
    if (m_quit) return false;

    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        handleEvent(event);
        if (m_quit) return false;
    }
#if !defined(_WIN32) && defined(ZURA_HAVE_WAYLAND)
    if (m_waylandDnd) {
        std::vector<std::wstring> files;
        float dropX = 0.0f;
        float dropY = 0.0f;
        if (waylandPollDrop(files, dropX, dropY)) {
            m_events->onDropFiles(files, toPixels(roundToInt(dropX)),
                                  toPixels(roundToInt(dropY)));
        }
    }
#endif
    return true;
}

void WindowSdl::requestQuit() {
    if (m_quit) return;
    m_quit = true;
    if (m_events) m_events->onClose();
}

void WindowSdl::waitForVBlank() {
    // No compositor callback without a rendering API: pace to the refresh rate
    // derived in create(), which keeps App::run at 60/120 Hz instead of spinning.
    const double now = pal::monotonicSeconds();
    m_nextFrame += m_frameInterval;
    if (m_nextFrame > now) {
        double delay = m_nextFrame - now;
        while (delay > 0.0015) {
            SDL_Delay(1);
            delay = m_nextFrame - pal::monotonicSeconds();
        }
    } else if (now - m_nextFrame > 0.25) {
        // Woke up from a long stall (minimised, modal dialog): resync instead of
        // burning through the backlog.
        m_nextFrame = now;
    }
}

void* WindowSdl::nativeHandle() const {
#if defined(_WIN32)
    if (m_window) {
        return SDL_GetPointerProperty(SDL_GetWindowProperties(m_window),
                                      SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
    }
    return nullptr;
#else
    // X11: the Window XID, so the OLE-free shells can still talk to the server.
    if (m_window) {
        return reinterpret_cast<void*>(static_cast<uintptr_t>(
            SDL_GetNumberProperty(SDL_GetWindowProperties(m_window),
                                  SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0)));
    }
    return nullptr;
#endif
}

bool WindowSdl::beginWindowMove() {
#if !defined(_WIN32) && defined(ZURA_HAVE_WAYLAND)
    if (!m_window) return false;
    const SDL_PropertiesID props = SDL_GetWindowProperties(m_window);
    if (!props) return false;
    // Wayland forbids programmatic window positioning (SDL_SetWindowPosition
    // fails on toplevels), so a title-bar drag must ask the compositor to move
    // the window with xdg_toplevel.move.
    if (!SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr)) {
        return false;
    }
    void* xdgToplevel =
        SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_XDG_TOPLEVEL_POINTER, nullptr);
    return waylandBeginWindowMove(xdgToplevel);
#else
    return false;
#endif
}

bool WindowSdl::beginDrag(const std::vector<std::wstring>& paths) {
#if defined(_WIN32)
    if (!m_window) return false;
    void* hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(m_window),
                                        SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
    if (!hwnd) return false;
    return startFileDrag(hwnd, paths);
#else
    if (!m_window || paths.empty()) return false;
    const SDL_PropertiesID props = SDL_GetWindowProperties(m_window);
    if (!props) return false;
#if defined(ZURA_HAVE_X11)
    if (SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr)) {
        // SDL marks its own window as an XDND drop target; never drag onto ourselves.
        const unsigned long ownWindow = static_cast<unsigned long>(
            SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
        return startFileDragX11(paths, ownWindow);
    }
#endif
#if defined(ZURA_HAVE_WAYLAND)
    if (SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr)) {
        return startFileDragWayland(paths);
    }
#endif
    (void)props;
    return false;
#endif
}

void* WindowSdl::toolkitHandle() const { return m_window; }

// -------------------------------------------------------------- geometry ---

void WindowSdl::clientSize(int& width, int& height) const {
    width = 0;
    height = 0;
    if (m_window) SDL_GetWindowSizeInPixels(m_window, &width, &height);
}

RectI WindowSdl::windowRect() const {
    RectI rect;
    if (!m_window) return rect;
    int x = 0;
    int y = 0;
    SDL_GetWindowPosition(m_window, &x, &y);
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(m_window, &width, &height);
    const float ratio = pixelRatio();
    return RectI{roundToInt(float(x) * ratio), roundToInt(float(y) * ratio),
                 roundToInt(float(width) * ratio), roundToInt(float(height) * ratio)};
}

void WindowSdl::moveTo(int x, int y) {
    if (!m_window) return;
    const float ratio = pixelRatio();
    SDL_SetWindowPosition(m_window, roundToInt(float(x) / ratio), roundToInt(float(y) / ratio));
}

void WindowSdl::setRect(const RectI& rect) {
    if (!m_window) return;
    const float ratio = pixelRatio();
    SDL_SetWindowSize(m_window, std::max(1, roundToInt(float(rect.width) / ratio)),
                      std::max(1, roundToInt(float(rect.height) / ratio)));
    SDL_SetWindowPosition(m_window, roundToInt(float(rect.x) / ratio),
                          roundToInt(float(rect.y) / ratio));
}

float WindowSdl::dpi() const { return m_dpi; }

void WindowSdl::setMinSize(int width, int height) {
    m_minWidth = width;
    m_minHeight = height;
    if (m_window) SDL_SetWindowMinimumSize(m_window, std::max(0, width), std::max(0, height));
}

int WindowSdl::dragThreshold() const {
#if defined(_WIN32)
    return std::max(1, GetSystemMetrics(SM_CXDRAG));
#else
    return 4;
#endif
}

// -------------------------------------------------------------- monitors ---

std::vector<MonitorInfo> WindowSdl::monitors() const {
    std::vector<MonitorInfo> out;
    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    if (!displays) return out;

    const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
    out.reserve(size_t(count));
    for (int i = 0; i < count; ++i) {
        const SDL_DisplayID id = displays[i];
        const float scale = std::max(1.0f, SDL_GetDisplayContentScale(id));

        MonitorInfo entry;
        entry.index = i;
        entry.primary = (id == primary);

        SDL_Rect bounds{};
        if (SDL_GetDisplayBounds(id, &bounds)) {
            entry.bounds = RectI{roundToInt(float(bounds.x) * scale),
                                 roundToInt(float(bounds.y) * scale),
                                 roundToInt(float(bounds.w) * scale),
                                 roundToInt(float(bounds.h) * scale)};
        }
        SDL_Rect usable{};
        if (SDL_GetDisplayUsableBounds(id, &usable)) {
            entry.work = RectI{roundToInt(float(usable.x) * scale),
                               roundToInt(float(usable.y) * scale),
                               roundToInt(float(usable.w) * scale),
                               roundToInt(float(usable.h) * scale)};
        } else {
            entry.work = entry.bounds;
        }

        // On Windows the name is the GDI device ("\\.\DISPLAY2"), which is what
        // the app's "显示器 N" menu shows. Elsewhere fall back to enumeration order.
        int systemNo = 0;
        if (const char* name = SDL_GetDisplayName(id)) {
            for (const char* p = name; *p; ++p) {
                if (*p >= '0' && *p <= '9') systemNo = systemNo * 10 + (*p - '0');
                else if (systemNo != 0) break;
            }
        }
        entry.systemNo = systemNo > 0 ? systemNo : i + 1;

        out.push_back(entry);
    }
    SDL_free(displays);
    return out;
}

int WindowSdl::monitorIndexForWindow() const {
    if (!m_window) return 0;
    const SDL_DisplayID current = SDL_GetDisplayForWindow(m_window);
    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    if (!displays) return 0;
    int found = 0;
    for (int i = 0; i < count; ++i) {
        if (displays[i] == current) {
            found = i;
            break;
        }
    }
    SDL_free(displays);
    return found;
}

// ----------------------------------------------------------------- state ---

bool WindowSdl::setAlwaysOnTop(bool enabled) {
    if (!m_window) return false;
    if (!enabled) {
        SDL_SetWindowAlwaysOnTop(m_window, false);
        return true;
    }
    // SDL3 implements this on X11 (_NET_WM_STATE_ABOVE) and Windows, but
    // xdg-shell has no client request for keeping a normal window above
    // others, so the Wayland backend silently ignores the flag.
    const char* const driver = SDL_GetCurrentVideoDriver();
    if (driver && std::strcmp(driver, "wayland") == 0) return false;
    return SDL_SetWindowAlwaysOnTop(m_window, true);
}

bool WindowSdl::isMaximized() const {
    if (!m_window) return m_maximized;
    return (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MAXIMIZED) != 0;
}

bool WindowSdl::isMinimized() const {
    if (!m_window) return false;
    return (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED) != 0;
}

void WindowSdl::toggleMaximize() {
    if (!m_window) return;
    if (isMaximized()) SDL_RestoreWindow(m_window);
    else SDL_MaximizeWindow(m_window);
}

void WindowSdl::restore() {
    if (m_window) SDL_RestoreWindow(m_window);
}

void WindowSdl::minimize() {
    if (m_window) SDL_MinimizeWindow(m_window);
}

void WindowSdl::enterFullscreen() {
    if (!m_window || m_fullscreen) return;
    m_savedRect = windowRect();
    m_fullscreen = true;
    SDL_SetWindowFullscreen(m_window, true);
}

void WindowSdl::leaveFullscreen() {
    if (!m_window || !m_fullscreen) return;
    m_fullscreen = false;
    SDL_SetWindowFullscreen(m_window, false);
    if (m_savedRect.width > 0 && m_savedRect.height > 0) setRect(m_savedRect);
}

void WindowSdl::setTitle(const std::wstring& title) {
    if (m_window) SDL_SetWindowTitle(m_window, pal::toUtf8(title).c_str());
}

void WindowSdl::setDarkTitleBar(bool) {
    // Borderless window: there is no system title bar to darken.
}

// ----------------------------------------------------------------- input ---

void WindowSdl::setCapture(bool enabled) {
    if (m_window) SDL_CaptureMouse(enabled ? true : false);
}

void WindowSdl::cursorScreenPos(int& x, int& y) const {
    float gx = 0.0f;
    float gy = 0.0f;
    SDL_GetGlobalMouseState(&gx, &gy);
    const float scale = m_window ? std::max(1.0f, SDL_GetWindowDisplayScale(m_window)) : 1.0f;
    x = roundToInt(gx * scale);
    y = roundToInt(gy * scale);
}

void WindowSdl::screenToClient(int& x, int& y) const {
    if (!m_window) return;
    int wx = 0;
    int wy = 0;
    SDL_GetWindowPosition(m_window, &wx, &wy);
    const float ratio = pixelRatio();
    x = roundToInt(float(x) - float(wx) * ratio);
    y = roundToInt(float(y) - float(wy) * ratio);
}

void WindowSdl::clientToScreen(int& x, int& y) const {
    if (!m_window) return;
    int wx = 0;
    int wy = 0;
    SDL_GetWindowPosition(m_window, &wx, &wy);
    const float ratio = pixelRatio();
    x = roundToInt(float(x) + float(wx) * ratio);
    y = roundToInt(float(y) + float(wy) * ratio);
}

bool WindowSdl::modifierDown(Modifier modifier) const {
    const SDL_Keymod state = SDL_GetModState();
    switch (modifier) {
        case Modifier::Ctrl: return (state & SDL_KMOD_CTRL) != 0;
        case Modifier::Shift: return (state & SDL_KMOD_SHIFT) != 0;
        case Modifier::Alt: return (state & SDL_KMOD_ALT) != 0;
    }
    return false;
}

// --------------------------------------------------------------- helpers ---

float WindowSdl::pixelRatio() const {
    if (!m_window) return 1.0f;
    return std::max(1.0f, SDL_GetWindowDisplayScale(m_window));
}

int WindowSdl::toPixels(int points) const { return roundToInt(float(points) * pixelRatio()); }

int WindowSdl::toPoints(int pixels) const { return roundToInt(float(pixels) / pixelRatio()); }

void WindowSdl::updateDpi(bool notify) {
    const float previous = m_dpi;
    m_dpi = 96.0f * pixelRatio();
    if (notify && m_events && std::fabs(m_dpi - previous) > 0.5f) m_events->onDpiChanged(m_dpi);
}

void WindowSdl::applyCursor(Cursor cursor) {
    if (cursor == m_currentCursor) return;
    m_currentCursor = cursor;
    SDL_Cursor* handle = m_arrow;
    switch (cursor) {
        case Cursor::ResizeWE: handle = m_resizeWE; break;
        case Cursor::ResizeNS: handle = m_resizeNS; break;
        case Cursor::Hand: handle = m_hand; break;
        case Cursor::Arrow: break;
    }
    if (handle) SDL_SetCursor(handle);
}

SDL_HitTestResult SDLCALL WindowSdl::hitTestCallback(SDL_Window*, const SDL_Point* area, void* data) {
    auto* self = static_cast<WindowSdl*>(data);
    if (!self || !self->m_events || !area) return SDL_HITTEST_NORMAL;
    const float ratio = self->pixelRatio();
    const int x = roundToInt(float(area->x) * ratio);
    const int y = roundToInt(float(area->y) * ratio);
    return resultForRegion(self->m_events->regionAt(x, y));
}

void WindowSdl::handleEvent(const SDL_Event& event) {
    if (!m_events) return;

    switch (event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            requestQuit();
            return;

        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
            int width = 0;
            int height = 0;
            clientSize(width, height);
            updateDpi(true);
            m_events->onResize(width, height);
            return;
        }

        case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
            updateDpi(true);
            return;

        case SDL_EVENT_WINDOW_EXPOSED:
            m_events->onPaint();
            return;

        case SDL_EVENT_WINDOW_MAXIMIZED:
            m_maximized = true;
            return;
        case SDL_EVENT_WINDOW_RESTORED:
            m_maximized = false;
            return;

        case SDL_EVENT_MOUSE_MOTION: {
            const int x = toPixels(roundToInt(event.motion.x));
            const int y = toPixels(roundToInt(event.motion.y));
            applyCursor(m_events->cursorAt(x, y));
            m_events->onMouseMove(x, y);
            return;
        }

        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            const int x = toPixels(roundToInt(event.button.x));
            const int y = toPixels(roundToInt(event.button.y));
            if (event.button.button == SDL_BUTTON_LEFT) {
                if (event.button.clicks >= 2) m_events->onDoubleClick(x, y);
                else m_events->onLeftDown(x, y);
            } else if (event.button.button == SDL_BUTTON_RIGHT) {
                m_events->onRightDown(x, y);
            }
            return;
        }

        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (event.button.button == SDL_BUTTON_LEFT) {
                m_events->onLeftUp(toPixels(roundToInt(event.button.x)),
                                   toPixels(roundToInt(event.button.y)));
            }
            return;

        case SDL_EVENT_MOUSE_WHEEL:
            // SDL reports +1 for a wheel notch away from the user, which is the
            // same direction as WHEEL_DELTA / kWheelDelta.
            if (event.wheel.y != 0.0f) {
                m_events->onWheel(roundToInt(event.wheel.y * float(kWheelDelta)));
            }
            return;

        case SDL_EVENT_KEY_DOWN: {
            const Key key = keyFromSdl(event.key.key);
            if (key != Key::Unknown) m_events->onKeyDown(key);
            return;
        }

        case SDL_EVENT_DROP_POSITION:
#if !defined(_WIN32) && defined(ZURA_HAVE_WAYLAND)
            if (m_waylandDnd && waylandDndActive()) return;
#endif
            m_dropX = toPixels(roundToInt(event.drop.x));
            m_dropY = toPixels(roundToInt(event.drop.y));
            return;

        case SDL_EVENT_DROP_FILE:
#if !defined(_WIN32) && defined(ZURA_HAVE_WAYLAND)
            if (m_waylandDnd && waylandDndActive()) return;
#endif
            if (event.drop.data) m_pendingDrop.push_back(pal::fromUtf8(event.drop.data));
            return;

        case SDL_EVENT_DROP_COMPLETE:
#if !defined(_WIN32) && defined(ZURA_HAVE_WAYLAND)
            if (m_waylandDnd && waylandDndActive()) {
                m_pendingDrop.clear();
                return;
            }
#endif
            if (!m_pendingDrop.empty()) {
                m_events->onDropFiles(m_pendingDrop, m_dropX, m_dropY);
                m_pendingDrop.clear();
            }
            return;

        default:
            return;
    }
}

std::unique_ptr<IWindow> createWindow() { return std::make_unique<WindowSdl>(); }

}  // namespace platform