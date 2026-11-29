#include "App.h"

#include <d2d1helper.h>
#include <dxgi.h>
#include <dwmapi.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <filesystem>

#include "player/PlayerFactory.h"

#include "core/FileAssoc.h"
#include "core/DragSource.h"
#include "core/Series.h"

namespace {

constexpr wchar_t kClassName[] = L"ZuraPlayerWindow";

int ClampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

}  // namespace

bool App::init(HINSTANCE instance, int showCommand,
               const std::vector<std::wstring>& initialFiles) {
    m_instance = instance;

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    OleInitialize(nullptr);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &App::WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    RECT rect{0, 0, 1280, 720};
    const DWORD style = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
    AdjustWindowRectExForDpi(&rect, style, FALSE, WS_EX_APPWINDOW, 96);

    m_hwnd = CreateWindowExW(WS_EX_APPWINDOW, kClassName, L"ZuraPlayer", style,
                             CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                             rect.bottom - rect.top, nullptr, nullptr, instance, this);
    if (!m_hwnd) return false;

    {
        RECT windowRect{};
        GetWindowRect(m_hwnd, &windowRect);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        GetMonitorInfoW(MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST), &monitor);

        const int width = windowRect.right - windowRect.left;
        const int height = windowRect.bottom - windowRect.top;
        const int x = monitor.rcWork.left +
                      (monitor.rcWork.right - monitor.rcWork.left - width) / 2;
        const int y = monitor.rcWork.top +
                      (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2;
        SetWindowPos(m_hwnd, nullptr, x, y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    m_dpi = float(GetDpiForWindow(m_hwnd));

    RECT client{};
    GetClientRect(m_hwnd, &client);
    if (!m_renderer.init(m_hwnd, UINT(client.right), UINT(client.bottom), m_dpi)) {
        return false;
    }

    m_ui.init(m_renderer.dwrite());
    m_config.load();
    m_config.associationRegistered = areFileAssociationsRegistered();
    m_playlistOpen = m_config.playlistOpen;
    m_dockTarget = float(m_config.dockWidth);
    m_dockWidth = m_playlistOpen ? m_dockTarget : 0.0f;

    if (initialFiles.empty()) {
        restorePlaylist();
    }

    m_libraryWindow.init(m_hwnd, m_renderer, m_renderer.dwrite());
    m_libraryWindow.setSelectionHandler([this](int index) {
        if (index < 0 || index >= int(m_library.size())) return;
        m_playlist = m_library;
        m_playlistIndex = index;
        clearSelection();
        playIndex(index);
        m_playlistOpen = true;
        SetForegroundWindow(m_hwnd);
    });

    m_player = createPlayer(m_renderer.device());
    applyPlayerSettings();

    if (m_config.hdrEnabled && m_renderer.hdrAvailable()) {
        if (m_renderer.setHdrEnabled(true)) {
            m_player->setOutputFormat(DXGI_FORMAT_R10G10B10A2_UNORM);
        }
    }

    BOOL dark = TRUE;
    DwmSetWindowAttribute(m_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

    DragAcceptFiles(m_hwnd, TRUE);

    if (!initialFiles.empty()) {
        std::wstring folder;
        std::vector<std::wstring> files;
        for (const auto& path : initialFiles) {
            std::error_code ec;
            if (std::filesystem::is_directory(path, ec)) {
                folder = path;
                break;
            }
            files.push_back(path);
        }

        if (!folder.empty()) {
            scanFolder(folder);
        } else if (files.size() == 1) {
            openSingleOrSeries(files[0]);
        } else if (!files.empty()) {
            openFiles(files, 0);
        }
    }

    QueryPerformanceFrequency(&m_qpf);
    QueryPerformanceCounter(&m_last);
    srand(static_cast<unsigned>(GetTickCount()));

    ShowWindow(m_hwnd, showCommand);
    UpdateWindow(m_hwnd);
    return true;
}

int App::run() {
    MSG message{};
    while (m_running) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) {
                m_running = false;
                break;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (!m_running) break;

        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        float dt = float(double(now.QuadPart - m_last.QuadPart) / double(m_qpf.QuadPart));
        m_last = now;
        dt = std::clamp(dt, 0.0f, 0.1f);

        if (m_player) m_player->tick();
        updateFrame(dt);

        if (!IsIconic(m_hwnd)) {
            renderFrame();
        }
        m_libraryWindow.render();

        // Pace the loop to the compositor's vertical blank. This keeps the UI
        // smooth without a busy-wait and without blocking for longer than a
        // single frame.
        DwmFlush();
    }
    return 0;
}

void App::shutdown() {
    savePlaylist();
    saveResume();
    m_libraryWindow.shutdown();
    m_player.reset();
    m_renderer.shutdown();
    OleUninitialize();
}

void App::savePlaylist() {
    m_config.playlist = m_playlist;
    m_config.playlistIndex = m_playlistIndex;
    m_config.save();
}

void App::restorePlaylist() {
    if (m_config.playlist.empty()) return;

    std::vector<std::wstring> existing;
    existing.reserve(m_config.playlist.size());

    std::error_code ec;
    for (const auto& path : m_config.playlist) {
        if (std::filesystem::is_regular_file(path, ec)) {
            existing.push_back(path);
        }
    }

    if (existing.empty()) return;

    m_playlist = std::move(existing);
    m_playlistIndex =
        std::clamp(m_config.playlistIndex, -1, int(m_playlist.size()) - 1);
    m_playlistScroll = 0.0f;
}

void App::updateFrame(float dt) {
    m_elapsed += dt;
    m_idle += dt;

    if (m_player) {
        const PlayerSnapshot snap = m_player->snapshot();
        m_state.hasMedia = snap.state != PlayState::Idle;
        m_state.playing = snap.state == PlayState::Playing;
        if (m_drag != Drag::Timeline) {
            m_state.position = snap.position;
        }
        m_state.duration = snap.duration;
        m_state.volume = snap.volume;
        m_state.muted = snap.muted;
        m_state.speed = snap.speed;
        m_state.decoder = snap.decoder;
        if (!snap.title.empty()) {
            m_state.title = snap.title;
        }

        if (snap.state == PlayState::Ended) {
            if (!m_endedHandled) {
                m_endedHandled = true;
                if (!m_currentPath.empty()) {
                    m_config.clearResume(m_currentPath);
                    m_config.save();
                }
                nextTrack();
            }
        } else if (snap.state == PlayState::Playing) {
            m_endedHandled = false;
        }
    }
    m_state.time = m_elapsed;
    m_state.dragging = m_drag != Drag::None;

    if (m_config.resumeEnabled && m_state.playing &&
        m_elapsed - m_lastResumeSave > 10.0) {
        m_lastResumeSave = m_elapsed;
        saveResume();
    }

    m_state.showPlaylist = m_playlistOpen;
    m_state.fullscreen = m_fullscreen;
    m_state.maximized = IsZoomed(m_hwnd) != 0;

    m_settingsAlpha += ((m_settingsOpen ? 1.0f : 0.0f) - m_settingsAlpha) *
                       (1.0f - std::exp(-16.0f * dt));
    m_state.showSettings = m_settingsOpen;
    m_state.settingsAlpha = m_settingsAlpha;
    m_state.subFontSize = m_config.subtitleFontSize;
    m_state.subFont = m_config.subtitleFont;
    m_state.subColor = m_config.subtitleColor;
    m_state.subBackground = m_config.subtitleBackground;
    m_state.subBorder = m_config.subtitleBorder;
    m_state.resumeEnabled = m_config.resumeEnabled;
    m_state.hdrAvailable = m_renderer.hdrAvailable();
    m_state.hdrEnabled = m_renderer.hdrEnabled();
    m_state.associationRegistered = m_config.associationRegistered;
    m_state.settingsHover =
        m_settingsOpen ? m_ui.settingsHit(m_mouseDip.x, m_mouseDip.y) : SettingsAction::None;
    m_state.playlist.clear();
    m_state.playlist.reserve(m_playlist.size());
    for (const auto& path : m_playlist) {
        m_state.playlist.push_back(std::filesystem::path(path).filename().wstring());
    }
    m_state.playlistSelected.clear();
    m_state.playlistSelected.reserve(m_playlist.size());
    for (const auto& path : m_playlist) {
        m_state.playlistSelected.push_back(isSelected(path) ? 1 : 0);
    }
    m_state.playlistIndex = m_playlistIndex;

    const float targetDock = m_playlistOpen ? m_dockTarget : 0.0f;
    m_dockWidth += (targetDock - m_dockWidth) * (1.0f - std::exp(-22.0f * dt));
    if (std::fabs(targetDock - m_dockWidth) < 0.5f) {
        m_dockWidth = targetDock;
    }

    m_state.dockWidth = m_dockWidth;
    m_state.showPlaylist = m_dockWidth > 0.5f;
    m_playlistAlpha = m_dockWidth > 0.5f ? 1.0f : 0.0f;
    m_state.playlistAlpha = m_playlistAlpha;
    m_playlistScroll = std::clamp(m_playlistScroll, 0.0f,
                                  m_ui.playlistMaxScroll(int(m_playlist.size())));
    m_state.playlistScroll = m_playlistScroll;
    m_state.playlistHover = m_ui.playlistIndexAt(m_mouseDip.x, m_mouseDip.y);
    if (m_state.playlistHover >= int(m_playlist.size())) {
        m_state.playlistHover = -1;
    }

    const bool dragging = (m_drag == Drag::Playlist && m_dragMoved);
    m_state.playlistDragRow = dragging ? m_dragRow : -1;
    m_state.playlistDropRow = dragging ? m_dropRow : -1;

    m_state.showMenu = m_menuOpen;
    m_state.menuX = m_menuX;
    m_state.menuY = m_menuY;
    m_state.menuIndex = m_menuIndex;
    m_state.menuSelectionCount = int(m_selection.size());

    m_state.showContextMenu = m_contextOpen;
    m_state.contextX = m_contextX;
    m_state.contextY = m_contextY;
    m_state.contextItems = m_contextItems;

    if (m_contextOpen) {
        const int top = m_ui.contextIndexAt(m_mouseDip.x, m_mouseDip.y);
        const int sub = m_ui.contextSubIndexAt(m_mouseDip.x, m_mouseDip.y);

        if (top >= 0 && top < int(m_contextItems.size())) {
            m_contextHover = top;
            if (m_contextItems[size_t(top)].hasChildren() &&
                m_contextItems[size_t(top)].enabled) {
                m_contextSubmenu = top;
                m_contextSubHover = -1;
            } else {
                m_contextSubmenu = -1;
                m_contextSubHover = -1;
            }
        } else if (sub >= 0) {
            m_contextHover = -1;
            m_contextSubHover = sub;
        } else {
            m_contextHover = -1;
            m_contextSubmenu = -1;
            m_contextSubHover = -1;
        }
    } else {
        m_contextHover = -1;
        m_contextSubmenu = -1;
        m_contextSubHover = -1;
    }

    m_state.contextHover = m_contextHover;
    m_state.contextSubmenu = m_contextSubmenu;
    m_state.contextSubHover = m_contextSubHover;

    const Hit hit = m_ui.hitTest(m_mouseDip.x, m_mouseDip.y);

    int transport = -1;
    switch (hit) {
        case Hit::Prev: transport = 0; break;
        case Hit::SeekBack: transport = 1; break;
        case Hit::PlayPause: transport = 2; break;
        case Hit::SeekForward: transport = 3; break;
        case Hit::Next: transport = 4; break;
        case Hit::Stop: transport = 5; break;
        default: break;
    }
    m_state.transportHover = transport;

    auto ease = [dt](float& value, float target, float speed) {
        value += (target - value) * (1.0f - std::exp(-speed * dt));
    };

    ease(m_state.hoverPlay, hit == Hit::PlayPause ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverBar, hit == Hit::Timeline ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverVolume, hit == Hit::Volume ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverMute, hit == Hit::Mute ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverFullscreen, hit == Hit::Fullscreen ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverPlaylist, hit == Hit::Playlist ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverSettings, hit == Hit::Settings ? 1.0f : 0.0f, 14.0f);

    const TitleButton titleButton =
        m_fullscreen ? TitleButton::None
                     : m_ui.titleButtonAt(m_mouseDip.x, m_mouseDip.y);
    ease(m_state.hoverMinimize, titleButton == TitleButton::Minimize ? 1.0f : 0.0f, 18.0f);
    ease(m_state.hoverMaximize, titleButton == TitleButton::Maximize ? 1.0f : 0.0f, 18.0f);
    ease(m_state.hoverClose, titleButton == TitleButton::Close ? 1.0f : 0.0f, 18.0f);

    const int tooltipKey = hit != Hit::None ? int(hit) : (1000 + int(titleButton));
    if (tooltipKey != m_tooltipKey) {
        m_tooltipKey = tooltipKey;
        m_tooltipTime = 0.0f;
    } else {
        m_tooltipTime += dt;
    }

    m_state.showTooltip = false;
    const bool tooltipBlocked = m_contextOpen || m_menuOpen || m_settingsOpen ||
                                m_drag != Drag::None || m_libraryWindow.visible();
    if (!tooltipBlocked && m_tooltipTime > 0.45f) {
        std::wstring label;
        std::wstring shortcut;
        if (hit != Hit::None) {
            tooltipFor(hit, label, shortcut);
        } else if (titleButton != TitleButton::None) {
            tooltipForTitle(titleButton, label, shortcut);
        }

        if (!label.empty()) {
            m_state.showTooltip = true;
            m_state.tooltipText = label;
            m_state.tooltipShortcut = shortcut;
            m_state.tooltipX = m_mouseDip.x;
            m_state.tooltipY = m_mouseDip.y - 18.0f;
        }
    }

    if (m_toastTimer > 0.0f) {
        m_toastTimer -= dt;
    }
    const float toastTarget = m_toastTimer > 0.0f ? 1.0f : 0.0f;
    m_toastAlpha += (toastTarget - m_toastAlpha) * (1.0f - std::exp(-12.0f * dt));
    m_state.toastText = m_toastText;
    m_state.toastAlpha = m_toastAlpha;

    const bool hovering = hit != Hit::None;
    const bool keepVisible = !m_state.hasMedia || !m_state.playing || m_idle < 2.5f ||
                             hovering || m_drag != Drag::None || m_playlistOpen ||
                             m_settingsOpen || m_libraryOpen;
    ease(m_controlsAlpha, keepVisible ? 1.0f : 0.0f, 9.0f);
    m_state.controlsAlpha = m_controlsAlpha;
}

void App::renderFrame() {
    const VideoFrame frame = m_player ? m_player->videoFrame() : VideoFrame{};
    m_renderer.render(m_state, frame, m_dpi, m_ui);
}

void App::onResize(UINT width, UINT height) {
    if (m_renderer.ok()) {
        m_renderer.resize(width, height);
    }
}

D2D1_POINT_2F App::toDip(int x, int y) const {
    const float scale = 96.0f / m_dpi;
    return D2D1::Point2F(float(x) * scale, float(y) * scale);
}

void App::onMouseMove(int x, int y) {
    m_idle = 0.0f;
    m_mouseDip = toDip(x, y);

    if (m_drag == Drag::Window) {
        POINT cursor{};
        GetCursorPos(&cursor);
        SetWindowPos(m_hwnd, nullptr,
                     m_windowDragRect.left + (cursor.x - m_windowDragStart.x),
                     m_windowDragRect.top + (cursor.y - m_windowDragStart.y), 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }

    if (m_drag == Drag::Dock) {
        m_dockTarget =
            std::clamp(m_dockDragStartWidth - (m_mouseDip.x - m_dockDragStartX), 220.0f,
                       560.0f);
        m_dockWidth = m_dockTarget;
        return;
    }

    if (m_drag == Drag::External) {
        if (std::fabs(m_mouseDip.x - m_dragStartX) > 6.0f ||
            std::fabs(m_mouseDip.y - m_dragStartY) > 6.0f) {
            const std::wstring path = m_externalPath;
            m_externalPath.clear();
            m_externalIndex = -1;
            m_dragMoved = true;
            m_drag = Drag::None;
            ReleaseCapture();
            startFileDrag(m_hwnd, {path});
        }
        return;
    }

    if (m_drag == Drag::Playlist) {
        if (std::fabs(m_mouseDip.y - m_dragStartY) > 6.0f) {
            m_dragMoved = true;
        }
        m_dropRow = m_ui.playlistDropIndex(m_mouseDip.y, int(m_playlist.size()));
        return;
    }

    if (m_drag == Drag::Timeline) {
        seekTo(m_ui.timelineRatio(m_mouseDip.x));
    } else if (m_drag == Drag::Volume) {
        m_player->setVolume(double(m_ui.volumeRatio(m_mouseDip.x) * 100.0f));
    }
}

void App::onLeftDown(int x, int y) {
    m_idle = 0.0f;
    m_mouseDip = toDip(x, y);

    if (m_contextOpen) {
        const int sub = m_ui.contextSubIndexAt(m_mouseDip.x, m_mouseDip.y);
        const int top = m_ui.contextIndexAt(m_mouseDip.x, m_mouseDip.y);

        if (sub >= 0) {
            const int owner = m_ui.contextSubmenuOwner();
            if (owner >= 0 && owner < int(m_contextItems.size())) {
                const auto& children = m_contextItems[size_t(owner)].children;
                if (sub < int(children.size())) {
                    const ContextMenuItem child = children[size_t(sub)];
                    m_contextOpen = false;
                    if (child.enabled) executeContextItem(child);
                    return;
                }
            }
            m_contextOpen = false;
            return;
        }

        if (top >= 0 && top < int(m_contextItems.size())) {
            const ContextMenuItem& item = m_contextItems[size_t(top)];
            if (item.hasChildren()) {
                m_contextSubmenu = top;
                return;
            }
            m_contextOpen = false;
            if (item.enabled) executeContextItem(item);
            return;
        }

        m_contextOpen = false;
        return;
    }

    if (m_menuOpen) {
        const MenuAction action = m_ui.menuHit(m_mouseDip.x, m_mouseDip.y);
        const int index = m_menuIndex;
        m_menuOpen = false;
        if (action == MenuAction::Play) {
            playIndex(index);
        } else if (action == MenuAction::MoveUp) {
            moveSelection(-1);
        } else if (action == MenuAction::MoveDown) {
            moveSelection(1);
        } else if (action == MenuAction::Remove) {
            removeSelected();
        } else if (action == MenuAction::SelectAll) {
            selectAll();
        } else if (action == MenuAction::ClearSelection) {
            clearSelection();
        } else if (action == MenuAction::Reveal) {
            revealInExplorer(index);
        } else if (action == MenuAction::ClearAll) {
            closeMedia();
        }
        return;
    }

    if (m_settingsOpen) {
        const SettingsAction action = m_ui.settingsHit(m_mouseDip.x, m_mouseDip.y);
        if (action != SettingsAction::None) {
            handleSettingsAction(action);
            return;
        }
        if (!m_ui.settingsContains(m_mouseDip.x, m_mouseDip.y)) {
            toggleSettings();
        }
        return;
    }

    if (!m_fullscreen) {
        switch (m_ui.titleButtonAt(m_mouseDip.x, m_mouseDip.y)) {
            case TitleButton::Minimize:
                ShowWindow(m_hwnd, SW_MINIMIZE);
                return;
            case TitleButton::Maximize:
                toggleMaximize();
                return;
            case TitleButton::Close:
                PostMessageW(m_hwnd, WM_CLOSE, 0, 0);
                return;
            case TitleButton::None:
                break;
        }
    }

    if (!m_fullscreen && m_mouseDip.y < m_ui.titleBarHeight()) {
        if (IsZoomed(m_hwnd)) {
            RECT maximized{};
            GetWindowRect(m_hwnd, &maximized);
            POINT cursor{};
            GetCursorPos(&cursor);
            const double ratio =
                double(cursor.x - maximized.left) / double(maximized.right - maximized.left);

            ShowWindow(m_hwnd, SW_RESTORE);

            RECT restored{};
            GetWindowRect(m_hwnd, &restored);
            const int width = restored.right - restored.left;
            SetWindowPos(m_hwnd, nullptr, cursor.x - int(width * ratio), cursor.y - 16, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }

        m_drag = Drag::Window;
        GetCursorPos(&m_windowDragStart);
        GetWindowRect(m_hwnd, &m_windowDragRect);
        return;
    }

    if (m_ui.dockSplitterAt(m_mouseDip.x, m_mouseDip.y)) {
        m_drag = Drag::Dock;
        m_dockDragStartX = m_mouseDip.x;
        m_dockDragStartWidth = m_dockTarget;
        return;
    }

    if (GetKeyState(VK_CONTROL) & 0x8000) {
        std::wstring path;
        int externalIndex = -1;
        if (m_libraryOpen) {
            const int index =
                m_ui.libraryIndexAt(m_mouseDip.x, m_mouseDip.y, int(m_library.size()));
            if (index >= 0 && index < int(m_library.size())) {
                path = m_library[size_t(index)];
            }
        } else if (m_playlistOpen) {
            const int index = m_ui.playlistIndexAt(m_mouseDip.x, m_mouseDip.y);
            if (index >= 0 && index < int(m_playlist.size())) {
                path = m_playlist[size_t(index)];
                externalIndex = index;
            }
        }

        if (!path.empty()) {
            m_drag = Drag::External;
            m_externalPath = std::move(path);
            m_externalIndex = externalIndex;
            m_dragStartX = m_mouseDip.x;
            m_dragStartY = m_mouseDip.y;
            m_dragMoved = false;
            return;
        }
    }

    if (m_libraryOpen) {
        const int index =
            m_ui.libraryIndexAt(m_mouseDip.x, m_mouseDip.y, int(m_library.size()));
        if (index >= 0) {
            playIndex(index);
            m_libraryOpen = false;
            return;
        }
        if (m_ui.hitTest(m_mouseDip.x, m_mouseDip.y) == Hit::None) {
            return;
        }
    }

    if (m_playlistOpen) {
        const int row = m_ui.playlistIndexAt(m_mouseDip.x, m_mouseDip.y);
        if (row >= 0 && row < int(m_playlist.size())) {
            if (GetKeyState(VK_SHIFT) & 0x8000) {
                if (m_selectionAnchor < 0) m_selectionAnchor = row;
                selectRange(m_selectionAnchor, row);
                return;
            }

            if (!isSelected(m_playlist[size_t(row)]) || m_selection.size() <= 1) {
                selectOnly(row);
            }
            m_selectionAnchor = row;

            m_drag = Drag::Playlist;
            m_dragRow = row;
            m_dropRow = row;
            m_dragStartY = m_mouseDip.y;
            m_dragMoved = false;
            return;
        }
    }

    switch (m_ui.hitTest(m_mouseDip.x, m_mouseDip.y)) {
        case Hit::PlayPause:
            resumeOrPlay();
            break;
        case Hit::Prev:
            prevTrack();
            break;
        case Hit::SeekBack:
            seekRelative(-10.0);
            break;
        case Hit::SeekForward:
            seekRelative(10.0);
            break;
        case Hit::Next:
            nextTrack();
            break;
        case Hit::Stop:
            stopPlayback();
            break;
        case Hit::Timeline:
            m_drag = Drag::Timeline;
            seekTo(m_ui.timelineRatio(m_mouseDip.x));
            break;
        case Hit::Mute:
            m_player->setMuted(!m_player->snapshot().muted);
            break;
        case Hit::Volume:
            m_drag = Drag::Volume;
            m_player->setVolume(double(m_ui.volumeRatio(m_mouseDip.x) * 100.0f));
            break;
        case Hit::Fullscreen:
            toggleFullscreen();
            break;
        case Hit::Playlist:
            togglePlaylist();
            break;
        case Hit::Settings:
            toggleSettings();
            break;
        case Hit::None:
            break;
    }
}

void App::onLeftUp(int x, int y) {
    (void)x;
    (void)y;

    if (m_drag == Drag::Window) {
        m_drag = Drag::None;
        return;
    }

    if (m_drag == Drag::Dock) {
        m_config.dockWidth = int(m_dockTarget + 0.5f);
        m_config.save();
        m_drag = Drag::None;
        return;
    }

    if (m_drag == Drag::External) {
        const int index = m_externalIndex;
        m_externalPath.clear();
        m_externalIndex = -1;
        m_drag = Drag::None;
        if (!m_dragMoved && index >= 0) {
            toggleSelection(index);
            m_selectionAnchor = index;
        }
        m_dragMoved = false;
        return;
    }

    if (m_drag == Drag::Playlist) {
        if (m_dragMoved && m_dragRow >= 0 && m_dropRow >= 0) {
            if (m_selection.size() > 1 && m_dragRow < int(m_playlist.size()) &&
                isSelected(m_playlist[size_t(m_dragRow)])) {
                moveSelectionTo(m_dropRow);
            } else {
                movePlaylistItem(m_dragRow, m_dropRow);
            }
        } else if (m_dragRow >= 0) {
            selectOnly(m_dragRow);
        }
        m_dragRow = -1;
        m_dropRow = -1;
        m_dragMoved = false;
    }

    m_drag = Drag::None;
}

void App::onWheel(int delta) {
    if (!m_player) return;

    if (m_libraryOpen && m_ui.hitTest(m_mouseDip.x, m_mouseDip.y) == Hit::None) {
        m_libraryScroll =
            std::clamp(m_libraryScroll - float(delta) / float(WHEEL_DELTA) * 96.0f, 0.0f,
                       m_ui.libraryMaxScroll(int(m_library.size())));
        return;
    }

    if (m_playlistOpen && m_ui.playlistIndexAt(m_mouseDip.x, m_mouseDip.y) >= 0) {
        m_playlistScroll =
            std::clamp(m_playlistScroll - float(delta) / float(WHEEL_DELTA) * 64.0f, 0.0f,
                       m_ui.playlistMaxScroll(int(m_playlist.size())));
        return;
    }

    PlayerSnapshot snap = m_player->snapshot();
    const double volume = std::clamp(snap.volume + (delta > 0 ? 5.0 : -5.0), 0.0, 100.0);
    m_player->setVolume(volume);
    if (volume > 0.0 && snap.muted) {
        m_player->setMuted(false);
    }
}

void App::seekRelative(double delta) {
    if (!m_player) return;

    double target = m_state.position + delta;
    if (m_state.duration > 0.0) {
        target = std::clamp(target, 0.0, m_state.duration);
    } else {
        target = std::max(0.0, target);
    }

    m_player->seek(target);
    m_state.position = target;
}

void App::resumeOrPlay() {
    if (!m_player) return;

    if (m_state.hasMedia) {
        m_player->togglePause();
        return;
    }

    if (m_playlistIndex >= 0 && m_playlistIndex < int(m_playlist.size())) {
        playIndex(m_playlistIndex);
    } else if (!m_playlist.empty()) {
        playIndex(0);
    }
}

void App::stopPlayback() {
    if (!m_player) return;

    saveResume();
    m_player->stop();
    m_renderer.clearVideo();

    m_state.hasMedia = false;
    m_state.playing = false;
    m_state.position = 0.0;
    m_state.duration = 0.0;
    m_state.decoder.clear();
    m_state.title.clear();
    m_idle = 0.0f;
}

void App::toggleMute() {
    if (!m_player) return;
    const bool muted = !m_player->snapshot().muted;
    m_player->setMuted(muted);
    showToast(muted ? L"静音" : L"取消静音");
}

void App::closeMedia() {
    stopPlayback();
    m_playlist.clear();
    m_playlistIndex = -1;
    clearSelection();
    m_currentPath.clear();
    m_library.clear();
    m_state.title.clear();
    savePlaylist();
}

std::wstring App::speedLabel() const {
    wchar_t buffer[32]{};
    swprintf_s(buffer, 32, L"%.2fx", m_state.speed);
    return buffer;
}

void App::cycleSpeed(int direction) {
    if (!m_player) return;

    static const double speeds[] = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};
    constexpr int count = int(sizeof(speeds) / sizeof(speeds[0]));

    int index = 2;
    double best = 1e9;
    for (int i = 0; i < count; ++i) {
        const double diff = std::fabs(speeds[i] - m_state.speed);
        if (diff < best) {
            best = diff;
            index = i;
        }
    }

    index = (index + direction + count) % count;
    m_player->setSpeed(speeds[index]);

    wchar_t buffer[32]{};
    swprintf_s(buffer, 32, L"速度 %.2fx", speeds[index]);
    showToast(buffer);
}

void App::showToast(const std::wstring& text) {
    m_toastText = text;
    m_toastTimer = 2.2f;
}

std::wstring App::screenshotPath() const {
    PWSTR pictures = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pictures)) &&
        pictures) {
        folder = pictures;
        CoTaskMemFree(pictures);
    }

    if (folder.empty()) {
        wchar_t buffer[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"USERPROFILE", buffer, MAX_PATH) > 0) {
            folder = std::wstring(buffer) + L"\\Pictures";
        } else {
            folder = L".";
        }
    }

    folder += L"\\ZuraPlayer";
    CreateDirectoryW(folder.c_str(), nullptr);

    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t name[64]{};
    swprintf_s(name, 64, L"ZuraPlayer_%04d%02d%02d_%02d%02d%02d.png", time.wYear,
               time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond);
    return folder + L"\\" + name;
}

