#pragma once

#include "IPlayer.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#ifdef ZURA_WITH_MPV

#include <d3d11.h>
#include <wrl/client.h>

struct mpv_handle;
struct mpv_render_context;

// libmpv backend. The DLL is loaded at runtime (LoadLibrary) so compiling does
// not need an import library; when it cannot be loaded, create() returns
// nullptr and stores a user-facing reason in `error`, and startup is aborted.
//
// Video uses libmpv's D3D11 render backend: mpv renders decoded frames straight
// into an ID3D11Texture2D on our device (zero copy, d3d11va hardware decode).
// If that fails, it falls back to the software renderer and CPU BGRA frames.
class MpvPlayer final : public IPlayer {
public:
    static std::unique_ptr<MpvPlayer> create(void* d3dDevice = nullptr,
                                             std::wstring* error = nullptr);

    ~MpvPlayer() override;

    bool open(const std::wstring& path) override;
    bool openAt(const std::wstring& path, double startSeconds) override;
    void play() override;
    void pause() override;
    void togglePause() override;
    void stop() override;
    void seek(double seconds) override;
    void setVolume(double volume) override;
    void setMuted(bool muted) override;
    void setSpeed(double speed) override;
    void tick() override;
    PlayerSnapshot snapshot() const override;
    VideoFrame videoFrame() override;

    std::vector<TrackInfo> audioTracks() const override;
    std::vector<TrackInfo> subtitleTracks() const override;
    void selectAudioTrack(int id) override;
    void selectSubtitleTrack(int id) override;
    bool loadSubtitle(const std::wstring& path) override;
    void setSubtitleVisible(bool visible) override;
    void setSubtitleStyle(const SubtitleStyle& style) override;
    void setOutputFormat(PixelFormat format) override;
    bool screenshot(const std::wstring& path) override;
    void setSubtitleDelay(double seconds) override;
    void setAudioDelay(double seconds) override;
    void setAspectOverride(const std::wstring& spec) override;
    void setRotation(int degrees) override;

    void stepFrame() override;
    void setDeinterlace(bool enabled) override;
    void setVideoFlip(bool horizontal, bool vertical) override;
    void setVideoEqualizer(int brightness, int contrast, int saturation,
                           int gamma) override;
    void setAudioChannelMode(AudioChannelMode mode) override;
    void setVideoFilter(VideoFilter filter, bool enabled) override;
    void setHardwareDecoding(HwDecMode mode) override;
    std::vector<AudioDeviceInfo> audioDevices() const override;
    void setAudioDevice(const std::wstring& name) override;
    MediaInfo mediaInfo() const override;
    std::wstring backendName() const override;

private:
    MpvPlayer() = default;
    bool initialize(void* d3dDevice, std::wstring* error);
    void reloadSubtitleTrack();
    void updateVideo();
    void updateVideoD3D11();
    void updateVideoSoftware();
    void applyVideoFilters();

    struct Api;
    std::unique_ptr<Api> m_api;
    mpv_handle* m_mpv = nullptr;
    mpv_render_context* m_renderCtx = nullptr;
    PlayerSnapshot m_snap;

    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_texture;
    int m_textureWidth = 0;
    int m_textureHeight = 0;
    bool m_useD3D11 = false;
    DXGI_FORMAT m_textureFormat = DXGI_FORMAT_B8G8R8A8_UNORM;

    int m_frameWidth = 0;
    int m_frameHeight = 0;
    std::vector<uint8_t> m_frameBuffer;
    bool m_frameDirty = false;
    bool m_forceRender = false;
    double m_pendingSeek = -1.0;
    bool m_stopped = false;

    std::vector<TrackInfo> m_audioTracks;
    std::vector<TrackInfo> m_subtitleTracks;

    bool m_flipH = false;
    bool m_flipV = false;
    bool m_sharpen = false;
    bool m_denoise = false;
};

#endif  // ZURA_WITH_MPV
