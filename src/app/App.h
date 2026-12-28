#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/Config.h"
#include "core/MediaProbe.h"

#include "gfx/Renderer.h"
#include "platform/MediaSession.h"
#include "platform/Window.h"
#include "player/IPlayer.h"
#include "ui/Ui.h"

class App : public platform::WindowEvents {
public:
    bool init(const std::vector<std::wstring>& initialFiles = {});
    int run();
    void shutdown();
    // User-facing reason when init() returns false (empty if none was recorded).
    [[nodiscard]] const std::wstring& startupError() const { return m_startupError; }

private:
    // platform::WindowEvents
    void onResize(int width, int height) override;
    void onPaint() override;
    void onMouseMove(int x, int y) override;
    void onLeftDown(int x, int y) override;
    void onLeftUp(int x, int y) override;
    void onRightDown(int x, int y) override;
    void onDoubleClick(int x, int y) override;
    void onWheel(int delta) override;
    void onKeyDown(platform::Key key) override;
    void onDropFiles(const std::vector<std::wstring>& files, int x, int y) override;
    void onDpiChanged(float dpi) override;
    void onClose() override;
    platform::Region regionAt(int x, int y) override;
    platform::Cursor cursorAt(int x, int y) override;

    void updateFrame(float dt);
    void renderFrame();
    void openMedia(const std::wstring& path);
    void loadMedia(const std::wstring& path);
    void openSingleOrSeries(const std::wstring& path);
    void openFiles(const std::vector<std::wstring>& files, int startIndex);
    void insertIntoPlaylist(const std::vector<std::wstring>& files, int index);
    void collectVideos(const std::wstring& folder, std::vector<std::wstring>& out) const;
    void playIndex(int index);
    void nextTrack();
    void prevTrack();
    void togglePlaylist();
    void toggleSettings();
    void handleSettingsAction(SettingsAction action);
    void openFileDialog();
    void openFolderDialog();
    void scanFolder(const std::wstring& folder);
    void toggleFullscreen();
    void toggleMaximize();
    void seekTo(float ratio);

    void saveResume();
    void savePlaylist();
    void restorePlaylist();
    void applyPlayerSettings();

    void cycleAudio();
    void cycleSubtitle();
    void toggleSubtitles();
    void seekRelative(double delta);
    int chapterIndexAt(double seconds) const;
    std::wstring chapterTitle(int index) const;
    void jumpToChapter(int index);
    void resumeOrPlay();
    void stopPlayback();
    // Pushes playback state/metadata to the desktop media session (MPRIS).
    void syncMediaSession();
    void toggleMute();
    void closeMedia();
    void cycleSpeed(int direction);
    void setSpeedIndex(int index);
    void setAspect(int mode);
    void cycleRotation();
    void toggleAlwaysOnTop();
    void loadSubtitleDialog();
    void takeScreenshot();
    std::wstring screenshotPath() const;
    void adjustSubtitleDelay(double delta);
    void adjustAudioDelay(double delta);
    void resetDelays();
    void showToast(const std::wstring& text);
    std::wstring speedLabel() const;
    // Context menu: build the item tree for the current state, execute the
    // action attached to a leaf, and walk the hovered submenu chain.
    void buildContextMenu(float x, float y);
    void handleContextAction(ContextAction action);
    void executeContextItem(const ContextMenuItem& item);
    const std::vector<ContextMenuItem>* contextListAt(int level) const;

    // PotPlayer-style extras.
    // Favorites / recent lists are stored in Config and edited here.
    void addFavorite(const std::wstring& path);
    void pushRecent(const std::wstring& path);
    void openRecentIndex(int index);
    void openFavoriteIndex(int index);
    // Modal info cards.
    void openMediaInfo();
    void openAbout();
    // Chrome / skin.
    void toggleControlBar();
    void toggleTitleBar();
    void setAccentIndex(int index);
    void resetLayout();
    // Window placement.
    void setWindowPosition(int preset);
    void moveToMonitor(int index);
    int currentMonitorIndex() const;
    void toggleFullscreenPlus();
    // Picture / sound post-processing; backend may ignore these.
    void stepFrame();
    void setRotation(int degrees);
    void toggleFlip(bool horizontal);
    void toggleDeinterlace();
    // property: 0 brightness, 1 contrast, 2 saturation, 3 gamma; delta 0 resets.
    void adjustEqualizer(int property, int delta);
    void resetEqualizer();
    void setAudioChannelMode(int mode);
    void toggleVideoFilter(int which);
    // Decoder preference and audio output routing.
    void setHardwareDecode(int index);
    void reloadForDecoderChange();
    void selectAudioDevice(int index);
    // Anchors a popup menu under a settings pill.
    void openSettingsDropdown(SettingsAction action);
    // Persists progress before switching files; near-the-end counts as done.
    // Returns true when the file was marked finished (resume should be skipped).
    bool finalizeCurrentProgress();
    // Subtitle / audio numeric tweaks.
    void setSubtitleFontSize(int delta);
    void setSubtitleFont(int index);
    void setSubtitleDelaySeconds(double seconds);
    void setAudioDelaySeconds(double seconds);
    void adjustVolume(double delta);
    void setVolumePercent(double percent);
    // Maintenance.
    void openConfigFolder();
    void resetAllSettings();
    void tooltipFor(Hit hit, std::wstring& label, std::wstring& shortcut) const;
    void movePlaylistItem(int from, int to);
    void removePlaylistItem(int index);
    void revealInExplorer(int index);

