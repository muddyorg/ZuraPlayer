#pragma once

#include <memory>

#include "gfx/Painter.h"

#include <string>
#include <utility>
#include <vector>

// Tiny geometry helpers so the layout code can build shapes inline instead of
// spelling out an aggregate initialiser at every call site. Backend-neutral.
namespace ui {

inline gfx::Rect RectF(float left, float top, float right, float bottom) {
    return gfx::Rect{left, top, right, bottom};
}

inline gfx::RoundedRect RoundedRect(const gfx::Rect& rect, float radiusX, float radiusY) {
    return gfx::RoundedRect{rect, radiusX, radiusY};
}

inline gfx::Ellipse Ellipse(gfx::Point center, float radiusX, float radiusY) {
    return gfx::Ellipse{center, radiusX, radiusY};
}

inline gfx::Point Point2F(float x, float y) { return gfx::Point{x, y}; }

}  // namespace ui


enum class SettingsAction {
    None,
    FontDown,
    FontUp,
    FontFamily,
    Color,
    Background,
    Border,
    Resume,
    Hdr,
    AlwaysOnTop,
    Association,
    // Playback column: each row cycles through its choices.
    Decoder,
    AudioDevice,
    AudioTrack,
    SubtitleTrack,
    Channel,
    Close,
};

enum class MenuAction {
    None,
    Play,
    MoveUp,
    MoveDown,
    Remove,
    SelectAll,
    ClearSelection,
    Reveal,
    ClearAll,
};

// Everything the UI needs to draw one frame. The App owns this and feeds it
// from the active IPlayer each tick.
enum class ContextAction {
    None,
    PlayPause,
    Stop,
    Prev,
    Next,
    OpenFile,
    OpenFolder,
    Speed,
    Audio,
    Subtitle,
    Screenshot,
    ResetDelays,
    Fullscreen,
    Settings,
    Exit,
    SetSpeed,
    LoopToggle,
    ShuffleToggle,
    Aspect,
    Rotate,
    AlwaysOnTop,
    SubtitleToggle,
    LoadSubtitle,
    SubtitleDelayDown,
    SubtitleDelayUp,
    SelectAudio,
    SelectSubtitle,

    // Added for the PotPlayer-style menu.
    CloseMedia,
    // Open recent / favorites: id is the index into Config::recent/favorites.
    RecentFile,
    FavoriteFile,
    AddFavorite,
    ClearFavorites,
    ClearRecent,
    // Chrome visibility toggles.
    ToggleControlBar,
    ToggleTitleBar,
    TogglePlaylist,
    // Playback: seek actions use id = seconds; SeekStart/End ignore it.
    StepFrame,
    SeekBackward,
    SeekForward,
    SeekStart,
    SeekEnd,
    // Chapters: id is the index into the backend's chapter list.
    SelectChapter,
    // Subtitles: delay-style actions use id = milliseconds.
    SetSubtitleDelay,
    SubtitleFontSize,
    SubtitleFont,
    SubtitleColor,
    SubtitleBackground,
    SubtitleBorder,
    // Picture: SetRotation uses id = degrees; flips are toggles.
    SetRotation,
    FlipHorizontal,
    FlipVertical,
    Deinterlace,
    // Equalizer: id = property * 3 + operation (0 = -5, 1 = +5, 2 = reset),
    // or -1 to reset every component.
    Equalizer,
    // Audio: channel uses id = AudioChannelMode, volume uses percentages.
    AudioChannel,
    ToggleMute,
    VolumeDelta,
    SetVolume,
    AudioDelay,
    // Audio output device: id indexes App's cached audioDevices() list.
    SelectAudioDevice,
    // Decoding preference: id = HwDecMode (0 auto, 1 D3D11VA, 2 software).
    SetHardwareDecode,
    // Filters / theme / layout.
    VideoFilterToggle,
    AccentColor,
    ResetLayout,
    // Window: nine-cell position id, monitor index, borderless plus-fullscreen.
    WindowPosition,
    MonitorSelect,
    FullscreenPlus,
    // Modal info cards and maintenance.
    ShowInfo,
    ShowAbout,
    OpenConfigFolder,
    ResetSettings,
    Language,
    ToggleHdr,
};