void App::takeScreenshot() {
    if (!m_player || !m_state.hasMedia) {
        showToast(L"当前没有可截图的画面");
        return;
    }

    const std::wstring path = screenshotPath();
    showToast(m_player->screenshot(path) ? L"已保存截图" : L"截图失败");
}

void App::adjustSubtitleDelay(double delta) {
    if (!m_player) return;

    m_subtitleDelay = std::clamp(m_subtitleDelay + delta, -10.0, 10.0);
    m_player->setSubtitleDelay(m_subtitleDelay);

    wchar_t buffer[64]{};
    swprintf_s(buffer, 64, L"字幕延迟 %+.1f 秒", m_subtitleDelay);
    showToast(buffer);
}

void App::adjustAudioDelay(double delta) {
    if (!m_player) return;

    m_audioDelay = std::clamp(m_audioDelay + delta, -10.0, 10.0);
    m_player->setAudioDelay(m_audioDelay);

    wchar_t buffer[64]{};
    swprintf_s(buffer, 64, L"音轨延迟 %+.1f 秒", m_audioDelay);
    showToast(buffer);
}

void App::resetDelays() {
    if (!m_player) return;

    m_subtitleDelay = 0.0;
    m_audioDelay = 0.0;
    m_player->setSubtitleDelay(0.0);
    m_player->setAudioDelay(0.0);
    showToast(L"字幕 / 音轨延迟已重置");
}

