#pragma once

#include <windows.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <string>
#include <map>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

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
    Library,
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
    ToggleMediaLibrary,
    // Playback: seek actions use id = seconds; SeekStart/End ignore it.
    StepFrame,
    SeekBackward,
    SeekForward,
    SeekStart,
    SeekEnd,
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

    [[nodiscard]] bool hasChildren() const { return !children.empty(); }
};

struct UiState {
    bool hasMedia = false;
    bool playing = false;
    double position = 0.0;
    double duration = 0.0;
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
    bool associationRegistered = false;
    // Playback column values, shown as cycling pills in the settings card.
    int decoderMode = 0;
    std::wstring audioDeviceLabel;
    std::wstring audioTrackLabel;
    std::wstring subtitleTrackLabel;
    int channelMode = 0;
    SettingsAction settingsHover = SettingsAction::None;

    bool showLibrary = false;
    float libraryAlpha = 0.0f;
    std::vector<std::wstring> library;
    int libraryIndex = -1;
    int libraryHover = -1;
    float libraryScroll = 0.0f;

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
    void init(IDWriteFactory* dwrite);

    // Video layer: opaque backdrop, wordmark and title.
    void drawBackdrop(ID2D1DeviceContext* ctx, const UiState& s, D2D1_RECT_F bounds);

    // UI layer: translucent control bar drawn over the video layer.
    void draw(ID2D1DeviceContext* ctx, const UiState& s, D2D1_RECT_F bounds);

    [[nodiscard]] Hit hitTest(float x, float y) const;
    [[nodiscard]] float timelineRatio(float x) const;
    [[nodiscard]] float volumeRatio(float x) const;

    // Index of the playlist row under the point, or -1.
    [[nodiscard]] int playlistIndexAt(float x, float y) const;
    [[nodiscard]] int playlistDropIndex(float y, int count) const;
    [[nodiscard]] float playlistMaxScroll(int count) const;
    [[nodiscard]] TitleButton titleButtonAt(float x, float y) const;
    [[nodiscard]] float titleBarHeight() const { return m_titleBarHeight; }
    [[nodiscard]] SettingsAction settingsHit(float x, float y) const;
    [[nodiscard]] bool settingsContains(float x, float y) const;
    // Rect of a settings row's value control, used to anchor its dropdown.
    [[nodiscard]] D2D1_RECT_F settingsControlRect(SettingsAction action) const;

    // Media library.
    void pushThumbnail(const std::wstring& path, int width, int height,
                       const uint8_t* pixels, int stride);
    [[nodiscard]] int libraryIndexAt(float x, float y, int count) const;
    [[nodiscard]] float libraryMaxScroll(int count) const;
    void libraryVisibleRange(int count, int& first, int& last) const;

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
    void layout(const UiState& s, D2D1_RECT_F bounds);
    void drawBar(ID2D1DeviceContext* ctx, const UiState& s);
    void drawPlaylist(ID2D1DeviceContext* ctx, const UiState& s);
    void drawTitleBar(ID2D1DeviceContext* ctx, const UiState& s);
    void drawSettings(ID2D1DeviceContext* ctx, const UiState& s);
    void drawLibrary(ID2D1DeviceContext* ctx, const UiState& s);
    void drawMenu(ID2D1DeviceContext* ctx, const UiState& s);
    void drawContextMenu(ID2D1DeviceContext* ctx, const UiState& s);
    void drawInfo(ID2D1DeviceContext* ctx, const UiState& s);
    void drawTooltip(ID2D1DeviceContext* ctx, const UiState& s);
    void drawToast(ID2D1DeviceContext* ctx, const UiState& s);

    ComPtr<IDWriteFactory> m_dwrite;
    ComPtr<IDWriteTextFormat> m_fmtBody;
    ComPtr<IDWriteTextFormat> m_fmtSmall;
    ComPtr<IDWriteTextFormat> m_fmtIcon;
    ComPtr<IDWriteTextFormat> m_fmtIconSmall;
    ComPtr<IDWriteTextFormat> m_fmtTitle;
    ComPtr<IDWriteTextFormat> m_fmtHint;
    ComPtr<IDWriteTextFormat> m_fmtHeader;
    ComPtr<IDWriteTextFormat> m_fmtRight;

