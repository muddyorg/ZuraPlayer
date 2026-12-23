#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

// Desktop media-session integration. Linux implements MPRIS (D-Bus) so media
// keys and desktop media widgets control playback; other platforms compile the
// no-op stub for now.
namespace platform {

enum class SessionPlaybackState {
    Stopped,
    Playing,
    Paused,
};

struct SessionState {
    SessionPlaybackState playback = SessionPlaybackState::Stopped;
    double volume = 1.0;   // effective 0..1 (0 when muted)
    double position = 0.0; // seconds
    double duration = 0.0; // seconds, 0 when unknown
    double rate = 1.0;
    bool loop = false;
    bool shuffle = false;
    bool canPlay = false;
    bool canPause = false;
    bool canSeek = false;
    bool canNext = false;
    bool canPrevious = false;
};

struct SessionMetadata {
    bool hasMedia = false;
    std::wstring path;  // local file path
    std::wstring title; // empty falls back to the file name
    double duration = 0.0;
};

class IMediaSession {
public:
    struct Callbacks {
        std::function<void()> play;
        std::function<void()> pause;
        std::function<void()> togglePause;
        std::function<void()> stop;
        std::function<void()> next;
        std::function<void()> previous;
        std::function<void(double)> seekRelative; // seconds
        std::function<void(double)> seekAbsolute; // seconds
        std::function<void(double)> setVolume;    // 0..1
        std::function<void(double)> setRate;
        std::function<void(bool)> setLoop;
        std::function<void(bool)> setShuffle;
        std::function<void(const std::vector<std::wstring>&)> openFiles;
        std::function<void()> raise;
        std::function<void()> quit;
    };

    virtual ~IMediaSession() = default;
    virtual bool init(const Callbacks& callbacks) = 0;
    virtual void shutdown() = 0;
    // Called once per UI frame: serves incoming requests and flushes signals.
    virtual void poll() = 0;
    virtual void updateState(const SessionState& state) = 0;
    virtual void updateMetadata(const SessionMetadata& metadata) = 0;
};

// Returns nullptr when the platform has no session integration.
std::unique_ptr<IMediaSession> createMediaSession();

// Linux single instance: hands files over to an already-running instance (via
// its D-Bus application interface) and returns true, telling the caller to
// exit without opening a window. Always false when no instance is running or
// D-Bus is unavailable.
bool forwardToRunningInstance(const std::vector<std::wstring>& files);

}  // namespace platform