void App::buildContextMenu(float x, float y) {
    m_contextItems.clear();

    auto leaf = [](std::wstring label, ContextAction action, bool enabled = true,
                   bool checked = false, int id = -1, bool separator = false) {
        ContextMenuItem item;
        item.label = std::move(label);
        item.action = action;
        item.enabled = enabled;
        item.checked = checked;
        item.id = id;
        item.separatorBefore = separator;
        return item;
    };

    auto node = [](std::wstring label, std::vector<ContextMenuItem> children,
                   bool separator = false) {
        ContextMenuItem item;
        item.label = std::move(label);
        item.action = ContextAction::None;
        item.enabled = true;
        item.separatorBefore = separator;
        item.children = std::move(children);
        return item;
    };

    const bool hasMedia = m_state.hasMedia;

    std::vector<ContextMenuItem> openItems;
    openItems.push_back(leaf(L"打开文件…", ContextAction::OpenFile));
    openItems.push_back(leaf(L"打开文件夹…", ContextAction::OpenFolder));
    m_contextItems.push_back(node(L"打开", std::move(openItems)));

    std::vector<ContextMenuItem> playItems;
    playItems.push_back(leaf(m_state.playing ? L"暂停" : L"播放", ContextAction::PlayPause,
                             hasMedia || !m_playlist.empty()));
    playItems.push_back(leaf(L"中止", ContextAction::Stop, hasMedia, false, -1, true));
    playItems.push_back(leaf(L"上一集", ContextAction::Prev, m_playlistIndex > 0));
    playItems.push_back(
        leaf(L"下一集", ContextAction::Next,
             m_playlistIndex + 1 < int(m_playlist.size()) || m_loopPlaylist));
    playItems.push_back(
        leaf(L"循环播放", ContextAction::LoopToggle, true, m_loopPlaylist, -1, true));
    playItems.push_back(leaf(L"随机播放", ContextAction::ShuffleToggle, true, m_shuffle));
    m_contextItems.push_back(node(L"播放", std::move(playItems)));

    std::vector<ContextMenuItem> speedItems;
    static const double kSpeeds[] = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};
    static const wchar_t* const kSpeedLabels[] = {L"0.50x", L"0.75x", L"1.00x",
                                                  L"1.25x", L"1.50x", L"2.00x"};
    for (int i = 0; i < int(sizeof(kSpeeds) / sizeof(kSpeeds[0])); ++i) {
        speedItems.push_back(leaf(kSpeedLabels[i], ContextAction::SetSpeed, hasMedia,
                                  std::fabs(m_state.speed - kSpeeds[i]) < 0.01, i));
    }
    m_contextItems.push_back(node(L"速度", std::move(speedItems)));

    std::vector<ContextMenuItem> videoItems;
    videoItems.push_back(leaf(L"比例：自动", ContextAction::Aspect, hasMedia, m_aspect == 0, 0));
    videoItems.push_back(leaf(L"比例：16:9", ContextAction::Aspect, hasMedia, m_aspect == 1, 1));
    videoItems.push_back(leaf(L"比例：4:3", ContextAction::Aspect, hasMedia, m_aspect == 2, 2));
    videoItems.push_back(
        leaf(L"旋转 90°", ContextAction::Rotate, hasMedia, false, -1, true));
    videoItems.push_back(
        leaf(L"窗口置顶", ContextAction::AlwaysOnTop, true, m_alwaysOnTop));
    m_contextItems.push_back(node(L"画面", std::move(videoItems)));

    std::vector<ContextMenuItem> audioItems;
    if (m_player) {
        for (const auto& track : m_player->audioTracks()) {
            audioItems.push_back(leaf(track.title, ContextAction::SelectAudio, true,
                                      track.selected, track.id));
        }
    }
    if (audioItems.empty()) {
        audioItems.push_back(leaf(L"无音轨", ContextAction::None, false));
    }
    m_contextItems.push_back(node(L"音轨", std::move(audioItems)));

    std::vector<ContextMenuItem> subtitleItems;
    subtitleItems.push_back(
        leaf(L"显示字幕", ContextAction::SubtitleToggle, true, m_subtitlesVisible));
    subtitleItems.push_back(
        leaf(L"加载字幕…", ContextAction::LoadSubtitle, true, false, -1, true));
    subtitleItems.push_back(
        leaf(L"延迟 -0.1s", ContextAction::SubtitleDelayDown, hasMedia, false, -1, true));
    subtitleItems.push_back(
        leaf(L"延迟 +0.1s", ContextAction::SubtitleDelayUp, hasMedia));
    subtitleItems.push_back(leaf(L"重置延迟", ContextAction::ResetDelays, hasMedia));
    if (m_player) {
        bool first = true;
        for (const auto& track : m_player->subtitleTracks()) {
            subtitleItems.push_back(leaf(track.title, ContextAction::SelectSubtitle, true,
                                         track.selected, track.id, first));
            first = false;
        }
    }
    m_contextItems.push_back(node(L"字幕", std::move(subtitleItems)));

    m_contextItems.push_back(leaf(L"截图", ContextAction::Screenshot, hasMedia));
    m_contextItems.push_back(leaf(L"媒体库", ContextAction::Library));
    m_contextItems.push_back(leaf(L"全屏", ContextAction::Fullscreen, true, false, -1, true));
    m_contextItems.push_back(leaf(L"设置…", ContextAction::Settings));
    m_contextItems.push_back(leaf(L"退出", ContextAction::Exit, true, false, -1, true));

    m_contextX = x;
    m_contextY = y;
    m_contextOpen = true;
    m_contextSubmenu = -1;
    m_contextSubHover = -1;
}

