#pragma once

#include "IPlayer.h"
#include "NullPlayer.h"

#include <memory>

#ifdef ZURA_WITH_MPV
#include "MpvPlayer.h"
#endif

// Picks the best available backend. When libmpv is compiled in but its runtime
// DLL cannot be found, we transparently fall back to the simulated backend so
// the app always starts.
inline std::unique_ptr<IPlayer> createPlayer(void* videoDevice = nullptr) {
#ifdef ZURA_WITH_MPV
    if (auto mpv = MpvPlayer::create(videoDevice)) {
        return mpv;
    }
#endif
    return std::make_unique<NullPlayer>();
}