// One entry of the self-drawn context menu. Items with `children` render a
// submenu instead of firing `action`; `shortcut` is the right-aligned key hint
// and `checked` draws the accent tick.
struct ContextMenuItem {
    std::wstring label;
    std::wstring shortcut;
    ContextAction action = ContextAction::None;
    bool enabled = true;
    bool separatorBefore = false;
    bool checked = false;
    // Action-specific payload. Convention is documented where it is consumed
    // (speed index, track id, milliseconds, style property, ...).
    int id = -1;
    std::vector<ContextMenuItem> children;

    bool operator==(const ContextMenuItem& other) const = default;

    [[nodiscard]] bool hasChildren() const { return !children.empty(); }
};

struct UiChapter {
    double time = 0.0;
    std::wstring title;

    bool operator==(const UiChapter& other) const = default;
};

struct UiState {
    bool hasMedia = false;
    bool playing = false;
    double position = 0.0;
    double duration = 0.0;
    // Chapter start markers drawn on the timeline; titles are used by the
    // menu/tooltip code in App, not rasterized by Ui.
    std::vector<UiChapter> chapters;
    double volume = 100.0;
    bool muted = false;
    double speed = 1.0;
    std::wstring title;
    std::wstring decoder;

    // Animated 0..1 hover values, eased by the App.
    float hoverPlay = 0.0f;
    float hoverBar = 0.0f;
    float hoverVolume = 0.0f;
    float hoverMute = 0.0f;
    float hoverFullscreen = 0.0f;
    float hoverPlaylist = 0.0f;
    float hoverSettings = 0.0f;
    int transportHover = -1;

    bool dragging = false;
    float controlsAlpha = 1.0f;
    float time = 0.0f;

    bool fullscreen = false;
    bool maximized = false;
    float hoverMinimize = 0.0f;
    float hoverMaximize = 0.0f;
    float hoverClose = 0.0f;

    // Playlist panel.
    bool showPlaylist = false;
    float playlistAlpha = 0.0f;
    float dockWidth = 0.0f;
    std::vector<std::wstring> playlist;
    int playlistIndex = -1;
    int playlistHover = -1;
    float playlistScroll = 0.0f;
    int playlistDragRow = -1;
    int playlistDropRow = -1;
    std::vector<uint8_t> playlistSelected;
    // Per-row media facts: duration in seconds (0 = unknown) and watched
    // fraction (0..1, negative = unknown).
    std::vector<double> playlistDurations;
    std::vector<float> playlistProgress;

    bool showSettings = false;
    float settingsAlpha = 0.0f;
    int subFontSize = 44;
    std::wstring subFont;
    unsigned subColor = 0xFFFFFF;
    bool subBackground = true;
    bool subBorder = true;
    bool resumeEnabled = true;
    bool hdrEnabled = false;
    bool hdrAvailable = false;
    bool alwaysOnTop = false;
    bool associationRegistered = false;
    // Playback column values, shown as cycling pills in the settings card.
    int decoderMode = 0;
    std::wstring audioDeviceLabel;
    std::wstring audioTrackLabel;
    std::wstring subtitleTrackLabel;
    int channelMode = 0;
    SettingsAction settingsHover = SettingsAction::None;
    // Eased 0..1 hover emphasis for panels whose hover target is discrete.
    float settingsHoverF = 0.0f;
    float playlistHoverF = 0.0f;
    float contextHoverF = 0.0f;

    bool showMenu = false;
    float menuX = 0.0f;
    float menuY = 0.0f;
    int menuIndex = -1;
    int menuSelectionCount = 0;

    // Context menu. contextPath holds the hovered index at each level, starting
    // from the root: [section, child, ...]. Panels are drawn for every entry in
    // the path plus one more when the deepest item opens a submenu.
    bool showContextMenu = false;
    float contextX = 0.0f;
    float contextY = 0.0f;
    std::vector<ContextMenuItem> contextItems;
    std::vector<int> contextPath;

    // Chrome visibility and the active skin's accent pair (base + hover).
    bool showControlBar = true;
    bool showTitleBar = true;
    unsigned accent = 0x7C6CFF;
    unsigned accentHi = 0xA89BFF;