void App::executeContextItem(const ContextMenuItem& item) {
    switch (item.action) {
        case ContextAction::SetSpeed:
            setSpeedIndex(item.id);
            break;
        case ContextAction::SelectAudio:
            if (m_player) m_player->selectAudioTrack(item.id);
            break;
        case ContextAction::SelectSubtitle:
            if (m_player) m_player->selectSubtitleTrack(item.id);
            break;
        case ContextAction::Aspect:
            setAspect(item.id);
            break;
        case ContextAction::Rotate:
            cycleRotation();
            break;
        case ContextAction::AlwaysOnTop:
            toggleAlwaysOnTop();
            break;
        case ContextAction::LoopToggle:
            m_loopPlaylist = !m_loopPlaylist;
            showToast(m_loopPlaylist ? L"循环播放：开" : L"循环播放：关");
            break;
        case ContextAction::ShuffleToggle:
            m_shuffle = !m_shuffle;
            showToast(m_shuffle ? L"随机播放：开" : L"随机播放：关");
            break;
        case ContextAction::SubtitleToggle:
            toggleSubtitles();
            break;
        case ContextAction::LoadSubtitle:
            loadSubtitleDialog();
            break;
        case ContextAction::SubtitleDelayDown:
            adjustSubtitleDelay(-0.1);
            break;
        case ContextAction::SubtitleDelayUp:
            adjustSubtitleDelay(0.1);
            break;
        default:
            handleContextAction(item.action);
            break;
    }
}

void App::setSpeedIndex(int index) {
    static const double kSpeeds[] = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};
    constexpr int count = int(sizeof(kSpeeds) / sizeof(kSpeeds[0]));

    index = std::clamp(index, 0, count - 1);
    if (m_player) m_player->setSpeed(kSpeeds[index]);

    wchar_t buffer[32]{};
    swprintf_s(buffer, 32, L"速度 %.2fx", kSpeeds[index]);
    showToast(buffer);
}

void App::setAspect(int mode) {
    static const wchar_t* const kSpecs[] = {L"no", L"16:9", L"4:3"};
    static const wchar_t* const kLabels[] = {L"比例：自动", L"比例：16:9", L"比例：4:3"};

    m_aspect = std::clamp(mode, 0, 2);
    if (m_player) m_player->setAspectOverride(kSpecs[m_aspect]);
    showToast(kLabels[m_aspect]);
}

void App::cycleRotation() {
    m_rotation = (m_rotation + 90) % 360;
    if (m_player) m_player->setRotation(m_rotation);

    wchar_t buffer[32]{};
    swprintf_s(buffer, 32, L"旋转 %d°", m_rotation);
    showToast(buffer);
}

