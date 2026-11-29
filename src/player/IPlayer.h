#pragma once

#include "core/VideoFrame.h"

#include <string>
#include <vector>

// The playback backend contract. The UI layer must only ever talk to this
// interface, never to libmpv directly. Swapping the backend (mpv, ffmpeg,
// a future zero-copy renderer) must not require touching the UI.
enum class PlayState {
    Idle,
    Opening,
    Playing,
    Paused,
    Ended,
    Error,
};

struct PlayerSnapshot {
    PlayState state = PlayState::Idle;
    double position = 0.0;   // seconds
    double duration = 0.0;   // seconds, 0 when unknown
    double volume = 100.0;   // 0..100
    double speed = 1.0;
    bool muted = false;
    std::wstring title;
    std::wstring decoder;    // e.g. "D3D11VA" / "software"
};

struct TrackInfo {
    int id = 0;
    std::wstring title;
    std::wstring lang;
    bool selected = false;
    bool external = false;
};

struct SubtitleStyle {
    int fontSize = 44;
    bool background = true;
    bool border = true;
    std::wstring font = L"Microsoft YaHei UI";
    unsigned color = 0xFFFFFF;  // RRGGBB
};

// Facts about the open file, for the "属性" panel.
struct MediaInfo {
    int width = 0;
    int height = 0;
    double fps = 0.0;
    double duration = 0.0;
    double bitrateKbps = 0.0;
    long long fileSize = 0;
    std::wstring videoCodec;
    std::wstring audioCodec;
    std::wstring container;
};

enum class AudioChannelMode {
    Stereo,
    LeftOnly,
    RightOnly,
};

enum class VideoFilter {
    Sharpen,
    Denoise,
};

class IPlayer {
public:
    virtual ~IPlayer() = default;

    virtual bool open(const std::wstring& path) = 0;
    virtual bool openAt(const std::wstring& path, double startSeconds) {
        (void)startSeconds;
        return open(path);
    }
    virtual void play() = 0;
    virtual void pause() = 0;
    virtual void togglePause() = 0;
    virtual void stop() = 0;
    virtual void seek(double seconds) = 0;
    virtual void setVolume(double volume) = 0;
    virtual void setMuted(bool muted) = 0;
    virtual void setSpeed(double speed) = 0;

    // Pump backend events. Called once per frame from the UI thread.
    virtual void tick() = 0;

    virtual PlayerSnapshot snapshot() const = 0;

    // Latest decoded frame, or an empty frame when there is nothing new.
    // Backends without video support return an empty frame.
    virtual VideoFrame videoFrame() { return {}; }

    // Tracks / subtitles.
    virtual std::vector<TrackInfo> audioTracks() const { return {}; }
    virtual std::vector<TrackInfo> subtitleTracks() const { return {}; }
    virtual void selectAudioTrack(int id) { (void)id; }
    virtual void selectSubtitleTrack(int id) { (void)id; }
    virtual bool loadSubtitle(const std::wstring& path) { (void)path; return false; }
    virtual void setSubtitleVisible(bool visible) { (void)visible; }
    virtual void setSubtitleStyle(const SubtitleStyle& style) { (void)style; }
    virtual void setOutputFormat(int dxgiFormat) { (void)dxgiFormat; }

    // Saves a screenshot (PNG) to the given path; returns success.
    virtual bool screenshot(const std::wstring& path) { (void)path; return false; }
    virtual void setSubtitleDelay(double seconds) { (void)seconds; }
    virtual void setAudioDelay(double seconds) { (void)seconds; }
    virtual void setAspectOverride(const std::wstring& spec) { (void)spec; }
    virtual void setRotation(int degrees) { (void)degrees; }

    // Post-processing / picture controls. Backends without support keep the
    // defaults (no-op) so the UI can stay backend-agnostic.
    virtual void stepFrame() {}
    virtual void setDeinterlace(bool enabled) { (void)enabled; }
    virtual void setVideoFlip(bool horizontal, bool vertical) {
        (void)horizontal;
        (void)vertical;
    }
    virtual void setVideoEqualizer(int brightness, int contrast, int saturation,
                                   int gamma) {
        (void)brightness;
        (void)contrast;
        (void)saturation;
        (void)gamma;
    }
    virtual void setAudioChannelMode(AudioChannelMode mode) { (void)mode; }
    virtual void setVideoFilter(VideoFilter filter, bool enabled) {
        (void)filter;
        (void)enabled;
    }

    [[nodiscard]] virtual MediaInfo mediaInfo() const { return {}; }

    // Human readable backend name for the "关于" panel.
    [[nodiscard]] virtual std::wstring backendName() const {
        return L"模拟后端（无解码）";
    }
};