    // Modal info card shared by "属性" and "关于": title, label/value rows and
    // an optional footer hint.
    bool showInfo = false;
    std::wstring infoTitle;
    std::vector<std::pair<std::wstring, std::wstring>> infoRows;
    std::wstring infoHint;

    bool showTooltip = false;
    std::wstring tooltipText;
    std::wstring tooltipShortcut;
    float tooltipX = 0.0f;
    float tooltipY = 0.0f;

    std::wstring toastText;
    float toastAlpha = 0.0f;

    // Compares everything that can change rendered UI pixels. Dynamic fields
    // are skipped when they cannot be seen: `time` only drives the no-video
    // animated backdrop, and `position` only affects the control bar (drawn
    // while control bar visibility is on and controlsAlpha > 0.01).
    [[nodiscard]] bool equalsForRedraw(const UiState& other, bool backdropAnimated) const;
};

enum class Hit {
    None,
    PlayPause,
    Prev,
    SeekBack,
    SeekForward,
    Next,
    Stop,
    Timeline,
    Volume,
    Mute,
    Fullscreen,
    Playlist,
    Settings,
};

enum class TitleButton {
    None,
    Minimize,
    Maximize,
    Close,
};

// Immediate-mode-ish renderer for the whole chrome (control bar, timeline).
// Layout is computed every frame in DIPs and cached so hit testing stays in
// sync with what the user actually sees.
class Ui {
public:
    void init(gfx::Painter& painter);

    // Video layer: opaque backdrop, wordmark and title.
    void drawBackdrop(gfx::Painter& p, const UiState& s, gfx::Rect bounds);

    // UI layer: translucent control bar drawn over the video layer.
    void draw(gfx::Painter& p, const UiState& s, gfx::Rect bounds);

    [[nodiscard]] Hit hitTest(float x, float y) const;
    [[nodiscard]] float timelineRatio(float x) const;
    [[nodiscard]] float volumeRatio(float x) const;

    // Index of the playlist row under the point, or -1.
    [[nodiscard]] int playlistIndexAt(float x, float y) const;
    [[nodiscard]] int playlistDropIndex(float y, int count) const;
    [[nodiscard]] float playlistMaxScroll(int count) const;
    // Scroll offset that places the given row near the viewport center.
    [[nodiscard]] float scrollForIndex(int index, int count) const;
    [[nodiscard]] TitleButton titleButtonAt(float x, float y) const;
    [[nodiscard]] float titleBarHeight() const { return m_titleBarHeight; }
    [[nodiscard]] SettingsAction settingsHit(float x, float y) const;
    [[nodiscard]] bool settingsContains(float x, float y) const;
    // Rect of a settings row's value control, used to anchor its dropdown.
    [[nodiscard]] gfx::Rect settingsControlRect(SettingsAction action) const;

    [[nodiscard]] MenuAction menuHit(float x, float y) const;
    [[nodiscard]] bool menuContains(float x, float y) const;
    // Multi-level context menu hit testing. Levels are indexed from the root
    // (0); overlapping panels resolve to the topmost (last drawn) level.
    [[nodiscard]] int contextLevelAt(float x, float y) const;
    [[nodiscard]] int contextItemAt(int level, float x, float y) const;
    [[nodiscard]] int contextLevelCount() const { return int(m_contextLevels.size()); }
    [[nodiscard]] bool contextContains(float x, float y) const;
    [[nodiscard]] bool dockSplitterAt(float x, float y) const;
    [[nodiscard]] bool playlistContains(float x, float y) const;

private:
    void layout(const UiState& s, gfx::Rect bounds);
    void drawBar(gfx::Painter& p, const UiState& s);
    void drawPlaylist(gfx::Painter& p, const UiState& s);
    void drawTitleBar(gfx::Painter& p, const UiState& s);
    void drawSettings(gfx::Painter& p, const UiState& s);
    void drawMenu(gfx::Painter& p, const UiState& s);
    void drawContextMenu(gfx::Painter& p, const UiState& s);
    void drawInfo(gfx::Painter& p, const UiState& s);
    void drawTooltip(gfx::Painter& p, const UiState& s);
    void drawToast(gfx::Painter& p, const UiState& s);
    gfx::Painter* m_painter = nullptr;
    std::unique_ptr<gfx::TextFormat> m_fmtBody;
    std::unique_ptr<gfx::TextFormat> m_fmtSmall;
    std::unique_ptr<gfx::TextFormat> m_fmtIcon;
    std::unique_ptr<gfx::TextFormat> m_fmtIconSmall;
    std::unique_ptr<gfx::TextFormat> m_fmtIconTiny;
    std::unique_ptr<gfx::TextFormat> m_fmtTitle;
    std::unique_ptr<gfx::TextFormat> m_fmtBrand;
    std::unique_ptr<gfx::TextFormat> m_fmtHero;
    std::unique_ptr<gfx::TextFormat> m_fmtHint;
    std::unique_ptr<gfx::TextFormat> m_fmtHeader;
    std::unique_ptr<gfx::TextFormat> m_fmtRight;