void App::toggleAlwaysOnTop() {
    m_alwaysOnTop = !m_alwaysOnTop;
    SetWindowPos(m_hwnd, m_alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    showToast(m_alwaysOnTop ? L"窗口置顶：开" : L"窗口置顶：关");
}

void App::loadSubtitleDialog() {
    if (!m_player) return;

    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog)))) {
        return;
    }

    COMDLG_FILTERSPEC filters[] = {
        {L"字幕文件", L"*.srt;*.ass;*.ssa;*.vtt;*.sub"},
        {L"所有文件", L"*.*"},
    };
    dialog->SetFileTypes(ARRAYSIZE(filters), filters);
    dialog->SetTitle(L"加载字幕");

    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
    }

    if (FAILED(dialog->Show(m_hwnd))) return;

    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item))) return;

    PWSTR path = nullptr;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        showToast(m_player->loadSubtitle(path) ? L"字幕已加载" : L"字幕加载失败");
        CoTaskMemFree(path);
    }
}

void App::handleContextAction(ContextAction action) {
    switch (action) {
        case ContextAction::PlayPause:
            resumeOrPlay();
            break;
        case ContextAction::Stop:
            stopPlayback();
            break;
        case ContextAction::Prev:
            prevTrack();
            break;
        case ContextAction::Next:
            nextTrack();
            break;
        case ContextAction::OpenFile:
            openFileDialog();
            break;
        case ContextAction::OpenFolder:
            openFolderDialog();
            break;
        case ContextAction::Library:
            toggleLibrary();
            break;
        case ContextAction::Speed:
            cycleSpeed(1);
            break;
        case ContextAction::Audio:
            cycleAudio();
            break;
        case ContextAction::Subtitle:
            cycleSubtitle();
            break;
        case ContextAction::Screenshot:
            takeScreenshot();
            break;
        case ContextAction::ResetDelays:
            resetDelays();
            break;
        case ContextAction::Fullscreen:
            toggleFullscreen();
            break;
        case ContextAction::Settings:
            toggleSettings();
            break;
        case ContextAction::Exit:
            PostMessageW(m_hwnd, WM_CLOSE, 0, 0);
            break;
        case ContextAction::None:
            break;
    }
}

void App::tooltipFor(Hit hit, std::wstring& label, std::wstring& shortcut) const {
    switch (hit) {
        case Hit::PlayPause:
            label = L"播放 / 暂停";
            shortcut = L"空格";
            break;
        case Hit::Prev:
            label = L"上一集";
            shortcut = L"PageUp";
            break;
        case Hit::SeekBack:
            label = L"后退 10 秒";
            shortcut = L"←";
            break;
        case Hit::SeekForward:
            label = L"前进 10 秒";
            shortcut = L"→";
            break;
        case Hit::Next:
            label = L"下一集";
            shortcut = L"PageDown";
            break;
        case Hit::Stop:
            label = L"中止";
            shortcut = L"X";
            break;
        case Hit::Timeline:
            label = L"点击 / 拖动定位";
            shortcut = L"← / →";
            break;
        case Hit::Volume:
            label = L"音量";
            shortcut = L"↑ / ↓";
            break;
        case Hit::Mute:
            label = L"静音";
            shortcut = L"Ctrl+M";
            break;
        case Hit::Fullscreen:
            label = L"全屏";
            shortcut = L"F11";
            break;
        case Hit::Playlist:
            label = L"播放列表";
            shortcut = L"L";
            break;
        case Hit::Settings:
            label = L"设置";
            shortcut = L"Ctrl+,";
            break;
        default:
            break;
    }
}

void App::tooltipForTitle(TitleButton button, std::wstring& label,
                          std::wstring& shortcut) const {
    switch (button) {
        case TitleButton::Minimize:
            label = L"最小化";
            break;
        case TitleButton::Maximize:
            label = L"最大化 / 还原";
            break;
        case TitleButton::Close:
            label = L"关闭";
            shortcut = L"Alt+F4";
            break;
        default:
            break;
    }
}

void App::revealInExplorer(int index) {
    if (index < 0 || index >= int(m_playlist.size())) return;

    const std::wstring arguments = L"/select,\"" + m_playlist[size_t(index)] + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", arguments.c_str(), nullptr,
                  SW_SHOWNORMAL);
}

bool App::isSelected(const std::wstring& path) const {
    if (path.empty()) return false;
    for (const auto& selected : m_selection) {
        if (lstrcmpiW(selected.c_str(), path.c_str()) == 0) return true;
    }
    return false;
}

void App::clearSelection() {
    m_selection.clear();
    m_selectionAnchor = -1;
}

void App::selectOnly(int index) {
    clearSelection();
    if (index >= 0 && index < int(m_playlist.size())) {
        m_selection.push_back(m_playlist[size_t(index)]);
        m_selectionAnchor = index;
    }
}

void App::toggleSelection(int index) {
    if (index < 0 || index >= int(m_playlist.size())) return;

    const std::wstring& path = m_playlist[size_t(index)];
    for (auto it = m_selection.begin(); it != m_selection.end(); ++it) {
        if (lstrcmpiW(it->c_str(), path.c_str()) == 0) {
            m_selection.erase(it);
            return;
        }
    }
    m_selection.push_back(path);
}

void App::selectRange(int from, int to) {
    if (m_playlist.empty()) return;

    int first = std::clamp(from, 0, int(m_playlist.size()) - 1);
    int last = std::clamp(to, 0, int(m_playlist.size()) - 1);
    if (first > last) std::swap(first, last);

    m_selection.clear();
    for (int i = first; i <= last; ++i) {
        m_selection.push_back(m_playlist[size_t(i)]);
    }
}

void App::selectAll() {
    m_selection = m_playlist;
    m_selectionAnchor = m_playlist.empty() ? -1 : 0;
}

void App::moveSelection(int delta) {
    if (m_selection.empty() || delta == 0) return;

    const int count = int(m_playlist.size());
    if (delta < 0) {
        for (int i = 0; i < count; ++i) {
            if (isSelected(m_playlist[size_t(i)]) && i > 0 &&
                !isSelected(m_playlist[size_t(i - 1)])) {
                std::swap(m_playlist[size_t(i - 1)], m_playlist[size_t(i)]);
            }
        }
    } else {
        for (int i = count - 1; i >= 0; --i) {
            if (isSelected(m_playlist[size_t(i)]) && i + 1 < count &&
                !isSelected(m_playlist[size_t(i + 1)])) {
                std::swap(m_playlist[size_t(i)], m_playlist[size_t(i + 1)]);
            }
        }
    }

    m_playlistIndex = -1;
    if (!m_currentPath.empty()) {
        for (int i = 0; i < count; ++i) {
            if (lstrcmpiW(m_playlist[size_t(i)].c_str(), m_currentPath.c_str()) == 0) {
                m_playlistIndex = i;
                break;
            }
        }
    }
}

void App::moveSelectionTo(int dropIndex) {
    if (m_selection.empty()) return;

    std::vector<std::wstring> selected;
    std::vector<std::wstring> remaining;
    int removedBefore = 0;

    for (int i = 0; i < int(m_playlist.size()); ++i) {
        if (isSelected(m_playlist[size_t(i)])) {
            selected.push_back(m_playlist[size_t(i)]);
            if (i < dropIndex) ++removedBefore;
        } else {
            remaining.push_back(m_playlist[size_t(i)]);
        }
    }
    if (selected.empty()) return;

    const int position = std::clamp(dropIndex - removedBefore, 0, int(remaining.size()));
    remaining.insert(remaining.begin() + position, selected.begin(), selected.end());
    m_playlist = std::move(remaining);

    m_playlistIndex = -1;
    if (!m_currentPath.empty()) {
        for (int i = 0; i < int(m_playlist.size()); ++i) {
            if (lstrcmpiW(m_playlist[size_t(i)].c_str(), m_currentPath.c_str()) == 0) {
                m_playlistIndex = i;
                break;
            }
        }
    }

    m_playlistScroll =
        std::clamp(m_playlistScroll, 0.0f, m_ui.playlistMaxScroll(int(m_playlist.size())));
}

void App::removeSelected() {
    if (m_selection.empty()) {
        int index = m_state.playlistHover;
        if (index < 0 || index >= int(m_playlist.size())) index = m_playlistIndex;
        if (index >= 0 && index < int(m_playlist.size())) {
            m_selection.push_back(m_playlist[size_t(index)]);
        }
    }
    if (m_selection.empty()) return;

    const bool currentRemoved = isSelected(m_currentPath);
    int firstRemoved = -1;
    std::vector<std::wstring> remaining;

    for (int i = 0; i < int(m_playlist.size()); ++i) {
        if (isSelected(m_playlist[size_t(i)])) {
            if (firstRemoved < 0) firstRemoved = i;
        } else {
            remaining.push_back(m_playlist[size_t(i)]);
        }
    }

    m_playlist = std::move(remaining);
    clearSelection();

    if (m_playlist.empty()) {
        m_playlistIndex = -1;
        m_currentPath.clear();
        if (m_player) m_player->pause();
        m_state.hasMedia = false;
        m_playlistOpen = false;
        return;
    }

    if (currentRemoved) {
        const int next = std::clamp(firstRemoved, 0, int(m_playlist.size()) - 1);
        playIndex(next);
    } else {
        m_playlistIndex = -1;
        if (!m_currentPath.empty()) {
            for (int i = 0; i < int(m_playlist.size()); ++i) {
                if (lstrcmpiW(m_playlist[size_t(i)].c_str(), m_currentPath.c_str()) == 0) {
                    m_playlistIndex = i;
                    break;
                }
            }
        }
    }

    m_playlistScroll =
        std::clamp(m_playlistScroll, 0.0f, m_ui.playlistMaxScroll(int(m_playlist.size())));
}

