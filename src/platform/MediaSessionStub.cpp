// Platform stub: Windows (and Linux builds without libsystemd) have no desktop
// media-session integration yet.
#include "platform/MediaSession.h"

#if !defined(ZURA_HAVE_MPRIS)

namespace platform {

std::unique_ptr<IMediaSession> createMediaSession() { return nullptr; }

bool forwardToRunningInstance(const std::vector<std::wstring>&) { return false; }

}  // namespace platform

#endif  // !ZURA_HAVE_MPRIS