    // Cached layout in DIPs.
    gfx::Rect m_bounds{};
    gfx::Rect m_playRect{};
    gfx::Rect m_prevRect{};
    gfx::Rect m_backRect{};
    gfx::Rect m_fwdRect{};
    gfx::Rect m_nextRect{};
    gfx::Rect m_stopRect{};
    gfx::Rect m_timelineRect{};
    gfx::Rect m_volumeRect{};
    gfx::Rect m_muteRect{};
    gfx::Rect m_fullRect{};
    gfx::Rect m_playlistButtonRect{};
    gfx::Rect m_playlistPanelRect{};
    gfx::Rect m_titleMinRect{};
    gfx::Rect m_titleMaxRect{};
    gfx::Rect m_titleCloseRect{};
    gfx::Rect m_settingsButtonRect{};

    gfx::Rect m_settingsRect{};
    gfx::Rect m_settingsClose{};
    gfx::Rect m_settingsFontDown{};
    gfx::Rect m_settingsFontUp{};
    gfx::Rect m_settingsFontFamily{};
    gfx::Rect m_settingsColor{};
    gfx::Rect m_settingsBackground{};
    gfx::Rect m_settingsBorder{};
    gfx::Rect m_settingsResume{};
    gfx::Rect m_settingsHdr{};
    gfx::Rect m_settingsAlwaysOnTop{};
    gfx::Rect m_settingsAssociation{};
    gfx::Rect m_settingsDecoder{};
    gfx::Rect m_settingsAudioDevice{};
    gfx::Rect m_settingsAudioTrack{};
    gfx::Rect m_settingsSubtitleTrack{};
    gfx::Rect m_settingsChannel{};

    float m_barTop = 0.0f;
    float m_centerY = 0.0f;
    float m_contentRight = 0.0f;
    float m_timeX = 0.0f;
    float m_playRadius = 22.0f;
    float m_volumeLeft = 0.0f;
    float m_volumeRight = 0.0f;
    float m_alpha = 1.0f;

    float m_playlistContentTop = 0.0f;
    float m_playlistContentBottom = 0.0f;
    float m_playlistScroll = 0.0f;
    float m_playlistAlpha = 0.0f;
    float m_titleBarHeight = 0.0f;
    float m_settingsAlpha = 0.0f;

    gfx::Rect m_menuRect{};
    gfx::Rect m_menuPlay{};
    gfx::Rect m_menuMoveUp{};
    gfx::Rect m_menuMoveDown{};
    gfx::Rect m_menuRemove{};
    gfx::Rect m_menuSelectAll{};
    gfx::Rect m_menuClearSelection{};
    gfx::Rect m_menuReveal{};
    gfx::Rect m_menuClearAll{};

    // One panel of the context menu, as laid out during the last draw. Items
    // are the clickable rows in the same order as the item list.
    struct ContextLevel {
        gfx::Rect rect{};
        std::vector<gfx::Rect> items;
    };
    std::vector<ContextLevel> m_contextLevels;

    // Mirrors of the accent/visibility state, refreshed in draw()/drawBackdrop()
    // so every widget and hit test sees the same values.
    unsigned m_accent = 0x7C6CFF;
    unsigned m_accentHi = 0xA89BFF;
    bool m_controlBarVisible = true;
    bool m_titleBarVisible = true;
};