void App::onKeyDown(WPARAM key) {
    if (!m_player) return;

    if (key >= '0' && key <= '9' && m_state.duration > 0.0) {
        m_player->seek(m_state.duration * double(key - '0') / 10.0);
        return;
    }

    if (GetKeyState(VK_CONTROL) & 0x8000) {
        if (key == 'A' && m_playlistOpen) {
            selectAll();
            return;
        }
        if (key == VK_UP && m_playlistOpen) {
            moveSelection(-1);
            return;
        }
        if (key == VK_DOWN && m_playlistOpen) {
            moveSelection(1);
            return;
        }
        if (key == VK_LEFT) {
            seekRelative(-30.0);
            return;
        }
        if (key == VK_RIGHT) {
            seekRelative(30.0);
            return;
        }
        if (key == 'M') {
            toggleMute();
            return;
        }
        if (key == 'W') {
            closeMedia();
            return;
        }
        if (key == 'Q') {
            PostMessageW(m_hwnd, WM_CLOSE, 0, 0);
            return;
        }
    }

    switch (key) {
        case VK_SPACE:
            resumeOrPlay();
            break;
        case 'X':
        case VK_BACK:
            stopPlayback();
            break;
        case VK_PRIOR:
            prevTrack();
            break;
        case VK_NEXT:
            nextTrack();
            break;
        case VK_LEFT:
            seekTo(std::clamp(float((m_state.position - 5.0) / std::max(m_state.duration, 0.001)),
                              0.0f, 1.0f));
            break;
        case VK_RIGHT:
            seekTo(std::clamp(float((m_state.position + 5.0) / std::max(m_state.duration, 0.001)),
                              0.0f, 1.0f));
            break;
        case VK_UP:
            onWheel(WHEEL_DELTA);
            break;
        case VK_DOWN:
            onWheel(-WHEEL_DELTA);
            break;
        case 'O':
            if (GetKeyState(VK_CONTROL) & 0x8000) {
                openFolderDialog();
            } else {
                openFileDialog();
            }
            break;
        case 'A':
            cycleAudio();
            break;
        case 'S':
            cycleSubtitle();
            break;
        case 'V':
            toggleSubtitles();
            break;
        case 'N':
            nextTrack();
            break;
        case 'P':
            prevTrack();
            break;
        case 'L':
            togglePlaylist();
            break;
        case VK_OEM_4:
            cycleSpeed(-1);
            break;
        case VK_OEM_6:
            cycleSpeed(1);
            break;
        case VK_OEM_5:
            m_player->setSpeed(1.0);
            break;
        case VK_HOME:
            m_player->seek(0.0);
            m_state.position = 0.0;
            break;
        case VK_END:
            if (m_state.duration > 0.0) {
                m_player->seek(m_state.duration);
                m_state.position = m_state.duration;
            }
            break;
        case VK_F11:
            toggleFullscreen();
            break;
        case VK_F2:
            takeScreenshot();
            break;
        case 'Z':
            adjustSubtitleDelay((GetKeyState(VK_SHIFT) & 0x8000) ? 0.1 : -0.1);
            break;
        case 'C':
            adjustAudioDelay((GetKeyState(VK_SHIFT) & 0x8000) ? 0.1 : -0.1);
            break;
        case 'M':
            toggleLibrary();
            break;
        case VK_DELETE:
            if (m_playlistOpen) {
                removeSelected();
            }
            break;
        case 'F':
        case VK_RETURN:
            toggleFullscreen();
            break;
        case VK_ESCAPE:
            if (m_contextOpen) {
                m_contextOpen = false;
            } else if (m_menuOpen) {
                m_menuOpen = false;
            } else if (m_libraryOpen) {
                m_libraryOpen = false;
            } else if (m_settingsOpen) {
                toggleSettings();
            } else if (m_fullscreen) {
                toggleFullscreen();
            } else if (!m_selection.empty()) {
                clearSelection();
            }
            break;
        case VK_OEM_COMMA:
            if (GetKeyState(VK_CONTROL) & 0x8000) {
                toggleSettings();
            }
            break;
        default:
            break;
    }
}

void App::onDrop(HDROP drop) {
    POINT point{};
    DragQueryPoint(drop, &point);
    const D2D1_POINT_2F dip = toDip(point.x, point.y);
    const bool ontoPlaylist = m_playlistOpen && !m_libraryOpen && !m_settingsOpen &&
                              m_ui.playlistContains(dip.x, dip.y);

    const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    std::vector<std::wstring> files;
    std::vector<std::wstring> folders;

    for (UINT i = 0; i < count; ++i) {
        wchar_t path[MAX_PATH]{};
        if (DragQueryFileW(drop, i, path, MAX_PATH) == 0) continue;

        std::error_code ec;
        if (std::filesystem::is_directory(path, ec)) {
            folders.emplace_back(path);
        } else if (isSubtitleFile(path)) {
            m_player->loadSubtitle(path);
            m_subtitlesVisible = true;
            m_player->setSubtitleVisible(true);
        } else {
            files.emplace_back(path);
        }
    }
    DragFinish(drop);

    if (ontoPlaylist) {
        std::vector<std::wstring> additions;

        if (files.size() == 1 && folders.empty()) {
            additions = findSeriesFiles(files[0]);
        } else {
            additions = files;
            for (const auto& folder : folders) {
                std::vector<std::wstring> collected;
                collectVideos(folder, collected);
                std::sort(collected.begin(), collected.end(),
                          [](const std::wstring& a, const std::wstring& b) {
                              return StrCmpLogicalW(a.c_str(), b.c_str()) < 0;
                          });
                additions.insert(additions.end(), collected.begin(), collected.end());
            }
        }

        const int insertIndex = m_ui.playlistDropIndex(dip.y, int(m_playlist.size()));
        insertIntoPlaylist(additions, insertIndex);
        return;
    }
    if (!folders.empty()) {
        scanFolder(folders[0]);
    } else if (files.size() == 1) {
        openSingleOrSeries(files[0]);
    } else if (!files.empty()) {
        openFiles(files, 0);
    }
}

bool App::isSubtitleFile(const std::wstring& path) {
    std::wstring ext = std::filesystem::path(path).extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return ext == L".srt" || ext == L".ass" || ext == L".ssa" || ext == L".vtt" ||
           ext == L".sub";
}

bool App::isVideoFile(const std::wstring& path) {
    std::wstring ext = std::filesystem::path(path).extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](wchar_t c) { return wchar_t(std::towlower(c)); });

    static const wchar_t* const kExtensions[] = {
        L".mp4", L".mkv", L".avi", L".mov", L".webm", L".flv", L".ts",
        L".m4v", L".mpg", L".mpeg", L".wmv", L".m2ts", L".rmvb", L".3gp",
    };
    for (const wchar_t* known : kExtensions) {
        if (ext == known) return true;
    }
    return false;
}

void App::cycleAudio() {
    if (!m_player) return;
    const auto tracks = m_player->audioTracks();
    if (tracks.empty()) return;

    int current = -1;
    for (int i = 0; i < int(tracks.size()); ++i) {
        if (tracks[size_t(i)].selected) current = i;
    }
    const int next = (current + 1) % int(tracks.size());
    m_player->selectAudioTrack(tracks[size_t(next)].id);
}

void App::cycleSubtitle() {
    if (!m_player) return;
    const auto tracks = m_player->subtitleTracks();

    int current = -1;
    for (int i = 0; i < int(tracks.size()); ++i) {
        if (tracks[size_t(i)].selected) current = i;
    }

    if (current + 1 < int(tracks.size())) {
        m_player->selectSubtitleTrack(tracks[size_t(current + 1)].id);
        m_subtitlesVisible = true;
        m_player->setSubtitleVisible(true);
    } else {
        m_player->selectSubtitleTrack(-1);
    }
}

void App::toggleSubtitles() {
    if (!m_player) return;
    m_subtitlesVisible = !m_subtitlesVisible;
    m_player->setSubtitleVisible(m_subtitlesVisible);
}

void App::movePlaylistItem(int from, int to) {
    if (from < 0 || from >= int(m_playlist.size())) return;
    if (to < 0) to = 0;
    if (to > int(m_playlist.size())) to = int(m_playlist.size());

    std::vector<std::wstring> items = m_playlist;
    const std::wstring current =
        (m_playlistIndex >= 0 && m_playlistIndex < int(items.size()))
            ? items[size_t(m_playlistIndex)]
            : std::wstring();

    std::wstring moving = items[size_t(from)];
    items.erase(items.begin() + from);

    int insert = to;
    if (to > from) --insert;
    insert = std::clamp(insert, 0, int(items.size()));
    items.insert(items.begin() + insert, std::move(moving));

    m_playlist = std::move(items);

    m_playlistIndex = -1;
    if (!current.empty()) {
        for (int i = 0; i < int(m_playlist.size()); ++i) {
            if (m_playlist[size_t(i)] == current) {
                m_playlistIndex = i;
                break;
            }
        }
    }

    m_playlistScroll = std::clamp(m_playlistScroll, 0.0f,
                                  m_ui.playlistMaxScroll(int(m_playlist.size())));
}

void App::removePlaylistItem(int index) {
    if (index < 0 || index >= int(m_playlist.size())) return;

    const bool wasCurrent = (index == m_playlistIndex);
    if (wasCurrent) {
        m_config.clearResume(m_playlist[size_t(index)]);
        m_config.save();
        m_currentPath.clear();
    }

    m_playlist.erase(m_playlist.begin() + index);

    if (m_playlist.empty()) {
        m_playlistIndex = -1;
        if (m_player) m_player->pause();
        m_state.hasMedia = false;
        m_playlistOpen = false;
        return;
    }

    if (wasCurrent) {
        m_playlistIndex = std::min(index, int(m_playlist.size()) - 1);
        playIndex(m_playlistIndex);
    } else if (index < m_playlistIndex) {
        --m_playlistIndex;
    }

    m_playlistScroll = std::clamp(m_playlistScroll, 0.0f,
                                  m_ui.playlistMaxScroll(int(m_playlist.size())));
}

