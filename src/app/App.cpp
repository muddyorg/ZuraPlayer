#include "App.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <filesystem>

#include "player/PlayerFactory.h"

#include "core/Strings.h"
#include "core/Series.h"
#include "platform/Pal.h"
#include "ui/Theme.h"

namespace {

using theme::kAccents;
using theme::kAccentCount;
using theme::kAccentNames;

int ClampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

std::wstring baseName(const std::wstring& path) {
    return pal::pathToString(pal::pathFromString(path).filename());
}

// A file watched past this fraction is treated as finished when the user
// switches to another episode, so the list shows 100% and no resume point.
constexpr double kFinishedRatio = 0.90;

std::wstring formatSize(long long bytes) {
    if (bytes <= 0) return L"—";
    wchar_t buffer[64]{};
    if (bytes >= 1024LL * 1024 * 1024) {
        swprintf(buffer, 64, L"%.2f GB", double(bytes) / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= 1024LL * 1024) {
        swprintf(buffer, 64, L"%.1f MB", double(bytes) / (1024.0 * 1024.0));
    } else {
        swprintf(buffer, 64, L"%.1f KB", double(bytes) / 1024.0);
    }
    return buffer;
}

std::wstring formatDuration(double seconds) {
    if (!(seconds > 0.0)) return L"—";
    const int total = int(seconds + 0.5);
    wchar_t buffer[64]{};
    swprintf(buffer, 64, L"%02d:%02d:%02d", total / 3600, (total % 3600) / 60,
               total % 60);
    return buffer;
}

std::wstring formatChapterTime(double seconds) {
    if (!(seconds > 0.0)) seconds = 0.0;
    const int total = int(seconds + 0.5);
    wchar_t buffer[32]{};
    if (total >= 3600) {
        swprintf(buffer, 32, L"%d:%02d:%02d", total / 3600, (total % 3600) / 60,
                 total % 60);
    } else {
        swprintf(buffer, 32, L"%02d:%02d", total / 60, total % 60);
    }
    return buffer;
}

// One entry per display used to live here; monitor enumeration now belongs to
// platform::IWindow::monitors().

}  // namespace

bool App::init(const std::vector<std::wstring>& initialFiles) {
    pal::initRuntime();

    platform::WindowDesc desc;
    desc.title = L"ZuraPlayer";
    desc.width = 1280;
    desc.height = 720;
    // Minimum size is expressed in DIPs so the chrome stays usable at
    // 125%/150% display scaling.
    desc.minWidth = 760;
    desc.minHeight = 560;
    desc.acceptFileDrop = true;
    desc.darkTitleBar = true;

    m_window = platform::createWindow();
    // Created before the window so the WM_SIZE / WM_PAINT callbacks that fire
    // during CreateWindowExW find a live object (ok() is false until init()).
    m_renderer = gfx::createRenderer();
    if (!m_window || !m_renderer) return false;
    if (!m_window->create(desc, *this)) return false;

    m_dpi = m_window->dpi();

    int clientWidth = 0;
    int clientHeight = 0;
    m_window->clientSize(clientWidth, clientHeight);

    if (!m_renderer->init(m_window->nativeHandle(), m_window->toolkitHandle(), clientWidth,
                          clientHeight, m_dpi)) {
        return false;
    }

    m_ui.init(*m_renderer->painter());
    m_config.load();
    m_alwaysOnTop = m_config.alwaysOnTop;
    if (m_alwaysOnTop && !m_window->setAlwaysOnTop(true)) {
        // The compositor cannot keep normal windows above others (Wayland).
        m_alwaysOnTop = false;
        m_config.alwaysOnTop = false;
    }
    // Resolve the UI language before any text is created.
    if (!isValidLanguageTag(m_config.language)) m_config.language = L"auto";
    setLanguageByTag(m_config.language);
    m_subtitleFonts = pal::subtitleFontFamilies();
    if (std::find(m_subtitleFonts.begin(), m_subtitleFonts.end(), m_config.subtitleFont) ==
        m_subtitleFonts.end()) {
        m_config.subtitleFont = m_subtitleFonts.empty() ? L"sans-serif" : m_subtitleFonts.front();
    }
    m_config.associationRegistered = pal::areFileAssociationsRegistered();
    m_playlistOpen = m_config.playlistOpen;
    m_dockTarget = float(m_config.dockWidth);
    m_dockWidth = m_playlistOpen ? m_dockTarget : 0.0f;
    m_showControlBar = m_config.showControlBar;
    m_showTitleBar = m_config.showTitleBar;
    m_accentIndex = m_config.accent;
    m_hwdecIndex = m_config.hardwareDecoding;

    if (initialFiles.empty()) {
        restorePlaylist();
    }

    PlayerCreateResult created = createPlayer(m_renderer->videoDevice());
    if (!created.player) {
        m_startupError = created.error.empty() ? std::wstring(tr(Str::Error_StartupFailed))
                                               : std::move(created.error);
        return false;
    }
    m_player = std::move(created.player);
    m_player->setHardwareDecoding(HwDecMode(std::clamp(m_hwdecIndex, 0, 2)));
    if (!m_config.audioDevice.empty()) {
        m_player->setAudioDevice(m_config.audioDevice);
        for (const auto& device : m_player->audioDevices()) {
            if (device.selected) {
                m_audioDeviceLabel = device.description;
                break;
            }
        }
    }
    applyPlayerSettings();

    if (m_config.hdrEnabled && m_renderer->hdrAvailable()) {
        if (m_renderer->setHdrEnabled(true)) {
            m_player->setOutputFormat(PixelFormat::Rgb10A2);
        }
    }

    if (!initialFiles.empty()) {
        std::wstring folder;
        std::vector<std::wstring> files;
        for (const auto& path : initialFiles) {
            std::error_code ec;
            if (std::filesystem::is_directory(pal::pathFromString(path), ec)) {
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

    m_mediaSession = platform::createMediaSession();
    if (m_mediaSession) {
        platform::IMediaSession::Callbacks callbacks;
        callbacks.play = [this] {
            if (!m_player) return;
            if (m_state.hasMedia) {
                if (m_player->snapshot().state != PlayState::Playing) m_player->play();
            } else {
                resumeOrPlay();
            }
        };
        callbacks.pause = [this] {
            if (m_player && m_state.hasMedia) m_player->pause();
        };
        callbacks.togglePause = [this] { resumeOrPlay(); };
        callbacks.stop = [this] { stopPlayback(); };
        callbacks.next = [this] { nextTrack(); };
        callbacks.previous = [this] { prevTrack(); };
        callbacks.seekRelative = [this](double delta) { seekRelative(delta); };
        callbacks.seekAbsolute = [this](double seconds) {
            if (!m_player || !m_state.hasMedia) return;
            double target = std::max(0.0, seconds);
            if (m_state.duration > 0.0) target = std::min(target, m_state.duration);
            m_player->seek(target);
            m_state.position = target;
        };
        callbacks.setVolume = [this](double volume) {
            if (!m_player) return;
            const double percent = std::clamp(volume, 0.0, 1.0) * 100.0;
            m_player->setVolume(percent);
            if (percent > 0.0 && m_player->snapshot().muted) m_player->setMuted(false);
        };
        callbacks.setRate = [this](double rate) {
            if (m_player) m_player->setSpeed(std::clamp(rate, 0.25, 4.0));
        };
        callbacks.setLoop = [this](bool loop) { m_loopPlaylist = loop; };
        callbacks.setShuffle = [this](bool shuffle) { m_shuffle = shuffle; };
        callbacks.openFiles = [this](const std::vector<std::wstring>& files) {
            if (files.empty()) return;
            std::wstring folder;
            std::vector<std::wstring> regular;
            for (const auto& path : files) {
                std::error_code ec;
                if (std::filesystem::is_directory(pal::pathFromString(path), ec)) {
                    folder = path;
                    break;
                }
                regular.push_back(path);
            }
            if (!folder.empty()) {
                scanFolder(folder);
            } else if (regular.size() == 1) {
                openSingleOrSeries(regular[0]);
            } else if (!regular.empty()) {
                openFiles(regular, 0);
            }
            if (m_window) m_window->raise();
        };
        callbacks.raise = [this] {
            if (m_window) m_window->raise();
        };
        callbacks.quit = [this] {
            if (m_window) m_window->requestQuit();
        };
        if (!m_mediaSession->init(callbacks)) m_mediaSession.reset();
    }

    m_lastTick = pal::monotonicSeconds();
    srand(static_cast<unsigned>(m_lastTick));

    m_window->show();
    return true;
}

int App::run() {
    while (m_running) {
        if (!m_window->pumpEvents()) {
            m_running = false;
            break;
        }

        const double now = pal::monotonicSeconds();
        float dt = float(now - m_lastTick);
        m_lastTick = now;
        dt = std::clamp(dt, 0.0f, 0.1f);

        if (m_player) m_player->tick();
        updateFrame(dt);
        if (m_mediaSession) m_mediaSession->poll();

        if (!m_window->isMinimized()) {
            renderFrame();
        }

        m_window->waitForVBlank();
    }
    return 0;
}

void App::shutdown() {
    if (!finalizeCurrentProgress()) {
        saveResume();
    }
    savePlaylist();
    if (m_mediaSession) {
        m_mediaSession->shutdown();
        m_mediaSession.reset();
    }
    m_player.reset();
    m_renderer->shutdown();
    if (m_window) m_window->destroy();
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
        if (std::filesystem::is_regular_file(pal::pathFromString(path), ec)) {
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

        // Chapters arrive asynchronously through mpv's property observer.
        m_chapters = m_player->chapters();
        m_state.chapters.clear();
        m_state.chapters.reserve(m_chapters.size());
        for (int i = 0; i < int(m_chapters.size()); ++i) {
            m_state.chapters.push_back({m_chapters[size_t(i)].time, chapterTitle(i)});
        }
        const int chapter = chapterIndexAt(m_state.position);
        if (chapter >= 0 && chapter != m_lastChapterIndex && m_lastChapterIndex >= 0 &&
            m_drag != Drag::Timeline) {
            showToast(chapterTitle(chapter));
        }
        m_lastChapterIndex = chapter;

        // Cache per-file metadata for the playlist rows. When playback ends the
        // position is the full duration, so the row keeps showing 100% even
        // though the resume point is cleared below.
        if (snap.duration > 0.0 && !m_currentPath.empty()) {
            m_config.setFileDuration(m_currentPath, snap.duration);
            m_config.setFileProgress(m_currentPath, snap.position);
        }

        if (snap.state == PlayState::Ended) {
            if (!m_endedHandled) {
                m_endedHandled = true;
                if (!m_currentPath.empty()) {
                    // Natural end = fully watched, even if the last tick did not
                    // report exactly the duration.
                    if (m_state.duration > 0.0) {
                        m_config.setFileProgress(m_currentPath, m_state.duration);
                    }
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
    m_state.maximized = m_window->isMaximized();

    const float settingsTarget = m_settingsOpen ? 1.0f : 0.0f;
    m_settingsAlpha += (settingsTarget - m_settingsAlpha) * (1.0f - std::exp(-16.0f * dt));
    if (std::abs(settingsTarget - m_settingsAlpha) < 0.0005f) m_settingsAlpha = settingsTarget;
    m_state.showSettings = m_settingsOpen;
    m_state.settingsAlpha = m_settingsAlpha;
    m_state.subFontSize = m_config.subtitleFontSize;
    m_state.subFont = m_config.subtitleFont;
    m_state.subColor = m_config.subtitleColor;
    m_state.subBackground = m_config.subtitleBackground;
    m_state.subBorder = m_config.subtitleBorder;
    m_state.resumeEnabled = m_config.resumeEnabled;
    m_state.hdrAvailable = m_renderer->hdrAvailable();
    m_state.hdrEnabled = m_renderer->hdrEnabled();
    m_state.alwaysOnTop = m_alwaysOnTop;
    m_state.associationRegistered = m_config.associationRegistered;
    m_state.settingsHover =
        m_settingsOpen ? m_ui.settingsHit(m_mouseDip.x, m_mouseDip.y) : SettingsAction::None;

    // Playback column of the settings card. Track labels follow the current
    // selection; the audio device label is cached when the device changes.
    m_state.decoderMode = m_hwdecIndex;
    m_state.channelMode = m_audioChannels;
    m_state.audioDeviceLabel = m_audioDeviceLabel;
    m_state.audioTrackLabel.clear();
    m_state.subtitleTrackLabel.clear();
    if (m_player) {
        for (const auto& track : m_player->audioTracks()) {
            if (track.selected) m_state.audioTrackLabel = track.title;
        }
        for (const auto& track : m_player->subtitleTracks()) {
            if (track.selected) m_state.subtitleTrackLabel = track.title;
        }
    }
    if (m_state.audioTrackLabel.empty()) m_state.audioTrackLabel = tr(Str::Value_None);
    if (!m_subtitlesVisible) m_state.subtitleTrackLabel = tr(Str::Value_Off);
    if (m_state.subtitleTrackLabel.empty()) m_state.subtitleTrackLabel = tr(Str::Value_Off);

    m_state.playlist.clear();
    m_state.playlist.reserve(m_playlist.size());
    for (const auto& path : m_playlist) {
        m_state.playlist.push_back(pal::pathToString(pal::pathFromString(path).filename()));
    }
    m_state.playlistSelected.clear();
    m_state.playlistSelected.reserve(m_playlist.size());
    for (const auto& path : m_playlist) {
        m_state.playlistSelected.push_back(isSelected(path) ? 1 : 0);
    }
    m_state.playlistIndex = m_playlistIndex;

    // Per-row duration / watched fraction. The active file uses live values so
    // its percentage advances while playing; other rows come from Config.
    m_state.playlistDurations.assign(m_playlist.size(), 0.0);
    m_state.playlistProgress.assign(m_playlist.size(), -1.0f);
    for (int i = 0; i < int(m_playlist.size()); ++i) {
        const std::wstring& path = m_playlist[size_t(i)];
        const bool current = i == m_playlistIndex;
        const double duration = current && m_state.duration > 0.0
                                    ? m_state.duration
                                    : m_config.fileDuration(path);
        const double progress = m_config.fileProgress(path);
        const double stored =
            progress > 0.0 ? progress : m_config.resumePosition(path);
        const double watched = current ? m_state.position : stored;

        m_state.playlistDurations[size_t(i)] = duration;
        if (duration > 1.0) {
            double ratio = std::clamp(watched / duration, 0.0, 1.0);
            // Old sessions may only have a resume point near the end; treat it
            // as finished instead of showing "99%".
            if (!current && ratio >= kFinishedRatio) ratio = 1.0;
            m_state.playlistProgress[size_t(i)] = float(ratio);
        }
    }

    // Ask the background probe for durations of episodes that were never
    // played. Keeping this off the UI thread means opening a long series in the
    // dock does not stall the first frame.
    if (m_playlistOpen) {
        for (int i = 0; i < int(m_playlist.size()); ++i) {
            if (m_state.playlistDurations[size_t(i)] > 0.5) continue;

            const std::wstring& path = m_playlist[size_t(i)];
            double probed = 0.0;
            if (m_mediaProbe.take(path, probed)) {
                if (probed > 0.5) {
                    m_config.setFileDuration(path, probed);
                    m_state.playlistDurations[size_t(i)] = probed;
                    const double progress = m_config.fileProgress(path);
                    const double stored =
                        progress > 0.0 ? progress : m_config.resumePosition(path);
                    const double watched =
                        i == m_playlistIndex ? m_state.position : stored;
                    double ratio = std::clamp(watched / probed, 0.0, 1.0);
                    if (i != m_playlistIndex && ratio >= kFinishedRatio) ratio = 1.0;
                    m_state.playlistProgress[size_t(i)] = float(ratio);
                }
            } else {
                m_mediaProbe.request(path);
            }
        }
    }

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

    // Hover chain: the panel under the cursor wins (topmost on overlap), its row
    // becomes the new path tail; anything deeper is discarded. Leaving the
    // whole menu clears the chain.
    if (m_contextOpen) {
        const int level = m_ui.contextLevelAt(m_mouseDip.x, m_mouseDip.y);
        const int index =
            level >= 0 ? m_ui.contextItemAt(level, m_mouseDip.x, m_mouseDip.y) : -1;

        if (level >= 0 && index >= 0) {
            m_contextPath.resize(size_t(level) + 1);
            m_contextPath[size_t(level)] = index;
        } else if (!m_ui.contextContains(m_mouseDip.x, m_mouseDip.y)) {
            m_contextPath.clear();
        }
    } else {
        m_contextPath.clear();
    }
    m_state.contextPath = m_contextPath;

    m_state.showControlBar = m_showControlBar;
    m_state.showTitleBar = m_showTitleBar;
    m_state.accent = kAccents[std::clamp(m_accentIndex, 0, kAccentCount - 1)].base;
    m_state.accentHi = kAccents[std::clamp(m_accentIndex, 0, kAccentCount - 1)].hi;
    m_state.showInfo = m_infoOpen;
    m_state.infoTitle = m_infoTitle;
    m_state.infoRows = m_infoRows;
    m_state.infoHint = m_infoHint;

    const Hit hit = m_ui.hitTest(m_mouseDip.x, m_mouseDip.y);

    // Hysteresis: keep the controls "hovered" for a short grace period after
    // the cursor leaves a button, so edges do not trigger rapid show/hide or
    // highlight flicker. Once the bar has faded out, a stale cursor position
    // over the old control rects must not count as hover and pull it back in.
    const bool onControl = (m_controlsAlpha > 0.05f) && hit != Hit::None;
    if (onControl) {
        m_hoverRelease = 0.15f;
    } else {
        m_hoverRelease = std::max(0.0f, m_hoverRelease - dt);
    }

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
        // Exponential easing only converges asymptotically in floating point;
        // snap just below the visible threshold so settled animations stop
        // dirtying the cached UI layer.
        if (std::abs(target - value) < 0.0005f) value = target;
    };

    ease(m_state.hoverPlay, hit == Hit::PlayPause ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverBar, hit == Hit::Timeline ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverVolume, hit == Hit::Volume ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverMute, hit == Hit::Mute ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverFullscreen, hit == Hit::Fullscreen ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverPlaylist, hit == Hit::Playlist ? 1.0f : 0.0f, 14.0f);
    ease(m_state.hoverSettings, hit == Hit::Settings ? 1.0f : 0.0f, 14.0f);

    // Discrete-hover panels: ease a single 0..1 emphasis value so the fill
    // fades in/out instead of snapping between two alphas.
    ease(m_state.settingsHoverF,
         m_state.settingsHover != SettingsAction::None ? 1.0f : 0.0f, 14.0f);
    ease(m_state.playlistHoverF, m_state.playlistHover >= 0 ? 1.0f : 0.0f, 14.0f);
    ease(m_state.contextHoverF,
         m_state.showContextMenu && !m_state.contextPath.empty() ? 1.0f : 0.0f, 14.0f);

    const TitleButton titleButton =
        m_fullscreen ? TitleButton::None
                     : m_ui.titleButtonAt(m_mouseDip.x, m_mouseDip.y);
    ease(m_state.hoverMinimize, titleButton == TitleButton::Minimize ? 1.0f : 0.0f, 18.0f);
    ease(m_state.hoverMaximize, titleButton == TitleButton::Maximize ? 1.0f : 0.0f, 18.0f);
    ease(m_state.hoverClose, titleButton == TitleButton::Close ? 1.0f : 0.0f, 18.0f);

    const int rowKey = m_state.playlistHover;
    const int tooltipKey = hit != Hit::None ? int(hit) : 2000 + rowKey;
    if (tooltipKey != m_tooltipKey) {
        m_tooltipKey = tooltipKey;
        m_tooltipTime = 0.0f;
    } else {
        m_tooltipTime += dt;
    }

    m_state.showTooltip = false;
    const bool tooltipBlocked = m_contextOpen || m_menuOpen || m_settingsOpen ||
                                m_infoOpen || m_drag != Drag::None;
    if (!tooltipBlocked && m_tooltipTime > 0.45f) {
        std::wstring label;
        std::wstring shortcut;
        if (hit != Hit::None) {
            tooltipFor(hit, label, shortcut);
        } else if (rowKey >= 0 && rowKey < int(m_state.playlist.size())) {
            label = m_state.playlist[size_t(rowKey)];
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
    if (std::abs(toastTarget - m_toastAlpha) < 0.0005f) m_toastAlpha = toastTarget;
    m_state.toastText = m_toastText;
    m_state.toastAlpha = m_toastAlpha;

    const bool hovering = onControl || m_hoverRelease > 0.0f;
    const bool keepVisible = !m_state.hasMedia || !m_state.playing || m_idle < 2.5f ||
                             hovering || m_drag != Drag::None || m_settingsOpen;
    ease(m_controlsAlpha, keepVisible ? 1.0f : 0.0f, 9.0f);
    m_state.controlsAlpha = m_controlsAlpha;

    syncMediaSession();
}

void App::syncMediaSession() {
    if (!m_mediaSession) return;

    platform::SessionState session;
    if (m_player) {
        const PlayerSnapshot snap = m_player->snapshot();
        switch (snap.state) {
            case PlayState::Playing:
                session.playback = platform::SessionPlaybackState::Playing;
                break;
            case PlayState::Paused:
                session.playback = platform::SessionPlaybackState::Paused;
                break;
            default:
                session.playback = platform::SessionPlaybackState::Stopped;
                break;
        }
        session.volume = snap.muted ? 0.0 : snap.volume / 100.0;
        session.rate = snap.speed;
    }
    session.position = m_state.position;
    session.duration = m_state.duration;
    session.loop = m_loopPlaylist;
    session.shuffle = m_shuffle;
    session.canPlay = m_state.hasMedia || !m_playlist.empty();
    session.canPause = m_state.hasMedia;
    session.canSeek = m_state.hasMedia;
    session.canNext = !m_playlist.empty() &&
                      (m_playlistIndex + 1 < static_cast<int>(m_playlist.size()) || m_loopPlaylist);
    session.canPrevious = m_playlistIndex > 0;
    m_mediaSession->updateState(session);

    platform::SessionMetadata metadata;
    metadata.hasMedia = m_state.hasMedia && !m_currentPath.empty();
    if (metadata.hasMedia) {
        metadata.path = m_currentPath;
        metadata.title = m_state.title.empty()
                             ? pal::pathToString(pal::pathFromString(m_currentPath).filename())
                             : m_state.title;
        metadata.duration = m_state.duration;
    }
    m_mediaSession->updateMetadata(metadata);
}

void App::renderFrame() {
    if (!m_renderer) return;
    const VideoFrame frame = m_player ? m_player->videoFrame() : VideoFrame{};
    m_renderer->render(m_state, frame, m_dpi, m_ui);
}

void App::onResize(int width, int height) {
    if (m_renderer && m_renderer->ok()) {
        m_renderer->resize(width, height);
    }
}

gfx::Point App::toDip(int x, int y) const {
    const float scale = 96.0f / m_dpi;
    return gfx::Point{float(x) * scale, float(y) * scale};
}

void App::onMouseMove(int x, int y) {
    // Repeated move messages at the same point (hover noise, synthetic events)
    // must not keep the idle timer alive; only an actual position change resets
    // it, otherwise the controls never auto-hide while the cursor sits still.
    const bool moved = (x != m_lastMouseX || y != m_lastMouseY);
    if (moved) m_idle = 0.0f;
    m_lastMouseX = x;
    m_lastMouseY = y;
    m_mouseDip = toDip(x, y);

    if (m_drag == Drag::Window) {
        int cursorX = 0;
        int cursorY = 0;
        m_window->cursorScreenPos(cursorX, cursorY);

        // A click on the title bar of a maximized window must not restore it.
        // Wait for the system drag threshold before starting a move.
        const int threshold = m_window->dragThreshold();
        const bool pastThreshold =
            std::abs(cursorX - m_windowDragStart.x) >= threshold ||
            std::abs(cursorY - m_windowDragStart.y) >= threshold;

        // On Wayland a client cannot position toplevel windows; let the
        // compositor run the interactive move (it also handles restoring a
        // maximized window under the cursor).
        if (pastThreshold && m_window->beginWindowMove()) {
            m_drag = Drag::None;
            m_restoreOnDrag = false;
            return;
        }

        if (m_restoreOnDrag) {
            if (!pastThreshold) return;

            // Restore under the cursor so the title bar stays grabbed.
            const int maximizedWidth = std::max(1, m_windowDragRect.width);
            const double ratio =
                double(cursorX - m_windowDragRect.x) / double(maximizedWidth);

            m_window->restore();

            const platform::RectI restored = m_window->windowRect();
            const int left = cursorX - int(restored.width * ratio);
            const int top = cursorY - 16;

            m_window->moveTo(left, top);

            m_windowDragRect = platform::RectI{left, top, restored.width, restored.height};
            m_windowDragStart = platform::PointI{cursorX, cursorY};
            m_restoreOnDrag = false;
            return;
        }

        m_window->moveTo(m_windowDragRect.x + (cursorX - m_windowDragStart.x),
                         m_windowDragRect.y + (cursorY - m_windowDragStart.y));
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
            m_window->setCapture(false);
            m_window->beginDrag({path});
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

    // Context menu is modal: clicking a parent row opens its submenu, a leaf
    // runs its action, and a click anywhere else just dismisses the menu.
    if (m_contextOpen) {
        const int level = m_ui.contextLevelAt(m_mouseDip.x, m_mouseDip.y);
        const int index =
            level >= 0 ? m_ui.contextItemAt(level, m_mouseDip.x, m_mouseDip.y) : -1;

        if (level >= 0 && index >= 0) {
            if (const std::vector<ContextMenuItem>* list = contextListAt(level)) {
                if (index < int(list->size())) {
                    const ContextMenuItem& item = (*list)[size_t(index)];
                    if (item.hasChildren()) {
                        m_contextPath.resize(size_t(level) + 1);
                        m_contextPath[size_t(level)] = index;
                        return;
                    }
                    m_contextOpen = false;
                    m_contextPath.clear();
                    if (item.enabled) executeContextItem(item);
                    return;
                }
            }
        }

        m_contextOpen = false;
        m_contextPath.clear();
        return;
    }

    if (m_infoOpen) {
        m_infoOpen = false;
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
                m_window->minimize();
                return;
            case TitleButton::Maximize:
                toggleMaximize();
                return;
            case TitleButton::Close:
                m_window->requestQuit();
                return;
            case TitleButton::None:
                break;
        }
    }

    if (!m_fullscreen && m_mouseDip.y < m_ui.titleBarHeight()) {
        // A plain click on the title bar must do nothing on a maximized window;
        // only an actual drag restores it. Defer the restore until the cursor
        // leaves the drag threshold.
        int cursorX = 0;
        int cursorY = 0;
        m_window->cursorScreenPos(cursorX, cursorY);
        m_windowDragStart = platform::PointI{cursorX, cursorY};
        m_windowDragRect = m_window->windowRect();
        m_restoreOnDrag = m_window->isMaximized();
        m_drag = Drag::Window;
        return;
    }

    if (m_ui.dockSplitterAt(m_mouseDip.x, m_mouseDip.y)) {
        m_drag = Drag::Dock;
        m_dockDragStartX = m_mouseDip.x;
        m_dockDragStartWidth = m_dockTarget;
        return;
    }

    if (m_window->modifierDown(platform::Modifier::Ctrl)) {
        std::wstring path;
        int externalIndex = -1;
        if (m_playlistOpen) {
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

    if (m_playlistOpen) {
        const int row = m_ui.playlistIndexAt(m_mouseDip.x, m_mouseDip.y);
        if (row >= 0 && row < int(m_playlist.size())) {
            if (m_window->modifierDown(platform::Modifier::Shift)) {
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
        m_restoreOnDrag = false;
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

    if (m_playlistOpen && m_ui.playlistIndexAt(m_mouseDip.x, m_mouseDip.y) >= 0) {
        m_playlistScroll =
            std::clamp(m_playlistScroll - float(delta) / float(platform::kWheelDelta) * 64.0f, 0.0f,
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

int App::chapterIndexAt(double seconds) const {
    int result = -1;
    for (int i = 0; i < int(m_chapters.size()); ++i) {
        if (m_chapters[size_t(i)].time <= seconds + 0.001) {
            result = i;
        } else {
            break;
        }
    }
    return result;
}

std::wstring App::chapterTitle(int index) const {
    if (index < 0 || index >= int(m_chapters.size())) return {};
    const std::wstring& title = m_chapters[size_t(index)].title;
    if (!title.empty()) return title;
    wchar_t buffer[64]{};
    swprintf(buffer, 64, tr(Str::Format_Chapter), index + 1);
    return buffer;
}

void App::jumpToChapter(int index) {
    if (!m_player || index < 0 || index >= int(m_chapters.size())) return;

    double target = std::max(0.0, m_chapters[size_t(index)].time);
    if (m_state.duration > 0.0) target = std::min(target, m_state.duration);
    m_player->seek(target);
    m_state.position = target;
    m_lastChapterIndex = index;
    showToast(chapterTitle(index));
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

    if (!finalizeCurrentProgress()) {
        saveResume();
    }
    m_player->stop();
    m_renderer->clearVideo();

    m_state.hasMedia = false;
    m_state.playing = false;
    m_state.position = 0.0;
    m_state.duration = 0.0;
    m_state.decoder.clear();
    m_state.title.clear();
    m_state.chapters.clear();
    m_chapters.clear();
    m_lastChapterIndex = -1;
    m_idle = 0.0f;
}

void App::toggleMute() {
    if (!m_player) return;
    const bool muted = !m_player->snapshot().muted;
    m_player->setMuted(muted);
    showToast(muted ? tr(Str::Mute) : tr(Str::Unmute));
}

void App::closeMedia() {
    stopPlayback();
    m_playlist.clear();
    m_playlistIndex = -1;
    clearSelection();
    m_currentPath.clear();
    m_state.title.clear();
    savePlaylist();
}

std::wstring App::speedLabel() const {
    wchar_t buffer[32]{};
    swprintf(buffer, 32, L"%.2fx", m_state.speed);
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
    swprintf(buffer, 32, tr(Str::Format_Speed), speeds[index]);
    showToast(buffer);
}

void App::showToast(const std::wstring& text) {
    m_toastText = text;
    m_toastTimer = 2.2f;
}

std::wstring App::screenshotPath() const {
    const std::wstring folder = pal::joinPath(pal::picturesDirectory(), L"ZuraPlayer");
    pal::ensureDirectory(folder);
    return pal::joinPath(folder, L"ZuraPlayer_" + pal::localTimeStamp() + L".png");
}

void App::takeScreenshot() {
    if (!m_player || !m_state.hasMedia) {
        showToast(tr(Str::Toast_NoFrame));
        return;
    }

    const std::wstring path = screenshotPath();
    showToast(m_player->screenshot(path) ? tr(Str::Toast_ScreenshotSaved) : tr(Str::Toast_ScreenshotFailed));
}

void App::adjustSubtitleDelay(double delta) {
    if (!m_player) return;

    m_subtitleDelay = std::clamp(m_subtitleDelay + delta, -10.0, 10.0);
    m_player->setSubtitleDelay(m_subtitleDelay);

    wchar_t buffer[64]{};
    swprintf(buffer, 64, tr(Str::Format_SubtitleDelay), m_subtitleDelay);
    showToast(buffer);
}

void App::adjustAudioDelay(double delta) {
    if (!m_player) return;

    m_audioDelay = std::clamp(m_audioDelay + delta, -10.0, 10.0);
    m_player->setAudioDelay(m_audioDelay);

    wchar_t buffer[64]{};
    swprintf(buffer, 64, tr(Str::Format_AudioDelay), m_audioDelay);
    showToast(buffer);
}

void App::resetDelays() {
    if (!m_player) return;

    m_subtitleDelay = 0.0;
    m_audioDelay = 0.0;
    m_player->setSubtitleDelay(0.0);
    m_player->setAudioDelay(0.0);
    showToast(tr(Str::Toast_DelaysReset));
}

// Favorites and recent files are small, newest-first lists stored in Config.
// Both de-duplicate case-insensitively and are capped so the ini stays small.
void App::addFavorite(const std::wstring& path) {
    if (path.empty()) return;

    for (const auto& existing : m_config.favorites) {
        if (pal::equalsIgnoreCase(existing, path)) {
            showToast(tr(Str::Toast_AlreadyFavorite));
            return;
        }
    }

    m_config.favorites.insert(m_config.favorites.begin(), path);
    if (m_config.favorites.size() > 20) m_config.favorites.resize(20);
    m_config.save();
    showToast(tr(Str::Toast_FavoritedPrefix) + baseName(path));
}

void App::pushRecent(const std::wstring& path) {
    if (path.empty()) return;

    auto& recent = m_config.recent;
    recent.erase(std::remove_if(recent.begin(), recent.end(),
                                [&](const std::wstring& entry) {
                                    return pal::equalsIgnoreCase(entry, path);
                                }),
                 recent.end());
    recent.insert(recent.begin(), path);
    if (recent.size() > 20) recent.resize(20);
}

// Menu entries only store an index, so stale entries (file deleted) fail with
// a toast instead of trying to open nothing.
void App::openRecentIndex(int index) {
    if (index < 0 || index >= int(m_config.recent.size())) return;

    const std::wstring path = m_config.recent[size_t(index)];
    std::error_code ec;
    if (!std::filesystem::is_regular_file(pal::pathFromString(path), ec)) {
        showToast(tr(Str::Toast_FileMissing));
        return;
    }
    openSingleOrSeries(path);
}

void App::openFavoriteIndex(int index) {
    if (index < 0 || index >= int(m_config.favorites.size())) return;

    const std::wstring path = m_config.favorites[size_t(index)];
    std::error_code ec;
    if (!std::filesystem::is_regular_file(pal::pathFromString(path), ec)) {
        showToast(tr(Str::Toast_FileMissing));
        return;
    }
    openSingleOrSeries(path);
}

// "属性" is built from whatever the backend knows plus local file facts; rows
// with no data are simply omitted so the card never shows empty values.
void App::openMediaInfo() {
    if (!m_player || !m_state.hasMedia || m_currentPath.empty()) {
        showToast(tr(Str::Toast_NoFile));
        return;
    }

    const MediaInfo info = m_player->mediaInfo();
    m_infoRows.clear();

    auto row = [this](const wchar_t* label, const std::wstring& value) {
        m_infoRows.emplace_back(label, value);
    };

    row(tr(Str::Menu_File), baseName(m_currentPath));
    row(tr(Str::Field_Path), m_currentPath);

    if (info.width > 0 && info.height > 0) {
        wchar_t buffer[64]{};
        swprintf(buffer, 64, L"%d × %d", info.width, info.height);
        row(tr(Str::Field_Resolution), buffer);
    }
    if (info.fps > 0.0) {
        wchar_t buffer[64]{};
        swprintf(buffer, 64, L"%.3f fps", info.fps);
        row(tr(Str::Field_Fps), buffer);
    }
    const double duration = info.duration > 0.0 ? info.duration : m_state.duration;
    if (duration > 0.0) row(tr(Str::Field_Duration), formatDuration(duration));
    if (!info.videoCodec.empty()) row(tr(Str::Field_VideoCodec), info.videoCodec);
    if (!info.audioCodec.empty()) row(tr(Str::Field_AudioCodec), info.audioCodec);
    if (!info.container.empty()) row(tr(Str::Field_Container), info.container);
    if (info.bitrateKbps > 0.0) {
        wchar_t buffer[64]{};
        swprintf(buffer, 64, L"%.0f kbps", info.bitrateKbps);
        row(tr(Str::Field_Bitrate), buffer);
    }
    if (info.fileSize > 0) row(tr(Str::Field_FileSize), formatSize(info.fileSize));

    row(tr(Str::Field_Decoder), m_state.decoder.empty() ? L"—" : m_state.decoder);
    {
        const wchar_t* const kDecodePrefs[] = {tr(Str::AutoPreferHardware), hardwareDecoderLabel(false),
                                                      tr(Str::DecoderSoftware)};
        row(tr(Str::Menu_Decoder), kDecodePrefs[std::clamp(m_hwdecIndex, 0, 2)]);
    }
    row(tr(Str::Field_Progress), formatDuration(m_state.position) + L" / " + formatDuration(duration));
    row(tr(Str::Menu_SubtitleDelay), std::to_wstring(int(m_subtitleDelay * 1000.0)) + L" ms");
    row(tr(Str::Menu_AudioDelay), std::to_wstring(int(m_audioDelay * 1000.0)) + L" ms");

    m_infoTitle = tr(Str::Menu_Properties);
    m_infoHint = tr(Str::About_Hint);
    m_infoOpen = true;
    m_idle = 0.0f;
}

void App::openAbout() {
    m_infoRows.clear();
    m_infoTitle = tr(Str::About_Title);
    m_infoRows.emplace_back(tr(Str::Field_Version), L"0.5.0");
#if defined(_WIN32)
    m_infoRows.emplace_back(tr(Str::Menu_Window), tr(Str::About_RendererWin32));
    m_infoRows.emplace_back(tr(Str::Composition), tr(Str::Renderer_Composition));
    m_infoRows.emplace_back(tr(Str::Field_Renderer), L"D3D11 + Direct2D / DirectWrite");
    m_infoRows.emplace_back(tr(Str::Field_Item), tr(Str::About_Tagline));
#else
    m_infoRows.emplace_back(tr(Str::Menu_Window), tr(Str::About_RendererSDL));
    m_infoRows.emplace_back(tr(Str::Composition), tr(Str::Renderer_LinuxGl));
    m_infoRows.emplace_back(tr(Str::Field_Renderer), tr(Str::Renderer_LinuxSkia));
    m_infoRows.emplace_back(tr(Str::Field_Item), tr(Str::About_TaglineLinux));
#endif
    m_infoRows.emplace_back(
        tr(Str::Play), m_player ? m_player->backendName() : tr(Str::Toast_NoBackend));
    m_infoHint = tr(Str::Format_ShortcutsHint);
    m_infoOpen = true;
    m_idle = 0.0f;
}

// Chrome toggles are persisted so they survive a restart; Ctrl+F7/F6/L/M and
// the menu both funnel through here.
void App::toggleControlBar() {
    m_showControlBar = !m_showControlBar;
    m_config.showControlBar = m_showControlBar;
    m_config.save();
    showToast(m_showControlBar ? tr(Str::ControlBarShow) : tr(Str::ControlBarHide));
}

void App::toggleTitleBar() {
    m_showTitleBar = !m_showTitleBar;
    m_config.showTitleBar = m_showTitleBar;
    m_config.save();
    showToast(m_showTitleBar ? tr(Str::TitleBarShow) : tr(Str::TitleBarHide));
}

void App::setAccentIndex(int index) {
    m_accentIndex = std::clamp(index, 0, kAccentCount - 1);
    m_config.accent = m_accentIndex;
    m_config.save();

    showToast(std::wstring(tr(Str::Settings_AccentPrefix)) + kAccentNames[m_accentIndex]);
}

void App::resetLayout() {
    m_playlistOpen = false;
    m_dockTarget = 320.0f;
    m_settingsOpen = false;
    m_showControlBar = true;
    m_showTitleBar = true;
    m_config.playlistOpen = false;
    m_config.dockWidth = 320;
    m_config.showControlBar = true;
    m_config.showTitleBar = true;
    m_config.save();
    showToast(tr(Str::Toast_LayoutReset));
}

// Nine-cell placement: id 0..8 = row-major (top-left, top, top-right, ...).
void App::setWindowPosition(int preset) {
    if (m_fullscreen) return;

    const platform::RectI window = m_window->windowRect();
    const int width = window.width;
    const int height = window.height;

    const auto entries = m_window->monitors();
    const int current = m_window->monitorIndexForWindow();
    if (entries.empty()) return;
    const platform::RectI work = entries[size_t(std::clamp(current, 0, int(entries.size()) - 1))].work;

    const int columns[3] = {work.x, work.x + (work.width - width) / 2, work.right() - width};
    const int rows[3] = {work.y, work.y + (work.height - height) / 2, work.bottom() - height};

    preset = std::clamp(preset, 0, 8);
    if (m_window->isMaximized()) m_window->restore();
    m_window->moveTo(columns[preset % 3], rows[preset / 3]);
}

// Move the window (or the fullscreen surface) to another monitor, keeping its
// size and centering it inside that monitor's work area.
void App::moveToMonitor(int index) {
    const auto entries = m_window->monitors();
    if (index < 0 || index >= int(entries.size())) return;
    const platform::MonitorInfo& entry = entries[size_t(index)];

    if (m_fullscreen) {
        m_window->setRect(entry.bounds);
    } else {
        const platform::RectI window = m_window->windowRect();
        if (m_window->isMaximized()) m_window->restore();
        const int x = entry.work.x + (entry.work.width - window.width) / 2;
        const int y = entry.work.y + (entry.work.height - window.height) / 2;
        m_window->moveTo(x, y);
        m_dpi = m_window->dpi();
    }

    wchar_t buffer[64]{};
    swprintf(buffer, 64, tr(Str::Toast_MovedToDisplay), entry.systemNo);
    showToast(buffer);
}

int App::currentMonitorIndex() const { return m_window->monitorIndexForWindow(); }

// "全屏+" is fullscreen with the chrome hidden; the pre-fullscreen visibility
// is restored in toggleFullscreen() when leaving. A plain fullscreen keeps the
// user's current chrome settings.
void App::toggleFullscreenPlus() {
    if (m_fullscreen) {
        toggleFullscreen();
        return;
    }

    m_plusFullscreen = true;
    m_savedPlusControls = m_showControlBar;
    m_savedPlusTitle = m_showTitleBar;
    m_showControlBar = false;
    m_showTitleBar = false;
    toggleFullscreen();
}

void App::stepFrame() {
    if (!m_player || !m_state.hasMedia) return;
    m_player->stepFrame();
    showToast(tr(Str::Menu_StepFrame));
}

void App::setRotation(int degrees) {
    m_rotation = ((degrees % 360) + 360) % 360;
    if (m_player) m_player->setRotation(m_rotation);

    wchar_t buffer[32]{};
    swprintf(buffer, 32, tr(Str::Format_Rotation), m_rotation);
    showToast(buffer);
}

void App::toggleFlip(bool horizontal) {
    if (horizontal) {
        m_flipH = !m_flipH;
    } else {
        m_flipV = !m_flipV;
    }
    if (m_player) m_player->setVideoFlip(m_flipH, m_flipV);

    if (horizontal) {
        showToast(m_flipH ? tr(Str::FlipHorizontalOn) : tr(Str::FlipHorizontalOff));
    } else {
        showToast(m_flipV ? tr(Str::FlipVerticalOn) : tr(Str::FlipVerticalOff));
    }
}

void App::toggleDeinterlace() {
    m_deinterlace = !m_deinterlace;
    if (m_player) m_player->setDeinterlace(m_deinterlace);
    showToast(m_deinterlace ? tr(Str::DeinterlaceOn) : tr(Str::DeinterlaceOff));
}

// Picture controls are applied in place (no restart). The backend is expected
// to ignore them when there is no video; the toast still confirms the toggle.
void App::adjustEqualizer(int property, int delta) {
    property = std::clamp(property, 0, 3);
    if (delta == 0) {
        m_equalizer[property] = 0;
    } else {
        m_equalizer[property] =
            std::clamp(m_equalizer[property] + delta, -100, 100);
    }
    if (m_player) {
        m_player->setVideoEqualizer(m_equalizer[0], m_equalizer[1], m_equalizer[2],
                                    m_equalizer[3]);
    }

    const wchar_t* const kNames[] = {tr(Str::Picture_Brightness), tr(Str::Picture_Contrast), tr(Str::Picture_Saturation), tr(Str::Picture_Gamma)};
    wchar_t buffer[64]{};
    swprintf(buffer, 64, tr(Str::Format_NameCount), kNames[property], m_equalizer[property]);
    showToast(buffer);
}

void App::resetEqualizer() {
    for (int& value : m_equalizer) value = 0;
    if (m_player) m_player->setVideoEqualizer(0, 0, 0, 0);
    showToast(tr(Str::Toast_PictureReset));
}

void App::setAudioChannelMode(int mode) {
    m_audioChannels = std::clamp(mode, 0, 2);
    if (m_player) {
        m_player->setAudioChannelMode(AudioChannelMode(m_audioChannels));
    }

    const wchar_t* const kLabels[] = {tr(Str::Channel_Stereo), tr(Str::Channel_Left), tr(Str::Channel_Right)};
    showToast(std::wstring(tr(Str::Settings_ChannelPrefix)) + kLabels[m_audioChannels]);
}

void App::toggleVideoFilter(int which) {
    if (which == 0) {
        m_sharpen = !m_sharpen;
        if (m_player) m_player->setVideoFilter(VideoFilter::Sharpen, m_sharpen);
        showToast(m_sharpen ? tr(Str::SharpenOn) : tr(Str::SharpenOff));
    } else {
        m_denoise = !m_denoise;
        if (m_player) m_player->setVideoFilter(VideoFilter::Denoise, m_denoise);
        showToast(m_denoise ? tr(Str::DenoiseOn) : tr(Str::DenoiseOff));
    }
}

// The decoder is chosen when a file is opened, so applying a new preference to
// the current file means reloading it at the same position.
void App::setHardwareDecode(int index) {
    index = std::clamp(index, 0, 2);
    if (index == m_hwdecIndex) {
        showToast(tr(Str::Toast_SameDecoder));
        return;
    }

    m_hwdecIndex = index;
    m_config.hardwareDecoding = m_hwdecIndex;
    m_config.save();

    if (m_player) m_player->setHardwareDecoding(HwDecMode(m_hwdecIndex));
    if (m_state.hasMedia && !m_currentPath.empty()) {
        reloadForDecoderChange();
    }

    const wchar_t* const kLabels[] = {tr(Str::Decoder_AutoParen),
                                             hardwareDecoderLabel(true),
                                             tr(Str::Decoder_SoftParen)};
    showToast(kLabels[m_hwdecIndex]);
}

void App::reloadForDecoderChange() {
    if (!m_player || m_currentPath.empty()) return;

    const double position = m_state.position;
    const bool wasPlaying = m_state.playing;
    if (!m_player->openAt(m_currentPath, position)) return;

    if (wasPlaying) {
        m_player->play();
    } else {
        m_player->pause();
    }
    m_endedHandled = false;
}

void App::selectAudioDevice(int index) {
    if (index < 0 || index >= int(m_audioDevices.size())) return;

    const AudioDeviceInfo& device = m_audioDevices[size_t(index)];
    if (m_player) m_player->setAudioDevice(device.name);
    m_audioDeviceLabel = device.description;
    m_config.audioDevice = device.name;
    m_config.save();
    showToast(tr(Str::Settings_AudioDevicePrefix) + device.description);
}

// Settings pills behave like combo boxes: clicking one opens the regular
// context-menu widget right below the pill, reusing all of its navigation and
// hit testing. Executing an entry updates the value and leaves the panel open.
void App::openSettingsDropdown(SettingsAction action) {
    const gfx::Rect anchor = m_ui.settingsControlRect(action);
    m_contextItems.clear();
    m_contextPath.clear();

    auto leaf = [](std::wstring label, ContextAction act, bool checked = false, int id = -1,
                   bool enabled = true) {
        ContextMenuItem item;
        item.label = std::move(label);
        item.action = act;
        item.checked = checked;
        item.id = id;
        item.enabled = enabled;
        return item;
    };

    switch (action) {
        case SettingsAction::Decoder: {
            const wchar_t* const kNames[] = {tr(Str::AutoPreferHardware), hardwareDecoderLabel(false),
                                                    tr(Str::DecoderSoftwareShort)};
            for (int i = 0; i < 3; ++i) {
                m_contextItems.push_back(
                    leaf(kNames[i], ContextAction::SetHardwareDecode, m_hwdecIndex == i, i));
            }
            break;
        }
        case SettingsAction::AudioDevice: {
            m_audioDevices = m_player ? m_player->audioDevices() : std::vector<AudioDeviceInfo>{};
            for (int i = 0; i < int(m_audioDevices.size()); ++i) {
                const AudioDeviceInfo& device = m_audioDevices[size_t(i)];
                m_contextItems.push_back(leaf(device.description,
                                              ContextAction::SelectAudioDevice,
                                              device.selected, i));
            }
            if (m_contextItems.empty()) {
                m_contextItems.push_back(
                    leaf(tr(Str::Toast_NoAudioDevice), ContextAction::None, false, -1, false));
            }
            break;
        }
        case SettingsAction::AudioTrack: {
            m_contextItems.push_back(
                leaf(tr(Str::Menu_MuteAudioTrack), ContextAction::SelectAudio, false, -1));
            if (m_player) {
                for (const auto& track : m_player->audioTracks()) {
                    m_contextItems.push_back(leaf(track.title, ContextAction::SelectAudio,
                                                  track.selected, track.id));
                }
            }
            break;
        }
        case SettingsAction::SubtitleTrack: {
            m_contextItems.push_back(leaf(tr(Str::Menu_HideSubtitles), ContextAction::SelectSubtitle,
                                          !m_subtitlesVisible, -1));
            if (m_player) {
                for (const auto& track : m_player->subtitleTracks()) {
                    m_contextItems.push_back(leaf(track.title, ContextAction::SelectSubtitle,
                                                  track.selected && m_subtitlesVisible,
                                                  track.id));
                }
            }
            break;
        }
        case SettingsAction::Channel: {
            const wchar_t* const kNames[] = {tr(Str::Channel_Stereo), tr(Str::Channel_Left), tr(Str::Channel_Right)};
            for (int i = 0; i < 3; ++i) {
                m_contextItems.push_back(leaf(kNames[i], ContextAction::AudioChannel,
                                              m_audioChannels == i, i));
            }
            break;
        }
        case SettingsAction::FontFamily: {
            int current = 0;
            for (int i = 0; i < int(m_subtitleFonts.size()); ++i) {
                if (m_config.subtitleFont == m_subtitleFonts[size_t(i)]) {
                    current = i;
                    break;
                }
            }
            for (int i = 0; i < int(m_subtitleFonts.size()); ++i) {
                m_contextItems.push_back(leaf(m_subtitleFonts[size_t(i)],
                                              ContextAction::SubtitleFont, current == i, i));
            }
            break;
        }
        default:
            return;
    }

    m_contextX = anchor.left;
    m_contextY = anchor.bottom + 4.0f;
    m_contextOpen = true;
    m_idle = 0.0f;
}

// Called right before the current file is replaced. A file watched past 95%
// counts as finished: store a full progress bar and drop its resume point so
// the next open starts from the beginning.
bool App::finalizeCurrentProgress() {
    if (!m_player || m_currentPath.empty()) return false;

    const PlayerSnapshot snap = m_player->snapshot();
    if (snap.duration <= 1.0 || snap.position <= 0.0) return false;

    if (snap.position >= snap.duration * kFinishedRatio) {
        m_config.setFileProgress(m_currentPath, snap.duration);
        m_config.clearResume(m_currentPath);
        return true;
    }
    m_config.setFileProgress(m_currentPath, snap.position);
    return false;
}

void App::setSubtitleFontSize(int delta) {
    m_config.subtitleFontSize = std::clamp(m_config.subtitleFontSize + delta, 20, 96);
    applyPlayerSettings();
    m_config.save();

    wchar_t buffer[64]{};
    swprintf(buffer, 64, tr(Str::Format_SubtitleSize), m_config.subtitleFontSize);
    showToast(buffer);
}

void App::setSubtitleFont(int index) {
    if (index < 0 || index >= int(m_subtitleFonts.size())) return;
    m_config.subtitleFont = m_subtitleFonts[size_t(index)];
    applyPlayerSettings();
    m_config.save();
    showToast(std::wstring(tr(Str::Settings_SubtitleFontPrefix)) +
              m_subtitleFonts[size_t(index)]);
}

void App::setSubtitleDelaySeconds(double seconds) {
    if (!m_player) return;
    m_subtitleDelay = std::clamp(seconds, -10.0, 10.0);
    m_player->setSubtitleDelay(m_subtitleDelay);

    wchar_t buffer[64]{};
    swprintf(buffer, 64, tr(Str::Format_SubtitleDelay), m_subtitleDelay);
    showToast(buffer);
}

void App::setAudioDelaySeconds(double seconds) {
    if (!m_player) return;
    m_audioDelay = std::clamp(seconds, -10.0, 10.0);
    m_player->setAudioDelay(m_audioDelay);

    wchar_t buffer[64]{};
    swprintf(buffer, 64, tr(Str::Format_AudioDelay), m_audioDelay);
    showToast(buffer);
}

// Volume helpers keep the mute state sensible: raising the volume from 0
// always un-mutes, so the menu never looks stuck at silence.
void App::adjustVolume(double delta) {
    if (!m_player) return;
    setVolumePercent(m_player->snapshot().volume + delta);
}

void App::setVolumePercent(double percent) {
    if (!m_player) return;

    percent = std::clamp(percent, 0.0, 100.0);
    m_player->setVolume(percent);
    if (percent > 0.0 && m_player->snapshot().muted) {
        m_player->setMuted(false);
    }

    wchar_t buffer[64]{};
    swprintf(buffer, 64, tr(Str::Format_Volume), percent);
    showToast(buffer);
}

void App::openConfigFolder() {
    const std::wstring directory = Config::defaultDirectory();
    pal::ensureDirectory(directory);
    pal::openExternally(directory);
}

// Hard reset of preferences: Config keeps the saved playlist, everything else
// (delays, resume points, favorites, theme) goes back to defaults.
void App::resetAllSettings() {
    m_config.resetDefaults();
    m_showControlBar = true;
    m_showTitleBar = true;
    m_accentIndex = 0;
    m_hwdecIndex = 0;
    m_audioDeviceLabel.clear();
    m_loopPlaylist = false;
    m_shuffle = false;
    m_alwaysOnTop = false;
    m_window->setAlwaysOnTop(false);
    m_subtitleDelay = 0.0;
    m_audioDelay = 0.0;
    applyPlayerSettings();
    if (m_player) {
        m_player->setHardwareDecoding(HwDecMode::Auto);
        m_player->setAudioDevice(L"auto");
        m_player->setOutputFormat(PixelFormat::Bgra8);
        m_player->setSubtitleDelay(0.0);
        m_player->setAudioDelay(0.0);
    }
    m_renderer->setHdrEnabled(false);
    m_config.save();
    showToast(tr(Str::Toast_SettingsReset));
}

// Build the PotPlayer-style menu for the current state. The tree is re-created
// on every right-click so checked states, track lists and recent items are
// always live; the UI keeps a copy in UiState while the menu is open.
void App::buildContextMenu(float x, float y) {
    m_contextItems.clear();
    m_contextPath.clear();

    // leaf: a clickable row. node: a submenu. Both carry the same shortcut /
    // separator / checked / id payload as Ui draws them.
    auto leaf = [](std::wstring label, ContextAction action, bool enabled = true,
                   bool checked = false, int id = -1, bool separator = false,
                   std::wstring shortcut = {}) {
        ContextMenuItem item;
        item.label = std::move(label);
        item.shortcut = std::move(shortcut);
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
    const bool canPlay = hasMedia || !m_playlist.empty();

    // Open
    std::vector<ContextMenuItem> openItems;
    openItems.push_back(
        leaf(tr(Str::Menu_OpenFile), ContextAction::OpenFile, true, false, -1, false, L"F3"));
    openItems.push_back(leaf(tr(Str::Menu_OpenFolder), ContextAction::OpenFolder, true, false, -1,
                             false, L"Ctrl+O"));

    std::vector<ContextMenuItem> recentItems;
    const int recentCount = std::min(int(m_config.recent.size()), 12);
    for (int i = 0; i < recentCount; ++i) {
        recentItems.push_back(
            leaf(baseName(m_config.recent[size_t(i)]), ContextAction::RecentFile, true,
                 false, i));
    }
    if (recentItems.empty()) {
        recentItems.push_back(leaf(tr(Str::EmptyPlaceholder), ContextAction::None, false));
    } else {
        recentItems.push_back(leaf(tr(Str::Menu_ClearRecent), ContextAction::ClearRecent, true,
                                   false, -1, true));
    }
    openItems.push_back(node(tr(Str::Recent), std::move(recentItems)));
    m_contextItems.push_back(node(tr(Str::Command_Open), std::move(openItems)));

    // Toolbar visibility
    std::vector<ContextMenuItem> toolbarItems;
    toolbarItems.push_back(leaf(tr(Str::Chrome_ControlBar), ContextAction::ToggleControlBar, true,
                                m_showControlBar, -1, false, L"F7"));
    toolbarItems.push_back(
        leaf(tr(Str::Chrome_TitleBar), ContextAction::ToggleTitleBar, true, m_showTitleBar));
    toolbarItems.push_back(leaf(tr(Str::Playlist_Title), ContextAction::TogglePlaylist, true,
                                m_playlistOpen, -1, true, L"L"));
    m_contextItems.push_back(node(tr(Str::Chrome_Toolbar), std::move(toolbarItems)));

    // Favorites
    std::vector<ContextMenuItem> favoriteItems;
    favoriteItems.push_back(leaf(tr(Str::Menu_AddFavorite), ContextAction::AddFavorite,
                                 hasMedia && !m_currentPath.empty(), false, -1, false,
                                 L"Ctrl+D"));
    for (int i = 0; i < int(m_config.favorites.size()); ++i) {
        favoriteItems.push_back(
            leaf(baseName(m_config.favorites[size_t(i)]), ContextAction::FavoriteFile,
                 true, false, i, i == 0));
    }
    if (!m_config.favorites.empty()) {
        favoriteItems.push_back(
            leaf(tr(Str::Menu_ClearFavorites), ContextAction::ClearFavorites, true, false, -1, true));
    }
    m_contextItems.push_back(node(tr(Str::Favorites), std::move(favoriteItems)));

    m_contextItems.push_back(
        leaf(tr(Str::Close), ContextAction::CloseMedia, true, false, -1, false, L"F4"));

    // Playback
    std::vector<ContextMenuItem> playItems;
    playItems.push_back(leaf(m_state.playing ? tr(Str::Pause) : tr(Str::Play), ContextAction::PlayPause,
                             canPlay, false, -1, false, tr(Str::Key_Space)));
    playItems.push_back(
        leaf(tr(Str::Stop), ContextAction::Stop, hasMedia, false, -1, true, L"X"));
    playItems.push_back(
        leaf(tr(Str::PrevEpisode), ContextAction::Prev, m_playlistIndex > 0, false, -1, false,
             L"PageUp"));
    playItems.push_back(leaf(tr(Str::NextEpisode), ContextAction::Next,
                             m_playlistIndex + 1 < int(m_playlist.size()) || m_loopPlaylist,
                             false, -1, false, L"PageDown"));
    playItems.push_back(leaf(tr(Str::Menu_Back5), ContextAction::SeekBackward, hasMedia, false, 5,
                             true, L"←"));
    playItems.push_back(
        leaf(tr(Str::Menu_Fwd5), ContextAction::SeekForward, hasMedia, false, 5, false, L"→"));
    playItems.push_back(leaf(tr(Str::Menu_Back30), ContextAction::SeekBackward, hasMedia, false,
                             30, false, L"Ctrl+←"));
    playItems.push_back(leaf(tr(Str::Menu_Fwd30), ContextAction::SeekForward, hasMedia, false,
                             30, false, L"Ctrl+→"));
    playItems.push_back(
        leaf(tr(Str::Seek_Start), ContextAction::SeekStart, hasMedia, false, -1, true, L"Home"));
    playItems.push_back(
        leaf(tr(Str::Seek_End), ContextAction::SeekEnd, hasMedia, false, -1, false, L"End"));
    playItems.push_back(leaf(tr(Str::Menu_StepFrame), ContextAction::StepFrame, hasMedia, false, -1,
                             true, L"."));

    std::vector<ContextMenuItem> chapterItems;
    if (m_chapters.empty()) {
        chapterItems.push_back(leaf(tr(Str::EmptyPlaceholder), ContextAction::None, false));
    } else {
        const int currentChapter = chapterIndexAt(m_state.position);
        for (int i = 0; i < int(m_chapters.size()); ++i) {
            chapterItems.push_back(
                leaf(chapterTitle(i), ContextAction::SelectChapter, hasMedia, i == currentChapter,
                     i, false, formatChapterTime(m_chapters[size_t(i)].time)));
        }
    }
    playItems.push_back(node(tr(Str::Menu_Chapters), std::move(chapterItems), true));

    std::vector<ContextMenuItem> speedItems;
    static const double kSpeeds[] = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};
    const wchar_t* const kSpeedLabels[] = {L"0.50x", L"0.75x", L"1.00x",
                                                  L"1.25x", L"1.50x", L"2.00x"};
    for (int i = 0; i < int(sizeof(kSpeeds) / sizeof(kSpeeds[0])); ++i) {
        speedItems.push_back(leaf(kSpeedLabels[i], ContextAction::SetSpeed, hasMedia,
                                  std::fabs(m_state.speed - kSpeeds[i]) < 0.01, i));
    }
    playItems.push_back(node(tr(Str::Menu_Speed), std::move(speedItems)));
    playItems.push_back(
        leaf(tr(Str::Loop), ContextAction::LoopToggle, true, m_loopPlaylist, -1, true));
    playItems.push_back(leaf(tr(Str::Shuffle), ContextAction::ShuffleToggle, true, m_shuffle));
    m_contextItems.push_back(node(tr(Str::Play), std::move(playItems), true));

    // Subtitles
    std::vector<ContextMenuItem> subtitleItems;
    subtitleItems.push_back(leaf(tr(Str::Menu_ShowSubtitles), ContextAction::SubtitleToggle, true,
                                 m_subtitlesVisible, -1, false, L"V"));
    subtitleItems.push_back(
        leaf(tr(Str::Menu_LoadSubtitle), ContextAction::LoadSubtitle, true, false, -1, true));

    std::vector<ContextMenuItem> subtitleTracks;
    subtitleTracks.push_back(leaf(tr(Str::Menu_HideSubtitles), ContextAction::SelectSubtitle, true,
                                  !m_subtitlesVisible, -1));
    if (m_player) {
        for (const auto& track : m_player->subtitleTracks()) {
            subtitleTracks.push_back(leaf(track.title, ContextAction::SelectSubtitle, true,
                                          track.selected, track.id));
        }
    }
    subtitleItems.push_back(node(tr(Str::SubtitleTrack), std::move(subtitleTracks)));

    std::vector<ContextMenuItem> subtitleDelay;
    static const double kDelays[] = {-1.0, -0.5, -0.1, 0.0, 0.1, 0.5, 1.0};
    for (double value : kDelays) {
        wchar_t label[48]{};
        if (value == 0.0) {
            swprintf(label, 48, tr(Str::Reset_Button));
        } else {
            swprintf(label, 48, tr(Str::Format_SecondsSigned), value);
        }
        subtitleDelay.push_back(
            leaf(label, ContextAction::SetSubtitleDelay, hasMedia, false, int(value * 1000.0),
                 false, value == 0.0 ? L"Z" : L""));
    }
    subtitleItems.push_back(node(tr(Str::Menu_SubtitleDelay), std::move(subtitleDelay)));

    std::vector<ContextMenuItem> subtitleStyle;
    subtitleStyle.push_back(leaf(tr(Str::Command_FontUp), ContextAction::SubtitleFontSize, true,
                                 false, 2, false, L""));
    subtitleStyle.push_back(
        leaf(tr(Str::Command_FontDown), ContextAction::SubtitleFontSize, true, false, -2));

    std::vector<ContextMenuItem> fontItems;
    for (int i = 0; i < int(m_subtitleFonts.size()); ++i) {
        fontItems.push_back(leaf(m_subtitleFonts[size_t(i)], ContextAction::SubtitleFont, true,
                                 m_config.subtitleFont == m_subtitleFonts[size_t(i)], i));
    }
    subtitleStyle.push_back(
        node(tr(Str::Settings_FontPrefix) + m_config.subtitleFont, std::move(fontItems), true));
    subtitleStyle.push_back(leaf(tr(Str::Subtitle_Color), ContextAction::SubtitleColor));
    subtitleStyle.push_back(leaf(tr(Str::Subtitle_Background), ContextAction::SubtitleBackground, true,
                                 m_config.subtitleBackground));
    subtitleStyle.push_back(leaf(tr(Str::Subtitle_BorderWord), ContextAction::SubtitleBorder, true,
                                 m_config.subtitleBorder));
    subtitleItems.push_back(node(tr(Str::Menu_SubtitleStyle), std::move(subtitleStyle)));
    m_contextItems.push_back(node(tr(Str::Menu_Subtitles), std::move(subtitleItems)));

    // Video
    std::vector<ContextMenuItem> videoItems;
    std::vector<ContextMenuItem> aspectItems;
    const wchar_t* const kAspectLabels[] = {tr(Str::Auto), L"16:9", L"4:3", L"1:1",
                                                   L"21:9", tr(Str::AspectStretch)};
    for (int i = 0; i < 6; ++i) {
        aspectItems.push_back(
            leaf(kAspectLabels[i], ContextAction::Aspect, hasMedia, m_aspect == i, i));
    }
    videoItems.push_back(node(tr(Str::Menu_Aspect), std::move(aspectItems)));

    std::vector<ContextMenuItem> rotationItems;
    static const int kRotations[] = {0, 90, 180, 270};
    for (int degrees : kRotations) {
        wchar_t label[32]{};
        swprintf(label, 32, L"%d°", degrees);
        rotationItems.push_back(leaf(label, ContextAction::SetRotation, hasMedia,
                                     m_rotation == degrees, degrees));
    }
    videoItems.push_back(node(tr(Str::Menu_Rotation), std::move(rotationItems)));
    videoItems.push_back(leaf(tr(Str::Menu_FlipHorizontal), ContextAction::FlipHorizontal, hasMedia,
                              m_flipH, -1, true));
    videoItems.push_back(
        leaf(tr(Str::Menu_FlipVertical), ContextAction::FlipVertical, hasMedia, m_flipV));
    videoItems.push_back(
        leaf(tr(Str::Menu_Deinterlace), ContextAction::Deinterlace, hasMedia, m_deinterlace));
    videoItems.push_back(
        leaf(tr(Str::HdrOutput), ContextAction::ToggleHdr, m_renderer->hdrAvailable(),
             m_renderer->hdrEnabled()));
    videoItems.push_back(
        leaf(tr(Str::Menu_Sharpen), ContextAction::VideoFilterToggle, hasMedia, m_sharpen, 0, true));
    videoItems.push_back(
        leaf(tr(Str::Menu_Denoise), ContextAction::VideoFilterToggle, hasMedia, m_denoise, 1));

    // Decoder preference. The current value is cached in Config and applied to
    // the next file; selecting a different one reloads the current file so the
    // switch is visible immediately.
    std::vector<ContextMenuItem> decoderItems;
    const wchar_t* const kDecoderLabels[] = {tr(Str::AutoPreferHardware), hardwareDecoderLabel(false),
                                                    tr(Str::DecoderSoftwareParen)};
    for (int i = 0; i < 3; ++i) {
        decoderItems.push_back(leaf(kDecoderLabels[i], ContextAction::SetHardwareDecode,
                                    true, m_hwdecIndex == i, i));
    }
    videoItems.push_back(node(tr(Str::Menu_Decoder), std::move(decoderItems), true));

    std::vector<ContextMenuItem> equalizerItems;
    const wchar_t* const kEqualizerNames[] = {tr(Str::Picture_Brightness), tr(Str::Picture_Contrast), tr(Str::Picture_Saturation),
                                                     tr(Str::Picture_Gamma)};
    for (int i = 0; i < 4; ++i) {
        std::vector<ContextMenuItem> steps;
        steps.push_back(leaf(tr(Str::Adjust_Down5), ContextAction::Equalizer, true, false, i * 3 + 0));
        steps.push_back(leaf(tr(Str::Adjust_Up5), ContextAction::Equalizer, true, false, i * 3 + 1));
        steps.push_back(leaf(tr(Str::Reset), ContextAction::Equalizer, true, false, i * 3 + 2,
                             true));
        wchar_t label[48]{};
        swprintf(label, 48, tr(Str::Format_NameParen), kEqualizerNames[i], m_equalizer[i]);
        equalizerItems.push_back(node(label, std::move(steps)));
    }
    equalizerItems.push_back(
        leaf(tr(Str::ResetAll), ContextAction::Equalizer, true, false, -1, true));
    videoItems.push_back(node(tr(Str::Menu_PictureAdjust), std::move(equalizerItems), true));
    m_contextItems.push_back(node(tr(Str::Menu_Video), std::move(videoItems)));

    // Sound
    std::vector<ContextMenuItem> soundItems;
    soundItems.push_back(leaf(tr(Str::Mute), ContextAction::ToggleMute, true, m_state.muted,
                              false, L"Ctrl+M"));

    std::vector<ContextMenuItem> volumeItems;
    volumeItems.push_back(
        leaf(tr(Str::VolumeUp5), ContextAction::VolumeDelta, true, false, 5));
    volumeItems.push_back(
        leaf(tr(Str::VolumeDown5), ContextAction::VolumeDelta, true, false, -5));
    volumeItems.push_back(
        leaf(L"100%", ContextAction::SetVolume, true, false, 100, true));
    volumeItems.push_back(leaf(L"50%", ContextAction::SetVolume, true, false, 50));
    soundItems.push_back(node(tr(Str::Volume), std::move(volumeItems)));

    std::vector<ContextMenuItem> audioTracks;
    audioTracks.push_back(leaf(tr(Str::Menu_MuteAudioTrack), ContextAction::SelectAudio, true, false, -1));
    if (m_player) {
        for (const auto& track : m_player->audioTracks()) {
            if (track.title.empty()) continue;
            audioTracks.push_back(leaf(track.title, ContextAction::SelectAudio, true,
                                       track.selected, track.id));
        }
    }
    soundItems.push_back(node(tr(Str::AudioTrack), std::move(audioTracks)));

    // Audio output devices. The list is queried from mpv each time the menu is
    // built and cached in m_audioDevices so the click only carries an index.
    m_audioDevices = m_player ? m_player->audioDevices() : std::vector<AudioDeviceInfo>{};
    std::vector<ContextMenuItem> deviceItems;
    for (int i = 0; i < int(m_audioDevices.size()); ++i) {
        const AudioDeviceInfo& device = m_audioDevices[size_t(i)];
        deviceItems.push_back(leaf(device.description, ContextAction::SelectAudioDevice,
                                   true, device.selected, i));
    }
    if (deviceItems.empty()) {
        deviceItems.push_back(leaf(tr(Str::Audio_DefaultDevice), ContextAction::SelectAudioDevice, false));
    }
    soundItems.push_back(node(tr(Str::AudioDevice), std::move(deviceItems), true));

    std::vector<ContextMenuItem> audioDelayItems;
    static const double kAudioDelays[] = {-0.5, -0.1, 0.0, 0.1, 0.5};
    for (double value : kAudioDelays) {
        wchar_t label[48]{};
        if (value == 0.0) {
            swprintf(label, 48, tr(Str::Reset_Button));
        } else {
            swprintf(label, 48, tr(Str::Format_SecondsSigned), value);
        }
        audioDelayItems.push_back(leaf(
            label, ContextAction::AudioDelay, hasMedia, false, int(value * 1000.0), false,
            value == 0.0 ? L"C" : L""));
    }
    soundItems.push_back(node(tr(Str::Menu_AudioDelay), std::move(audioDelayItems), true));

    std::vector<ContextMenuItem> channelItems;
    const wchar_t* const kChannelLabels[] = {tr(Str::Channel_Stereo), tr(Str::Channel_Left), tr(Str::Channel_Right)};
    for (int i = 0; i < 3; ++i) {
        channelItems.push_back(
            leaf(kChannelLabels[i], ContextAction::AudioChannel, hasMedia,
                 m_audioChannels == i, i));
    }
    soundItems.push_back(node(tr(Str::Menu_Channel), std::move(channelItems)));
    m_contextItems.push_back(node(tr(Str::Menu_Audio), std::move(soundItems)));

    // Skin
    std::vector<ContextMenuItem> skinItems;
    std::vector<ContextMenuItem> accentItems;
    for (int i = 0; i < kAccentCount; ++i) {
        accentItems.push_back(leaf(kAccentNames[i], ContextAction::AccentColor, true,
                                   m_accentIndex == i, i));
    }
    skinItems.push_back(node(tr(Str::Accent), std::move(accentItems)));
    skinItems.push_back(
        leaf(tr(Str::ResetLayout), ContextAction::ResetLayout, true, false, -1, true));
    m_contextItems.push_back(node(tr(Str::Menu_Skin), std::move(skinItems)));

    // Config / language / other
    std::vector<ContextMenuItem> configItems;
    configItems.push_back(
        leaf(tr(Str::Menu_OpenConfigDir), ContextAction::OpenConfigFolder, true, false, -1, true));
    configItems.push_back(
        leaf(tr(Str::ResetAllSettings), ContextAction::ResetSettings, true, false, -1, false));
    std::vector<ContextMenuItem> languageItems;
    // Row 0 is "follow the system"; the rest are the installed packs. id is the
    // row index, not a str enum value.
    languageItems.push_back(leaf(tr(Str::Language_Auto), ContextAction::Language, true,
                                 m_config.language == languageTagAuto(), 0));
    for (int i = 0; i < languageCount(); ++i) {
        languageItems.push_back(leaf(languageNameAt(i), ContextAction::Language, true,
                                     m_config.language == languageTagAt(i), i + 1));
    }
    configItems.push_back(node(tr(Str::Language), std::move(languageItems), true));
    configItems.push_back(
        leaf(tr(Str::About_Menu), ContextAction::ShowAbout, true, false, -1, true, L"F1"));
    m_contextItems.push_back(node(tr(Str::Menu_ConfigLanguageOther), std::move(configItems)));

    // Window position
    std::vector<ContextMenuItem> positionItems;
    const wchar_t* const kPositionNames[] = {
        tr(Str::Position_TopLeft), tr(Str::Position_Top), tr(Str::Position_TopRight), tr(Str::Position_Left), tr(Str::Position_Center), tr(Str::Position_Right), tr(Str::Position_BottomLeft), tr(Str::Position_Bottom), tr(Str::Position_BottomRight)};
    for (int i = 0; i < 9; ++i) {
        positionItems.push_back(
            leaf(kPositionNames[i], ContextAction::WindowPosition, !m_fullscreen, false, i));
    }
    m_contextItems.push_back(node(tr(Str::Field_FramePos), std::move(positionItems), true));

    // Screen
    std::vector<ContextMenuItem> screenItems;
    screenItems.push_back(
        leaf(tr(Str::Window_AlwaysOnTop), ContextAction::AlwaysOnTop, true, m_alwaysOnTop));
    screenItems.push_back(leaf(tr(Str::Fullscreen), ContextAction::Fullscreen, true, m_fullscreen,
                               -1, true, L"Enter"));
    screenItems.push_back(leaf(tr(Str::FullscreenPlus), ContextAction::FullscreenPlus,
                               true, m_plusFullscreen, -1, false, L"Ctrl+Enter"));

    std::vector<ContextMenuItem> monitorItems;
    const auto monitorEntries = m_window->monitors();
    const int currentMonitor = m_window->monitorIndexForWindow();
    for (const auto& entry : monitorEntries) {
        wchar_t label[64]{};
        swprintf(label, 64, tr(Str::Format_Display), entry.systemNo);
        monitorItems.push_back(leaf(label, ContextAction::MonitorSelect, true,
                                    entry.index == currentMonitor, entry.index));
    }
    screenItems.push_back(node(tr(Str::Menu_Display), std::move(monitorItems)));
    m_contextItems.push_back(node(tr(Str::Menu_Screen), std::move(screenItems)));

    // Bottom group (options / info / exit)
    m_contextItems.push_back(
        leaf(tr(Str::Menu_Options), ContextAction::Settings, true, false, -1, true, L"F5"));
    m_contextItems.push_back(
        leaf(tr(Str::Menu_PropertiesDots), ContextAction::ShowInfo, hasMedia, false, -1, false, L"Ctrl+F1"));
    m_contextItems.push_back(
        leaf(tr(Str::Exit), ContextAction::Exit, true, false, -1, true, L"Alt+F4"));

    m_contextX = x;
    m_contextY = y;
    m_contextOpen = true;
}

// Dispatch one leaf row. Actions whose payload is not obvious from the enum
// name are decoded here:
//   RecentFile / FavoriteFile  -> index into Config lists
//   SeekBackward / SeekForward -> seconds
//   SetSubtitleDelay / AudioDelay -> milliseconds
//   Equalizer                  -> property * 3 + op, or -1 to reset all
//   WindowPosition             -> 0..8 nine-cell position
//   MonitorSelect              -> EnumDisplayMonitors index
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
            m_subtitlesVisible = item.id >= 0;
            if (m_player) m_player->setSubtitleVisible(m_subtitlesVisible);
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
            showToast(m_loopPlaylist ? tr(Str::LoopOn) : tr(Str::LoopOff));
            break;
        case ContextAction::ShuffleToggle:
            m_shuffle = !m_shuffle;
            showToast(m_shuffle ? tr(Str::ShuffleOn) : tr(Str::ShuffleOff));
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
        case ContextAction::CloseMedia:
            closeMedia();
            break;
        case ContextAction::RecentFile:
            openRecentIndex(item.id);
            break;
        case ContextAction::FavoriteFile:
            openFavoriteIndex(item.id);
            break;
        case ContextAction::AddFavorite:
            addFavorite(m_currentPath);
            break;
        case ContextAction::ClearFavorites:
            m_config.favorites.clear();
            m_config.save();
            showToast(tr(Str::Toast_FavoritesCleared));
            break;
        case ContextAction::ClearRecent:
            m_config.recent.clear();
            m_config.save();
            showToast(tr(Str::Toast_RecentCleared));
            break;
        case ContextAction::ToggleControlBar:
            toggleControlBar();
            break;
        case ContextAction::ToggleTitleBar:
            toggleTitleBar();
            break;
        case ContextAction::TogglePlaylist:
            togglePlaylist();
            break;
        case ContextAction::StepFrame:
            stepFrame();
            break;
        case ContextAction::SeekBackward:
            seekRelative(-double(item.id));
            break;
        case ContextAction::SeekForward:
            seekRelative(double(item.id));
            break;
        case ContextAction::SeekStart:
            if (m_player) {
                m_player->seek(0.0);
                m_state.position = 0.0;
            }
            break;
        case ContextAction::SeekEnd:
            if (m_player && m_state.duration > 0.0) {
                m_player->seek(m_state.duration);
                m_state.position = m_state.duration;
            }
            break;
        case ContextAction::SelectChapter:
            jumpToChapter(item.id);
            break;
        case ContextAction::SetSubtitleDelay:
            setSubtitleDelaySeconds(double(item.id) / 1000.0);
            break;
        case ContextAction::SubtitleFontSize:
            setSubtitleFontSize(item.id);
            break;
        case ContextAction::SubtitleFont:
            if (item.id >= 0) {
                setSubtitleFont(item.id);
            }
            break;
        case ContextAction::SubtitleColor:
            handleSettingsAction(SettingsAction::Color);
            break;
        case ContextAction::SubtitleBackground:
            handleSettingsAction(SettingsAction::Background);
            break;
        case ContextAction::SubtitleBorder:
            handleSettingsAction(SettingsAction::Border);
            break;
        case ContextAction::SetRotation:
            setRotation(item.id);
            break;
        case ContextAction::FlipHorizontal:
            toggleFlip(true);
            break;
        case ContextAction::FlipVertical:
            toggleFlip(false);
            break;
        case ContextAction::Deinterlace:
            toggleDeinterlace();
            break;
        case ContextAction::Equalizer:
            if (item.id < 0) {
                resetEqualizer();
            } else {
                adjustEqualizer(item.id / 3, item.id % 3 == 0 ? -5 : (item.id % 3 == 1 ? 5 : 0));
            }
            break;
        case ContextAction::AudioChannel:
            setAudioChannelMode(item.id);
            break;
        case ContextAction::SelectAudioDevice:
            selectAudioDevice(item.id);
            break;
        case ContextAction::SetHardwareDecode:
            setHardwareDecode(item.id);
            break;
        case ContextAction::ToggleMute:
            toggleMute();
            break;
        case ContextAction::VolumeDelta:
            adjustVolume(double(item.id));
            break;
        case ContextAction::SetVolume:
            setVolumePercent(double(item.id));
            break;
        case ContextAction::AudioDelay:
            setAudioDelaySeconds(double(item.id) / 1000.0);
            break;
        case ContextAction::VideoFilterToggle:
            toggleVideoFilter(item.id);
            break;
        case ContextAction::AccentColor:
            setAccentIndex(item.id);
            break;
        case ContextAction::ResetLayout:
            resetLayout();
            break;
        case ContextAction::WindowPosition:
            setWindowPosition(item.id);
            break;
        case ContextAction::MonitorSelect:
            moveToMonitor(item.id);
            break;
        case ContextAction::FullscreenPlus:
            toggleFullscreenPlus();
            break;
        case ContextAction::ShowInfo:
            openMediaInfo();
            break;
        case ContextAction::ShowAbout:
            openAbout();
            break;
        case ContextAction::OpenConfigFolder:
            openConfigFolder();
            break;
        case ContextAction::ResetSettings:
            resetAllSettings();
            break;
        case ContextAction::Language: {
            // id 0 = follow the system, otherwise pack index + 1.
            const std::wstring tag = item.id == 0 ? std::wstring(languageTagAuto())
                                                 : std::wstring(languageTagAt(item.id - 1));
            if (item.id >= 0 && isValidLanguageTag(tag) && tag != m_config.language) {
                m_config.language = tag;
                setLanguageByTag(tag);
                m_config.save();
                // Rebuild text formats so the new language gets its lead font.
                m_ui.init(*m_renderer->painter());
            }
            break;
        }
        case ContextAction::ToggleHdr:
            handleSettingsAction(SettingsAction::Hdr);
            break;
        default:
            handleContextAction(item.action);
            break;
    }
}

const std::vector<ContextMenuItem>* App::contextListAt(int level) const {
    const std::vector<ContextMenuItem>* list = &m_contextItems;
    for (int i = 0; i < level; ++i) {
        if (i >= int(m_contextPath.size())) return nullptr;
        const int index = m_contextPath[size_t(i)];
        if (index < 0 || index >= int(list->size())) return nullptr;
        const ContextMenuItem& item = (*list)[size_t(index)];
        if (!item.hasChildren()) return nullptr;
        list = &item.children;
    }
    return list;
}

void App::setSpeedIndex(int index) {
    static const double kSpeeds[] = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};
    constexpr int count = int(sizeof(kSpeeds) / sizeof(kSpeeds[0]));

    index = std::clamp(index, 0, count - 1);
    if (m_player) m_player->setSpeed(kSpeeds[index]);

    wchar_t buffer[32]{};
    swprintf(buffer, 32, tr(Str::Format_Speed), kSpeeds[index]);
    showToast(buffer);
}

void App::setAspect(int mode) {
    const wchar_t* const kSpecs[] = {L"no", L"16:9", L"4:3", L"1:1", L"21:9",
                                            L"-1"};
    const wchar_t* const kLabels[] = {tr(Str::Aspect_Auto), tr(Str::Aspect_16_9), tr(Str::Aspect_4_3),
                                             tr(Str::Aspect_1_1), tr(Str::Aspect_21_9),
                                             tr(Str::Aspect_Stretch)};

    m_aspect = std::clamp(mode, 0, 5);
    if (m_player) m_player->setAspectOverride(kSpecs[m_aspect]);
    showToast(kLabels[m_aspect]);
}

void App::cycleRotation() {
    m_rotation = (m_rotation + 90) % 360;
    if (m_player) m_player->setRotation(m_rotation);

    wchar_t buffer[32]{};
    swprintf(buffer, 32, tr(Str::Format_Rotation), m_rotation);
    showToast(buffer);
}

void App::toggleAlwaysOnTop() {
    const bool next = !m_alwaysOnTop;
    if (!m_window->setAlwaysOnTop(next)) {
        showToast(tr(Str::AlwaysOnTopUnsupported));
        return;
    }
    m_alwaysOnTop = next;
    m_config.alwaysOnTop = m_alwaysOnTop;
    m_config.save();
    showToast(m_alwaysOnTop ? tr(Str::AlwaysOnTopOn) : tr(Str::AlwaysOnTopOff));
}

void App::loadSubtitleDialog() {
    if (!m_player) return;

    const std::vector<pal::FileFilter> filters = {
        {tr(Str::FileFilter_Subtitle), L"*.srt;*.ass;*.ssa;*.vtt;*.sub"},
        {tr(Str::FileFilter_All), L"*.*"},
    };
    const std::vector<std::wstring> files = pal::openFilesDialog(
        m_window->nativeHandle(), tr(Str::Command_LoadSubtitle), filters);
    if (files.empty()) return;

    const bool loaded = m_player->loadSubtitle(files[0]);
    showToast(loaded ? tr(Str::Toast_SubtitleLoaded) : tr(Str::Toast_SubtitleFailed));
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
            m_window->requestQuit();
            break;
        case ContextAction::None:
            break;
    }
}

void App::tooltipFor(Hit hit, std::wstring& label, std::wstring& shortcut) const {
    switch (hit) {
        case Hit::PlayPause:
            label = tr(Str::Menu_PlayPause);
            shortcut = tr(Str::Key_Space);
            break;
        case Hit::Prev:
            label = tr(Str::PrevEpisode);
            shortcut = L"PageUp";
            break;
        case Hit::SeekBack:
            label = tr(Str::Menu_Back10);
            shortcut = L"←";
            break;
        case Hit::SeekForward:
            label = tr(Str::Menu_Fwd10);
            shortcut = L"→";
            break;
        case Hit::Next:
            label = tr(Str::NextEpisode);
            shortcut = L"PageDown";
            break;
        case Hit::Stop:
            label = tr(Str::Abort);
            shortcut = L"X";
            break;
        case Hit::Timeline: {
            if (m_state.duration > 0.001 && !m_chapters.empty()) {
                const double seconds =
                    double(m_ui.timelineRatio(m_mouseDip.x)) * m_state.duration;
                const int chapter = chapterIndexAt(seconds);
                if (chapter >= 0) {
                    label = chapterTitle(chapter);
                    shortcut = formatChapterTime(m_chapters[size_t(chapter)].time);
                    break;
                }
            }
            label = tr(Str::Hint_Seek);
            shortcut = L"← / →";
            break;
        }
        case Hit::Volume:
            label = tr(Str::Volume);
            shortcut = L"↑ / ↓";
            break;
        case Hit::Mute:
            label = tr(Str::Mute);
            shortcut = L"Ctrl+M";
            break;
        case Hit::Fullscreen:
            label = tr(Str::Fullscreen);
            shortcut = L"F11";
            break;
        case Hit::Playlist:
            label = tr(Str::Playlist_Title);
            shortcut = L"L";
            break;
        case Hit::Settings:
            label = tr(Str::Settings);
            shortcut = L"Ctrl+,";
            break;
        default:
            break;
    }
}

void App::revealInExplorer(int index) {
    if (index < 0 || index >= int(m_playlist.size())) return;

    pal::revealInFileManager(m_playlist[size_t(index)]);
}

bool App::isSelected(const std::wstring& path) const {
    if (path.empty()) return false;
    for (const auto& selected : m_selection) {
        if (pal::equalsIgnoreCase(selected, path)) return true;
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
        if (pal::equalsIgnoreCase(*it, path)) {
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
            if (pal::equalsIgnoreCase(m_playlist[size_t(i)], m_currentPath)) {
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
            if (pal::equalsIgnoreCase(m_playlist[size_t(i)], m_currentPath)) {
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
                if (pal::equalsIgnoreCase(m_playlist[size_t(i)], m_currentPath)) {
                    m_playlistIndex = i;
                    break;
                }
            }
        }
    }

    m_playlistScroll =
        std::clamp(m_playlistScroll, 0.0f, m_ui.playlistMaxScroll(int(m_playlist.size())));
}

void App::onKeyDown(platform::Key key) {
    if (!m_player) return;

    if (key >= platform::Key::Digit0 && key <= platform::Key::Digit9 &&
        m_state.duration > 0.0) {
        const int digit = int(key) - int(platform::Key::Digit0);
        m_player->seek(m_state.duration * double(digit) / 10.0);
        return;
    }

    if (m_window->modifierDown(platform::Modifier::Ctrl)) {
        if (key == platform::Key::A && m_playlistOpen) {
            selectAll();
            return;
        }
        if (key == platform::Key::D) {
            addFavorite(m_currentPath);
            return;
        }
        if (key == platform::Key::Return) {
            toggleFullscreenPlus();
            return;
        }
        if (key == platform::Key::F1) {
            openMediaInfo();
            return;
        }
        if (key == platform::Key::Up && m_playlistOpen) {
            moveSelection(-1);
            return;
        }
        if (key == platform::Key::Down && m_playlistOpen) {
            moveSelection(1);
            return;
        }
        if (key == platform::Key::Left) {
            seekRelative(-30.0);
            return;
        }
        if (key == platform::Key::Right) {
            seekRelative(30.0);
            return;
        }
        if (key == platform::Key::M) {
            toggleMute();
            return;
        }
        if (key == platform::Key::W) {
            closeMedia();
            return;
        }
        if (key == platform::Key::Q) {
            m_window->requestQuit();
            return;
        }
    }

    switch (key) {
        case platform::Key::Space:
            resumeOrPlay();
            break;
        case platform::Key::X:
        case platform::Key::Backspace:
            stopPlayback();
            break;
        case platform::Key::PageUp:
            prevTrack();
            break;
        case platform::Key::PageDown:
            nextTrack();
            break;
        case platform::Key::Left:
            seekTo(std::clamp(float((m_state.position - 5.0) / std::max(m_state.duration, 0.001)),
                              0.0f, 1.0f));
            break;
        case platform::Key::Right:
            seekTo(std::clamp(float((m_state.position + 5.0) / std::max(m_state.duration, 0.001)),
                              0.0f, 1.0f));
            break;
        case platform::Key::Up:
            onWheel(platform::kWheelDelta);
            break;
        case platform::Key::Down:
            onWheel(-platform::kWheelDelta);
            break;
        case platform::Key::O:
            if (m_window->modifierDown(platform::Modifier::Ctrl)) {
                openFolderDialog();
            } else {
                openFileDialog();
            }
            break;
        case platform::Key::A:
            cycleAudio();
            break;
        case platform::Key::S:
            cycleSubtitle();
            break;
        case platform::Key::V:
            toggleSubtitles();
            break;
        case platform::Key::N:
            nextTrack();
            break;
        case platform::Key::P:
            prevTrack();
            break;
        case platform::Key::L:
            togglePlaylist();
            break;
        case platform::Key::BracketLeft:
            cycleSpeed(-1);
            break;
        case platform::Key::BracketRight:
            cycleSpeed(1);
            break;
        case platform::Key::Backslash:
            m_player->setSpeed(1.0);
            break;
        case platform::Key::Home:
            m_player->seek(0.0);
            m_state.position = 0.0;
            break;
        case platform::Key::End:
            if (m_state.duration > 0.0) {
                m_player->seek(m_state.duration);
                m_state.position = m_state.duration;
            }
            break;
        case platform::Key::F11:
            toggleFullscreen();
            break;
        // Function keys mirror the bottom of the context menu.
        case platform::Key::F1:
            openAbout();
            break;
        case platform::Key::F2:
            takeScreenshot();
            break;
        case platform::Key::F3:
            openFileDialog();
            break;
        case platform::Key::F4:
            closeMedia();
            break;
        case platform::Key::F5:
            toggleSettings();
            break;
        case platform::Key::F6:
            togglePlaylist();
            break;
        case platform::Key::F7:
            toggleControlBar();
            break;
        case platform::Key::Period:
            stepFrame();
            break;
        case platform::Key::Z:
            adjustSubtitleDelay((m_window->modifierDown(platform::Modifier::Shift)) ? 0.1 : -0.1);
            break;
        case platform::Key::C:
            adjustAudioDelay((m_window->modifierDown(platform::Modifier::Shift)) ? 0.1 : -0.1);
            break;
        case platform::Key::Delete:
            if (m_playlistOpen) {
                removeSelected();
            }
            break;
        case platform::Key::F:
        case platform::Key::Return:
            toggleFullscreen();
            break;
        case platform::Key::Escape:
            if (m_infoOpen) {
                m_infoOpen = false;
            } else if (m_contextOpen) {
                m_contextOpen = false;
                m_contextPath.clear();
            } else if (m_menuOpen) {
                m_menuOpen = false;
            } else if (m_settingsOpen) {
                toggleSettings();
            } else if (m_fullscreen) {
                toggleFullscreen();
            } else if (!m_selection.empty()) {
                clearSelection();
            }
            break;
        case platform::Key::Comma:
            if (m_window->modifierDown(platform::Modifier::Ctrl)) {
                toggleSettings();
            }
            break;
        default:
            break;
    }
}

void App::onDropFiles(const std::vector<std::wstring>& dropped, int dropX, int dropY) {
    const gfx::Point dip = toDip(dropX, dropY);
    const bool ontoPlaylist = m_playlistOpen && !m_settingsOpen &&
                              m_ui.playlistContains(dip.x, dip.y);

    std::vector<std::wstring> files;
    std::vector<std::wstring> folders;

    for (const auto& path : dropped) {
        std::error_code ec;
        if (std::filesystem::is_directory(pal::pathFromString(path), ec)) {
            folders.emplace_back(path);
        } else if (isSubtitleFile(path)) {
            m_player->loadSubtitle(path);
            m_subtitlesVisible = true;
            m_player->setSubtitleVisible(true);
        } else {
            files.emplace_back(path);
        }
    }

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
                              return pal::naturalCompare(a, b) < 0;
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
    std::wstring ext =
        pal::pathToString(pal::pathFromString(path).extension());
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return ext == L".srt" || ext == L".ass" || ext == L".ssa" || ext == L".vtt" ||
           ext == L".sub";
}

bool App::isVideoFile(const std::wstring& path) {
    std::wstring ext =
        pal::pathToString(pal::pathFromString(path).extension());
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](wchar_t c) { return wchar_t(std::towlower(c)); });

    const wchar_t* const kExtensions[] = {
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

    if (!finalizeCurrentProgress()) {
        saveResume();
    }

    double start = 0.0;
    if (m_config.resumeEnabled) {
        start = m_config.resumePosition(path);
    }

    // hwdec is picked when a file is loaded, so set the preference first.
    m_player->setHardwareDecoding(HwDecMode(std::clamp(m_hwdecIndex, 0, 2)));
    if (!m_player->openAt(path, start)) return;
    m_currentPath = path;
    m_chapters.clear();
    m_lastChapterIndex = -1;
    m_state.chapters.clear();
    pushRecent(path);
    m_config.save();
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
        if (pal::equalsIgnoreCase(series[size_t(i)], path)) {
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
    m_playlistOpen = !m_playlistOpen;
    if (!m_playlistOpen) {
        m_menuOpen = false;
    } else if (m_playlistIndex >= 0) {
        m_playlistScroll = m_ui.scrollForIndex(m_playlistIndex, int(m_playlist.size()));
    }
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
        case SettingsAction::Decoder:
            openSettingsDropdown(SettingsAction::Decoder);
            break;
        case SettingsAction::AudioDevice:
            openSettingsDropdown(SettingsAction::AudioDevice);
            break;
        case SettingsAction::AudioTrack:
            openSettingsDropdown(SettingsAction::AudioTrack);
            break;
        case SettingsAction::SubtitleTrack:
            openSettingsDropdown(SettingsAction::SubtitleTrack);
            break;
        case SettingsAction::Channel:
            openSettingsDropdown(SettingsAction::Channel);
            break;
        case SettingsAction::Hdr: {
            if (!m_renderer->hdrAvailable()) break;
            const bool next = !m_renderer->hdrEnabled();
            if (m_renderer->setHdrEnabled(next)) {
                m_config.hdrEnabled = next;
                if (m_player) {
                    m_player->setOutputFormat(next ? PixelFormat::Rgb10A2
                                                   : PixelFormat::Bgra8);
                }
                m_config.save();
            }
            break;
        }
        case SettingsAction::FontFamily:
            openSettingsDropdown(SettingsAction::FontFamily);
            break;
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
        case SettingsAction::AlwaysOnTop:
            toggleAlwaysOnTop();
            break;
        case SettingsAction::Association: {
            if (m_config.associationRegistered) {
                pal::unregisterFileAssociations();
            } else {
                pal::registerFileAssociations(pal::executablePath());
            }
            m_config.associationRegistered = pal::areFileAssociationsRegistered();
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
    const std::vector<pal::FileFilter> filters = {
        {tr(Str::FileFilter_Video),
         L"*.mp4;*.mkv;*.avi;*.mov;*.webm;*.flv;*.ts;*.m4v;*.mpg;*.wmv"},
        {tr(Str::FileFilter_All), L"*.*"},
    };

    const std::vector<std::wstring> files = pal::openFilesDialog(
        m_window->nativeHandle(), tr(Str::Command_OpenVideo), filters);

    if (files.size() == 1) {
        openSingleOrSeries(files[0]);
    } else if (!files.empty()) {
        openFiles(files, 0);
    }
}

void App::openFolderDialog() {
    const std::wstring folder =
        pal::pickFolderDialog(m_window->nativeHandle(), tr(Str::Command_OpenFolder));
    if (!folder.empty()) scanFolder(folder);
}

void App::collectVideos(const std::wstring& folder, std::vector<std::wstring>& out) const {
    std::error_code ec;
    std::filesystem::recursive_directory_iterator it(pal::pathFromString(folder), ec);
    const std::filesystem::recursive_directory_iterator end;

    while (!ec && it != end && out.size() < 5000) {
        std::error_code entryEc;
        if (it->is_regular_file(entryEc) &&
            isVideoFile(pal::pathToString(it->path()))) {
            out.push_back(pal::pathToString(it->path()));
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
                  return pal::naturalCompare(a, b) < 0;
              });

    openFiles(files, 0);
}

void App::insertIntoPlaylist(const std::vector<std::wstring>& files, int index) {
    if (!m_player) return;

    std::vector<std::wstring> additions;
    for (const auto& file : files) {
        if (isSubtitleFile(file)) continue;

        bool exists = false;
        for (const auto& existing : m_playlist) {
            if (pal::equalsIgnoreCase(existing, file)) {
                exists = true;
                break;
            }
        }
        if (exists) continue;

        bool duplicated = false;
        for (const auto& added : additions) {
            if (pal::equalsIgnoreCase(added, file)) {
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
            if (pal::equalsIgnoreCase(m_playlist[size_t(i)], current)) {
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

void App::toggleMaximize() { m_window->toggleMaximize(); }

void App::toggleFullscreen() {
    if (!m_fullscreen) {
        m_window->enterFullscreen();
        m_fullscreen = true;
    } else {
        m_window->leaveFullscreen();
        m_fullscreen = false;

        // Leaving "全屏+" restores whatever chrome was visible before it.
        if (m_plusFullscreen) {
            m_plusFullscreen = false;
            m_showControlBar = m_savedPlusControls;
            m_showTitleBar = m_savedPlusTitle;
        }
    }
}

void App::seekTo(float ratio) {
    if (!m_player) return;
    ratio = std::clamp(ratio, 0.0f, 1.0f);
    const double target = double(ratio) * m_state.duration;
    m_player->seek(target);
    m_state.position = target;
}

// ---------------------------------------------------------------- events --

void App::onPaint() {
    // The UI is redrawn every frame from run(); a paint request only needs the
    // invalidated region cleared, which the platform already did.
}

void App::onDpiChanged(float dpi) {
    m_dpi = dpi;
}

void App::onClose() { m_running = false; }

void App::onRightDown(int x, int y) {
    m_mouseDip = toDip(x, y);
    m_menuOpen = false;
    m_contextOpen = false;
    m_infoOpen = false;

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
            return;
        }
    }

    buildContextMenu(m_mouseDip.x, m_mouseDip.y);
}

void App::onDoubleClick(int x, int y) {
    m_mouseDip = toDip(x, y);

    if (!m_fullscreen) {
        if (m_playlistOpen) {
            const int row = m_ui.playlistIndexAt(m_mouseDip.x, m_mouseDip.y);
            if (row >= 0 && row < int(m_playlist.size())) {
                selectOnly(row);
                playIndex(row);
                return;
            }
        }

        if (m_ui.titleButtonAt(m_mouseDip.x, m_mouseDip.y) == TitleButton::None &&
            m_mouseDip.y < m_ui.titleBarHeight()) {
            toggleMaximize();
            return;
        }
    }

    // Double-click on the video surface toggles play/pause.
    if (m_ui.hitTest(m_mouseDip.x, m_mouseDip.y) == Hit::None) {
        resumeOrPlay();
    }
}

// Frameless hit test: only the resize border is decided here; everything else
// (caption drag, title buttons) is handled by the app's own mouse handling.
platform::Region App::regionAt(int x, int y) {
    if (m_fullscreen || m_window->isMaximized()) return platform::Region::Client;

    int clientWidth = 0;
    int clientHeight = 0;
    m_window->clientSize(clientWidth, clientHeight);
    const int border = int(8.0f * m_dpi / 96.0f);

    const bool left = x < border;
    const bool right = x >= clientWidth - border;
    const bool top = y < border;
    const bool bottom = y >= clientHeight - border;

    if (top && left) return platform::Region::BorderTopLeft;
    if (top && right) return platform::Region::BorderTopRight;
    if (bottom && left) return platform::Region::BorderBottomLeft;
    if (bottom && right) return platform::Region::BorderBottomRight;
    if (left) return platform::Region::BorderLeft;
    if (right) return platform::Region::BorderRight;
    if (top) return platform::Region::BorderTop;
    if (bottom) return platform::Region::BorderBottom;
    return platform::Region::Client;
}

platform::Cursor App::cursorAt(int x, int y) {
    if (m_drag == Drag::Dock) return platform::Cursor::ResizeWE;

    const gfx::Point dip = toDip(x, y);
    if (m_ui.dockSplitterAt(dip.x, dip.y)) return platform::Cursor::ResizeWE;
    return platform::Cursor::Arrow;
}
