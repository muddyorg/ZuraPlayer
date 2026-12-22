#pragma once

#include "IPlayer.h"
#include "core/Strings.h"

#include <memory>
#include <string>
#include <utility>

#ifdef ZURA_WITH_MPV
#include "MpvPlayer.h"
#endif

struct PlayerCreateResult {
    std::unique_ptr<IPlayer> player;
    std::wstring error;  // non-empty when player is null
};

// Creates the libmpv playback backend. There is no NullPlayer fallback: a
// player that cannot decode video must not start. On failure `error` carries
// the reason (missing DLL/dependency, missing symbol, mpv init failure).
inline PlayerCreateResult createPlayer(void* videoDevice = nullptr) {
#ifdef ZURA_WITH_MPV
    std::wstring error;
    if (auto mpv = MpvPlayer::create(videoDevice, &error)) {
        return {std::move(mpv), {}};
    }
    if (error.empty()) error = tr(Str::Error_StartupFailed);
    return {nullptr, std::move(error)};
#else
    (void)videoDevice;
    return {nullptr, tr(Str::Error_MpvNotCompiled)};
#endif
}