void App::openMedia(const std::wstring& path) {
    if (!m_player) return;

    saveResume();

    double start = 0.0;
    if (m_config.resumeEnabled) {
        start = m_config.resumePosition(path);
    }

    if (!m_player->openAt(path, start)) return;
    m_currentPath = path;

    const PlayerSnapshot snap = m_player->snapshot();
    m_state.hasMedia = true;
    m_state.title = snap.title;
    m_state.duration = snap.duration;
    m_state.position = start;
    m_controlsAlpha = 1.0f;
    m_idle = 0.0f;

    m_player->play();
    applyPlayerSettings();

    m_subtitleDelay = 0.0;
    m_audioDelay = 0.0;
    m_player->setSubtitleDelay(0.0);
    m_player->setAudioDelay(0.0);

    m_aspect = 0;
    m_rotation = 0;
    m_player->setAspectOverride(L"no");
    m_player->setRotation(0);
}

void App::saveResume() {
    if (!m_config.resumeEnabled || !m_player || m_currentPath.empty()) return;

    const PlayerSnapshot snap = m_player->snapshot();
    if (snap.state == PlayState::Idle || snap.state == PlayState::Ended) return;
    if (snap.position < 3.0) return;
    if (snap.duration > 0.0 && snap.position > snap.duration - 3.0) return;

    m_config.setResumePosition(m_currentPath, snap.position);
    m_config.save();
}

void App::applyPlayerSettings() {
    if (!m_player) return;

    SubtitleStyle style;
    style.fontSize = m_config.subtitleFontSize;
    style.background = m_config.subtitleBackground;
    style.border = m_config.subtitleBorder;
    style.font = m_config.subtitleFont;
    style.color = m_config.subtitleColor;
    m_player->setSubtitleStyle(style);
}

void App::loadMedia(const std::wstring& path) {
    m_playlist.clear();
    m_playlist.push_back(path);
    m_playlistIndex = 0;
    m_playlistScroll = 0.0f;
    m_endedHandled = false;
    openMedia(path);
}

void App::openSingleOrSeries(const std::wstring& path) {
    std::vector<std::wstring> series = findSeriesFiles(path);
    if (series.empty()) {
        series.push_back(path);
    }

    int index = 0;
    for (int i = 0; i < int(series.size()); ++i) {
        if (lstrcmpiW(series[size_t(i)].c_str(), path.c_str()) == 0) {
            index = i;
            break;
        }
    }

    openFiles(series, index);
}

void App::openFiles(const std::vector<std::wstring>& files, int startIndex) {
    m_playlist.clear();
    for (const auto& file : files) {
        if (!isSubtitleFile(file)) {
            m_playlist.push_back(file);
        }
    }
    if (m_playlist.empty()) return;

    m_libraryWindow.hide();
    m_libraryOpen = false;
    clearSelection();
    m_playlistScroll = 0.0f;
    if (m_playlist.size() > 1) m_playlistOpen = true;
    playIndex(std::clamp(startIndex, 0, int(m_playlist.size()) - 1));
}

void App::playIndex(int index) {
    if (index < 0 || index >= int(m_playlist.size())) return;
    m_playlistIndex = index;
    m_endedHandled = false;
    m_playlistScroll =
        std::clamp(m_playlistScroll, 0.0f, m_ui.playlistMaxScroll(int(m_playlist.size())));
    openMedia(m_playlist[size_t(index)]);
    savePlaylist();
}

void App::nextTrack() {
    const int count = int(m_playlist.size());
    if (count == 0) return;

    if (m_shuffle && count > 1) {
        int next = m_playlistIndex;
        while (next == m_playlistIndex) {
            next = std::rand() % count;
        }
        playIndex(next);
        return;
    }

    if (m_playlistIndex + 1 < count) {
        playIndex(m_playlistIndex + 1);
    } else if (m_loopPlaylist) {
        playIndex(0);
    }
}

void App::prevTrack() {
    if (m_playlistIndex > 0) {
        playIndex(m_playlistIndex - 1);
    }
}

void App::togglePlaylist() {
    m_libraryOpen = false;
    m_playlistOpen = !m_playlistOpen;
    if (!m_playlistOpen) m_menuOpen = false;
    m_config.playlistOpen = m_playlistOpen;
    m_config.save();
    m_idle = 0.0f;
}

void App::toggleSettings() {
    m_settingsOpen = !m_settingsOpen;
    m_idle = 0.0f;
}

void App::handleSettingsAction(SettingsAction action) {
    switch (action) {
        case SettingsAction::FontDown:
        case SettingsAction::FontUp: {
            const int delta = action == SettingsAction::FontUp ? 2 : -2;
            m_config.subtitleFontSize =
                std::clamp(m_config.subtitleFontSize + delta, 20, 96);
            applyPlayerSettings();
            m_config.save();
            break;
        }
        case SettingsAction::Background:
            m_config.subtitleBackground = !m_config.subtitleBackground;
            applyPlayerSettings();
            m_config.save();
            break;
        case SettingsAction::Border:
            m_config.subtitleBorder = !m_config.subtitleBorder;
            applyPlayerSettings();
            m_config.save();
            break;
        case SettingsAction::Resume:
            m_config.resumeEnabled = !m_config.resumeEnabled;
            m_config.save();
            break;
        case SettingsAction::Hdr: {
            if (!m_renderer.hdrAvailable()) break;
            const bool next = !m_renderer.hdrEnabled();
            if (m_renderer.setHdrEnabled(next)) {
                m_config.hdrEnabled = next;
                if (m_player) {
                    m_player->setOutputFormat(next ? DXGI_FORMAT_R10G10B10A2_UNORM
                                                   : DXGI_FORMAT_B8G8R8A8_UNORM);
                }
                m_config.save();
            }
            break;
        }
        case SettingsAction::FontFamily: {
            static const wchar_t* const kFonts[] = {
                L"Microsoft YaHei UI", L"Segoe UI", L"SimHei", L"KaiTi", L"DengXian"};
            constexpr int fontCount = int(sizeof(kFonts) / sizeof(kFonts[0]));
            int current = 0;
            for (int i = 0; i < fontCount; ++i) {
                if (m_config.subtitleFont == kFonts[i]) {
                    current = i;
                    break;
                }
            }
            m_config.subtitleFont = kFonts[(current + 1) % fontCount];
            applyPlayerSettings();
            m_config.save();
            break;
        }
        case SettingsAction::Color: {
            static const unsigned kColors[] = {0xFFFFFF, 0xFFD84D, 0x7CFFB2, 0x6FE3FF,
                                               0xFF9BD2};
            constexpr int colorCount = int(sizeof(kColors) / sizeof(kColors[0]));
            int current = 0;
            for (int i = 0; i < colorCount; ++i) {
                if (m_config.subtitleColor == kColors[i]) {
                    current = i;
                    break;
                }
            }
            m_config.subtitleColor = kColors[(current + 1) % colorCount];
            applyPlayerSettings();
            m_config.save();
            break;
        }
        case SettingsAction::Association: {
            if (m_config.associationRegistered) {
                unregisterFileAssociations();
            } else {
                wchar_t path[MAX_PATH]{};
                GetModuleFileNameW(nullptr, path, MAX_PATH);
                registerFileAssociations(path);
            }
            m_config.associationRegistered = areFileAssociationsRegistered();
            m_config.save();
            break;
        }
        case SettingsAction::Close:
            toggleSettings();
            break;
        case SettingsAction::None:
            break;
    }
}

void App::openFileDialog() {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog)))) {
        return;
    }

    COMDLG_FILTERSPEC filters[] = {
        {L"视频文件", L"*.mp4;*.mkv;*.avi;*.mov;*.webm;*.flv;*.ts;*.m4v;*.mpg;*.wmv"},
        {L"所有文件", L"*.*"},
    };
    dialog->SetFileTypes(ARRAYSIZE(filters), filters);
    dialog->SetTitle(L"打开视频");

    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST |
                           FOS_ALLOWMULTISELECT);
    }

    if (FAILED(dialog->Show(m_hwnd))) return;

    ComPtr<IShellItemArray> results;
    if (FAILED(dialog->GetResults(&results))) return;

    DWORD count = 0;
    if (FAILED(results->GetCount(&count)) || count == 0) return;

    std::vector<std::wstring> files;
    files.reserve(count);
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        if (FAILED(results->GetItemAt(i, &item))) continue;

        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            files.emplace_back(path);
            CoTaskMemFree(path);
        }
    }

    if (files.size() == 1) {
        openSingleOrSeries(files[0]);
    } else if (!files.empty()) {
        openFiles(files, 0);
    }
}

void App::openFolderDialog() {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog)))) {
        return;
    }

    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM |
                           FOS_PATHMUSTEXIST);
    }
    dialog->SetTitle(L"打开文件夹");

    if (FAILED(dialog->Show(m_hwnd))) return;

    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item))) return;

    PWSTR path = nullptr;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        scanFolder(path);
        CoTaskMemFree(path);
    }
}

void App::collectVideos(const std::wstring& folder, std::vector<std::wstring>& out) const {
    std::error_code ec;
    std::filesystem::recursive_directory_iterator it(folder, ec);
    const std::filesystem::recursive_directory_iterator end;

    while (!ec && it != end && out.size() < 5000) {
        std::error_code entryEc;
        if (it->is_regular_file(entryEc) && isVideoFile(it->path().wstring())) {
            out.push_back(it->path().wstring());
        }
        it.increment(ec);
    }
}

void App::scanFolder(const std::wstring& folder) {
    std::vector<std::wstring> files;
    collectVideos(folder, files);

    if (files.empty()) return;

    std::sort(files.begin(), files.end(),
              [](const std::wstring& a, const std::wstring& b) {
                  return StrCmpLogicalW(a.c_str(), b.c_str()) < 0;
              });

    // Folder drops/open default to "playlist + play first"; the cover wall is
    // only shown explicitly (M / context menu).
    m_library = files;
    openFiles(files, 0);
}

