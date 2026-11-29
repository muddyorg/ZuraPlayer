#pragma once

#include "IPlayer.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <vector>

#ifdef ZURA_WITH_MPV

#include <d3d11.h>
#include <wrl/client.h>

struct mpv_handle;
struct mpv_render_context;

// libmpv backend. The DLL is loaded at runtime (LoadLibrary) so the executable
// builds and starts even when no libmpv binary is present; in that case
// MpvPlayer::create() returns nullptr and the factory falls back to NullPlayer.
//
// Video uses libmpv's D3D11 render backend: mpv renders decoded frames straight
// into an ID3D11Texture2D on our device (zero copy, d3d11va hardware decode).
// If that fails, it falls back to the software renderer and CPU BGRA frames.
class MpvPlayer final : public IPlayer {
public:
    static std::unique_ptr<MpvPlayer> create(void* d3dDevice = nullptr);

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
    void setOutputFormat(int dxgiFormat) override;
    bool screenshot(const std::wstring& path) override;
    void setSubtitleDelay(double seconds) override;
    void setAudioDelay(double seconds) override;
    void setAspectOverride(const std::wstring& spec) override;
    void setRotation(int degrees) override;

private:
    MpvPlayer() = default;
    bool initialize(void* d3dDevice);
    void updateVideo();
    void updateVideoD3D11();
    void updateVideoSoftware();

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
    double m_pendingSeek = -1.0;
    bool m_stopped = false;

    std::vector<TrackInfo> m_audioTracks;
    std::vector<TrackInfo> m_subtitleTracks;
};

#endif  // ZURA_WITH_MPV