    // Cached layout in DIPs.
    D2D1_RECT_F m_bounds{};
    D2D1_RECT_F m_playRect{};
    D2D1_RECT_F m_prevRect{};
    D2D1_RECT_F m_backRect{};
    D2D1_RECT_F m_fwdRect{};
    D2D1_RECT_F m_nextRect{};
    D2D1_RECT_F m_stopRect{};
    D2D1_RECT_F m_timelineRect{};
    D2D1_RECT_F m_volumeRect{};
    D2D1_RECT_F m_muteRect{};
    D2D1_RECT_F m_fullRect{};
    D2D1_RECT_F m_playlistButtonRect{};
    D2D1_RECT_F m_playlistPanelRect{};
    D2D1_RECT_F m_titleMinRect{};
    D2D1_RECT_F m_titleMaxRect{};
    D2D1_RECT_F m_titleCloseRect{};
    D2D1_RECT_F m_settingsButtonRect{};

    D2D1_RECT_F m_settingsRect{};
    D2D1_RECT_F m_settingsClose{};
    D2D1_RECT_F m_settingsFontDown{};
    D2D1_RECT_F m_settingsFontUp{};
    D2D1_RECT_F m_settingsFontFamily{};
    D2D1_RECT_F m_settingsColor{};
    D2D1_RECT_F m_settingsBackground{};
    D2D1_RECT_F m_settingsBorder{};
    D2D1_RECT_F m_settingsResume{};
    D2D1_RECT_F m_settingsHdr{};
    D2D1_RECT_F m_settingsAssociation{};
    D2D1_RECT_F m_settingsDecoder{};
    D2D1_RECT_F m_settingsAudioDevice{};
    D2D1_RECT_F m_settingsAudioTrack{};
    D2D1_RECT_F m_settingsSubtitleTrack{};
    D2D1_RECT_F m_settingsChannel{};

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

    struct PendingThumbnail {
        int width = 0;
        int height = 0;
        int stride = 0;
        std::vector<uint8_t> pixels;
    };
    std::map<std::wstring, ComPtr<ID2D1Bitmap1>> m_thumbs;
    std::map<std::wstring, PendingThumbnail> m_pendingThumbs;

    float m_libraryAlpha = 0.0f;
    float m_libraryScroll = 0.0f;
    float m_libraryTop = 0.0f;
    float m_libraryBottom = 0.0f;
    float m_libraryMargin = 0.0f;
    float m_libraryCardWidth = 0.0f;
    float m_libraryCardHeight = 0.0f;
    float m_libraryGap = 0.0f;
    int m_libraryColumns = 1;

    D2D1_RECT_F m_menuRect{};
    D2D1_RECT_F m_menuPlay{};
    D2D1_RECT_F m_menuMoveUp{};
    D2D1_RECT_F m_menuMoveDown{};
    D2D1_RECT_F m_menuRemove{};
    D2D1_RECT_F m_menuSelectAll{};
    D2D1_RECT_F m_menuClearSelection{};
    D2D1_RECT_F m_menuReveal{};
    D2D1_RECT_F m_menuClearAll{};

    // One panel of the context menu, as laid out during the last draw. Items
    // are the clickable rows in the same order as the item list.
    struct ContextLevel {
        D2D1_RECT_F rect{};
        std::vector<D2D1_RECT_F> items;
    };
    std::vector<ContextLevel> m_contextLevels;

    // Mirrors of the accent/visibility state, refreshed in draw()/drawBackdrop()
    // so every widget and hit test sees the same values.
    unsigned m_accent = 0x7C6CFF;
    unsigned m_accentHi = 0xA89BFF;
    bool m_controlBarVisible = true;
    bool m_titleBarVisible = true;
};
