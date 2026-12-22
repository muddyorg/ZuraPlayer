#pragma once

#include "IPlayer.h"
#include "core/Strings.h"
#include <windows.h>

// A dependency-free backend used when libmpv is unavailable. It simulates a
// 3:45 timeline so the whole UI / composition pipeline can be exercised
// without shipping any third-party binary.
class NullPlayer final : public IPlayer {
public:
    NullPlayer();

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
    std::wstring backendName() const override {
        return tr(Str::Backend_Null);
    }

private:
    PlayerSnapshot m_snap;
    double m_speed = 1.0;
    LARGE_INTEGER m_qpf{};
    LARGE_INTEGER m_last{};
};