void App::insertIntoPlaylist(const std::vector<std::wstring>& files, int index) {
    if (!m_player) return;

    std::vector<std::wstring> additions;
    for (const auto& file : files) {
        if (isSubtitleFile(file)) continue;

        bool exists = false;
        for (const auto& existing : m_playlist) {
            if (lstrcmpiW(existing.c_str(), file.c_str()) == 0) {
                exists = true;
                break;
            }
        }
        if (exists) continue;

        bool duplicated = false;
        for (const auto& added : additions) {
            if (lstrcmpiW(added.c_str(), file.c_str()) == 0) {
                duplicated = true;
                break;
            }
        }
        if (duplicated) continue;

        additions.push_back(file);
    }

    if (additions.empty()) return;

    const int position = std::clamp(index, 0, int(m_playlist.size()));
    const std::wstring current = m_currentPath;

    m_playlist.insert(m_playlist.begin() + position, additions.begin(), additions.end());

    m_playlistIndex = -1;
    if (!current.empty()) {
        for (int i = 0; i < int(m_playlist.size()); ++i) {
            if (lstrcmpiW(m_playlist[size_t(i)].c_str(), current.c_str()) == 0) {
                m_playlistIndex = i;
                break;
            }
        }
    }

    m_playlistOpen = true;
    m_config.playlistOpen = true;
    m_config.save();

    if (m_playlistIndex < 0) {
        playIndex(position);
    }

    m_playlistScroll =
        std::clamp(m_playlistScroll, 0.0f, m_ui.playlistMaxScroll(int(m_playlist.size())));
    m_idle = 0.0f;
}

void App::openLibrary(const std::vector<std::wstring>& files) {
    std::vector<std::wstring> videos;
    videos.reserve(files.size());
    for (const auto& file : files) {
        if (!isSubtitleFile(file)) videos.push_back(file);
    }
    if (videos.empty()) return;

    m_library = videos;
    m_playlist = videos;
    m_playlistIndex = -1;
    m_libraryScroll = 0.0f;
    m_idle = 0.0f;
    clearSelection();

    m_libraryWindow.show(m_library);
    savePlaylist();
}

void App::toggleLibrary() {
    if (m_library.empty()) {
        m_library = m_playlist;
    }
    if (m_library.empty()) return;

    m_libraryWindow.toggle(m_library);
    m_idle = 0.0f;
}

void App::updateThumbnails() {
    if (m_library.empty()) return;

    int first = 0;
    int last = -1;
    m_ui.libraryVisibleRange(int(m_library.size()), first, last);

    for (int i = first; i <= last && i < int(m_library.size()); ++i) {
        m_thumbnails.request(m_library[size_t(i)], 320, 180);
    }

    int taken = 0;
    for (int i = first; i <= last && i < int(m_library.size()) && taken < 4; ++i) {
        Thumbnail thumbnail;
        if (m_thumbnails.take(m_library[size_t(i)], thumbnail) && thumbnail.width > 0) {
            m_ui.pushThumbnail(m_library[size_t(i)], thumbnail.width, thumbnail.height,
                               thumbnail.bgra.data(), thumbnail.width * 4);
            ++taken;
        }
    }
}

void App::toggleMaximize() {
    ShowWindow(m_hwnd, IsZoomed(m_hwnd) ? SW_RESTORE : SW_MAXIMIZE);
}

void App::toggleFullscreen() {    if (!m_fullscreen) {
        GetWindowRect(m_hwnd, &m_savedRect);
        m_savedStyle = GetWindowLongPtrW(m_hwnd, GWL_STYLE);

        MONITORINFO info{};
        info.cbSize = sizeof(info);
        GetMonitorInfoW(MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST), &info);

        SetWindowLongPtrW(m_hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(m_hwnd, HWND_TOP, info.rcMonitor.left, info.rcMonitor.top,
                     info.rcMonitor.right - info.rcMonitor.left,
                     info.rcMonitor.bottom - info.rcMonitor.top,
                     SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
        m_fullscreen = true;
    } else {
        SetWindowLongPtrW(m_hwnd, GWL_STYLE, m_savedStyle);
        SetWindowPos(m_hwnd, nullptr, m_savedRect.left, m_savedRect.top,
                     m_savedRect.right - m_savedRect.left,
                     m_savedRect.bottom - m_savedRect.top,
                     SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOOWNERZORDER);
        m_fullscreen = false;
    }
}

void App::seekTo(float ratio) {
    if (!m_player) return;
    ratio = std::clamp(ratio, 0.0f, 1.0f);
    const double target = double(ratio) * m_state.duration;
    m_player->seek(target);
    m_state.position = target;
}

LRESULT CALLBACK App::WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    App* self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<App*>(create->lpCreateParams);
        self->m_hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }

    if (self) {
        return self->handle(message, wParam, lParam);
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT App::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_SIZE:
            onResize(LOWORD(lParam), HIWORD(lParam));
            return 0;

        case WM_DPICHANGED: {
            m_dpi = float(HIWORD(wParam));
            auto* suggested = reinterpret_cast<RECT*>(lParam);
            SetWindowPos(m_hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }

        case WM_MOUSEMOVE:
            onMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_LBUTTONDBLCLK: {
            if (!m_fullscreen) {
                m_mouseDip = toDip(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));

                if (m_playlistOpen) {
                    const int row = m_ui.playlistIndexAt(m_mouseDip.x, m_mouseDip.y);
                    if (row >= 0 && row < int(m_playlist.size())) {
                        selectOnly(row);
                        playIndex(row);
                        return 0;
                    }
                }

                if (m_ui.titleButtonAt(m_mouseDip.x, m_mouseDip.y) == TitleButton::None &&
                    m_mouseDip.y < m_ui.titleBarHeight()) {
                    toggleMaximize();
                    return 0;
                }
            }
            break;
        }

        case WM_LBUTTONDOWN:
            SetCapture(m_hwnd);
            onLeftDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_RBUTTONDOWN: {
            m_mouseDip = toDip(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            m_menuOpen = false;
            m_contextOpen = false;

            if (m_playlistOpen) {
                const int row = m_ui.playlistIndexAt(m_mouseDip.x, m_mouseDip.y);
                if (row >= 0 && row < int(m_playlist.size())) {
                    if (!isSelected(m_playlist[size_t(row)])) {
                        selectOnly(row);
                    }
                    m_selectionAnchor = row;
                    m_menuOpen = true;
                    m_menuIndex = row;
                    m_menuX = m_mouseDip.x;
                    m_menuY = m_mouseDip.y;
                    return 0;
                }
            }

            buildContextMenu(m_mouseDip.x, m_mouseDip.y);
            return 0;
        }

        case WM_LBUTTONUP:
            ReleaseCapture();
            onLeftUp(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_MOUSEWHEEL:
            onWheel(GET_WHEEL_DELTA_WPARAM(wParam));
            return 0;

        case WM_KEYDOWN:
            onKeyDown(wParam);
            return 0;

        case WM_DROPFILES:
            onDrop(reinterpret_cast<HDROP>(wParam));
            return 0;

        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize.x = 760;
            info->ptMinTrackSize.y = 560;

            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            GetMonitorInfoW(MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
            info->ptMaxPosition.x = monitor.rcWork.left - monitor.rcMonitor.left;
            info->ptMaxPosition.y = monitor.rcWork.top - monitor.rcMonitor.top;
            info->ptMaxSize.x = monitor.rcWork.right - monitor.rcWork.left;
            info->ptMaxSize.y = monitor.rcWork.bottom - monitor.rcWork.top;
            return 0;
        }

        case WM_NCCALCSIZE:
            if (wParam == TRUE) {
                return 0;
            }
            break;

        case WM_NCHITTEST: {
            POINT screen{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            POINT client = screen;
            ScreenToClient(m_hwnd, &client);

            RECT windowRect{};
            GetWindowRect(m_hwnd, &windowRect);
            const int width = windowRect.right - windowRect.left;
            const int height = windowRect.bottom - windowRect.top;
            const int border = int(8.0f * m_dpi / 96.0f);

            if (!m_fullscreen && !IsZoomed(m_hwnd)) {
                const bool left = client.x < border;
                const bool right = client.x >= width - border;
                const bool top = client.y < border;
                const bool bottom = client.y >= height - border;

                if (top && left) return HTTOPLEFT;
                if (top && right) return HTTOPRIGHT;
                if (bottom && left) return HTBOTTOMLEFT;
                if (bottom && right) return HTBOTTOMRIGHT;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
                if (top) return HTTOP;
                if (bottom) return HTBOTTOM;
            }

            if (!m_fullscreen) {
                const float dipX = float(client.x) * 96.0f / m_dpi;
                const float dipY = float(client.y) * 96.0f / m_dpi;
                if (m_ui.titleButtonAt(dipX, dipY) != TitleButton::None) {
                    return HTCLIENT;
                }
            }
            return HTCLIENT;
        }

        case WM_NCLBUTTONDBLCLK:
            if (wParam == HTCAPTION) {
                toggleMaximize();
                return 0;
            }
            break;

        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                if (m_drag == Drag::Dock) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return TRUE;
                }
                POINT point{};
                GetCursorPos(&point);
                ScreenToClient(m_hwnd, &point);
                const D2D1_POINT_2F dip = toDip(point.x, point.y);
                if (m_ui.dockSplitterAt(dip.x, dip.y)) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return TRUE;
                }
            }
            break;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(m_hwnd, &paint);
            EndPaint(m_hwnd, &paint);
            return 0;
        }

        case WM_CLOSE:
            DestroyWindow(m_hwnd);
            return 0;

        case WM_DESTROY:
            m_running = false;
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(m_hwnd, message, wParam, lParam);
}