    bool isSelected(const std::wstring& path) const;
    void clearSelection();
    void selectOnly(int index);
    void toggleSelection(int index);
    void selectRange(int from, int to);
    void selectAll();
    void moveSelection(int delta);
    void moveSelectionTo(int dropIndex);
    void removeSelected();
    static bool isSubtitleFile(const std::wstring& path);
    static bool isVideoFile(const std::wstring& path);

    gfx::Point toDip(int x, int y) const;

    std::wstring m_startupError;
    std::unique_ptr<platform::IWindow> m_window;
    std::unique_ptr<gfx::Renderer> m_renderer;
    Ui m_ui;
    std::unique_ptr<IPlayer> m_player;
    std::unique_ptr<platform::IMediaSession> m_mediaSession;

    float m_dpi = 96.0f;
    UiState m_state;
    gfx::Point m_mouseDip{};
    int m_lastMouseX = INT_MIN;
    int m_lastMouseY = INT_MIN;

    bool m_running = true;
    bool m_fullscreen = false;

    enum class Drag { None, Timeline, Volume, Playlist, External, Dock, Window };
    Drag m_drag = Drag::None;
    // Set when a drag starts on a maximized title bar: restore only once the
    // cursor actually moves, so a plain click does not un-maximize.
    bool m_restoreOnDrag = false;

    float m_idle = 0.0f;
    float m_controlsAlpha = 1.0f;
    // Grace period after leaving a control so hover/visibility does not flap
    // when the cursor straddles a button edge.
    float m_hoverRelease = 0.0f;
    float m_elapsed = 0.0f;
    bool m_subtitlesVisible = true;

    std::vector<std::wstring> m_playlist;
    int m_playlistIndex = -1;
    float m_playlistScroll = 0.0f;
    float m_playlistAlpha = 0.0f;
    float m_dockWidth = 0.0f;
    float m_dockTarget = 320.0f;
    float m_dockDragStartX = 0.0f;
    float m_dockDragStartWidth = 320.0f;
    platform::PointI m_windowDragStart{};
    platform::RectI m_windowDragRect{};
    bool m_playlistOpen = false;
    bool m_endedHandled = false;
    bool m_settingsOpen = false;
    float m_settingsAlpha = 0.0f;
    int m_dragRow = -1;
    int m_dropRow = -1;
    float m_dragStartY = 0.0f;
    float m_dragStartX = 0.0f;
    bool m_dragMoved = false;
    std::wstring m_externalPath;
    int m_externalIndex = -1;
    std::vector<std::wstring> m_selection;
    int m_selectionAnchor = -1;

    Config m_config;
    std::wstring m_currentPath;
    std::vector<ChapterInfo> m_chapters;
    int m_lastChapterIndex = -1;
    double m_lastResumeSave = 0.0;

    MediaProbe m_mediaProbe;

    bool m_menuOpen = false;
    int m_menuIndex = -1;
    float m_menuX = 0.0f;
    float m_menuY = 0.0f;

    bool m_contextOpen = false;
    float m_contextX = 0.0f;
    float m_contextY = 0.0f;
    std::vector<ContextMenuItem> m_contextItems;
    // Hovered index per menu level, shared with UiState::contextPath.
    std::vector<int> m_contextPath;

    // Chrome visibility / skin, persisted in Config.
    bool m_showControlBar = true;
    bool m_showTitleBar = true;
    int m_accentIndex = 0;
    std::vector<std::wstring> m_subtitleFonts;
    // "全屏+" remembers the chrome state to restore when leaving fullscreen.
    bool m_plusFullscreen = false;
    bool m_savedPlusControls = true;
    bool m_savedPlusTitle = true;

    // Modal info card ("属性" / "关于") content.
    bool m_infoOpen = false;
    std::wstring m_infoTitle;
    std::vector<std::pair<std::wstring, std::wstring>> m_infoRows;
    std::wstring m_infoHint;

    // Post-processing state mirrored from the menu check marks.
    bool m_flipH = false;
    bool m_flipV = false;
    bool m_deinterlace = false;
    bool m_sharpen = false;
    bool m_denoise = false;
    int m_audioChannels = 0;            // AudioChannelMode
    int m_equalizer[4] = {0, 0, 0, 0};  // brightness, contrast, saturation, gamma

    // Decoder preference (HwDecMode) and the audio devices shown in the menu.
    int m_hwdecIndex = 0;
    std::vector<AudioDeviceInfo> m_audioDevices;
    std::wstring m_audioDeviceLabel;  // current output, for the settings card

    bool m_loopPlaylist = false;
    bool m_shuffle = false;
    bool m_alwaysOnTop = false;
    int m_aspect = 0;
    int m_rotation = 0;

    int m_tooltipKey = -1;
    float m_tooltipTime = 0.0f;

    double m_subtitleDelay = 0.0;
    double m_audioDelay = 0.0;
    std::wstring m_toastText;
    float m_toastTimer = 0.0f;
    float m_toastAlpha = 0.0f;

    // Seconds from a monotonic clock, for the frame delta.
    double m_lastTick = 0.0;
};
