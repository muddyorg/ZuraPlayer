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

enum class PixelFormat {
    Bgra8,   // 8-bit SDR
    Rgb10A2, // 10-bit HDR (DXGI_FORMAT_R10G10B10A2_UNORM on Windows)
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

struct ChapterInfo {
    double time = 0.0;  // seconds from the start of the file
    std::wstring title;
};

struct SubtitleStyle {
    int fontSize = 44;
    bool background = true;
    bool border = true;
    std::wstring font = L"Microsoft YaHei UI";
    unsigned color = 0xFFFFFF;  // RRGGBB
};

// Facts about the open file, for the "属性" panel. Backends fill in whatever
// they can; unknown values stay at their defaults and the panel skips them.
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

// Channel isolation exposed by the "声音 → 声道" menu.
enum class AudioChannelMode {
    Stereo,
    LeftOnly,
    RightOnly,
};

// Simple on/off video filters exposed by the "滤镜" menu.
enum class VideoFilter {
    Sharpen,
    Denoise,
};

// Decoding preference exposed by "视频 → 解码方式".
enum class HwDecMode {
    Auto,      // let the backend pick a hardware decoder when possible
    D3D11VA,   // force the D3D11VA hardware decoder
    Software,  // disable hardware decoding
};

// One mpv audio output, as listed by "声音 → 音频设备".
struct AudioDeviceInfo {
    std::wstring name;         // backend handle, passed back to setAudioDevice
    std::wstring description;  // human readable label
    bool selected = false;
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

    // Chapters embedded in the current file, ordered by start time.
    virtual std::vector<ChapterInfo> chapters() const { return {}; }

    // Tracks / subtitles.
    virtual std::vector<TrackInfo> audioTracks() const { return {}; }
    virtual std::vector<TrackInfo> subtitleTracks() const { return {}; }
    virtual void selectAudioTrack(int id) { (void)id; }
    virtual void selectSubtitleTrack(int id) { (void)id; }
    virtual bool loadSubtitle(const std::wstring& path) { (void)path; return false; }
    virtual void setSubtitleVisible(bool visible) { (void)visible; }
    virtual void setSubtitleStyle(const SubtitleStyle& style) { (void)style; }
    // Texture format the video output is delivered in. Backends map this to
    // whatever their native swap chain needs (DXGI_FORMAT on Windows).
    virtual void setOutputFormat(PixelFormat format) { (void)format; }

    // Saves a screenshot (PNG) to the given path; returns success.
    virtual bool screenshot(const std::wstring& path) { (void)path; return false; }
    virtual void setSubtitleDelay(double seconds) { (void)seconds; }
    virtual void setAudioDelay(double seconds) { (void)seconds; }
    virtual void setAspectOverride(const std::wstring& spec) { (void)spec; }
    virtual void setRotation(int degrees) { (void)degrees; }

    // Post-processing / picture controls. Backends without support keep the
    // defaults (no-op) so the UI can stay backend-agnostic.
    //
    // advance: step exactly one decoded frame while paused.
    virtual void stepFrame() {}
    // deinterlace: let the decoder/tuner remove combing from interlaced sources.
    virtual void setDeinterlace(bool enabled) { (void)enabled; }
    // flip: mirror the picture on either axis.
    virtual void setVideoFlip(bool horizontal, bool vertical) {
        (void)horizontal;
        (void)vertical;
    }
    // equalizer: each component is -100..100, 0 is neutral.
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

    // Decoder preference and audio output device. Changing the decoder takes
    // effect on the next file (the App reloads the current one to apply it).
    virtual void setHardwareDecoding(HwDecMode mode) { (void)mode; }
    virtual std::vector<AudioDeviceInfo> audioDevices() const { return {}; }
    virtual void setAudioDevice(const std::wstring& name) { (void)name; }

    // File facts for the "属性" panel; empty/incomplete is fine.
    [[nodiscard]] virtual MediaInfo mediaInfo() const { return {}; }

    // Human readable backend name for the "关于" panel.
    [[nodiscard]] virtual std::wstring backendName() const {
        return L"模拟后端（无解码）";
    }
};
