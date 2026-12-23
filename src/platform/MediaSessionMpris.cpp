// Linux desktop integration: MPRIS (org.mpris.MediaPlayer2) over sd-bus, plus
// single-instance hand-off through a small application interface on the same
// object path (Raise + Open(files)).
//
// Everything runs on the UI thread: poll() is called once per frame, processes
// queued D-Bus messages (invoking the App callbacks synchronously) and flushes
// outgoing signals. No extra D-Bus thread or event loop is needed.
#include "platform/MediaSession.h"

#if defined(ZURA_HAVE_MPRIS)

#include <systemd/sd-bus.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "platform/DragPayload.h"
#include "platform/Pal.h"

namespace platform {
namespace {

constexpr const char* kBusName = "org.mpris.MediaPlayer2.zuraplayer";
constexpr const char* kObjectPath = "/org/mpris/MediaPlayer2";
constexpr const char* kRootInterface = "org.mpris.MediaPlayer2";
constexpr const char* kPlayerInterface = "org.mpris.MediaPlayer2.Player";
constexpr const char* kAppInterface = "org.zuraplayer.Application";

constexpr double kMinRate = 0.25;
constexpr double kMaxRate = 4.0;

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Accepts file:// URIs (with percent-encoded UTF-8 paths and optional
// localhost authority). Returns an empty string for anything else.
std::wstring uriToFilePath(const std::string& uri) {
    static const std::string kPrefix = "file://";
    if (uri.compare(0, kPrefix.size(), kPrefix) != 0) return {};
    std::string rest = uri.substr(kPrefix.size());
    static const std::string kLocalhost = "localhost";
    if (rest.compare(0, kLocalhost.size(), kLocalhost) == 0 &&
        (rest.size() == kLocalhost.size() || rest[kLocalhost.size()] == '/')) {
        rest.erase(0, kLocalhost.size());
    }
    if (rest.empty() || rest[0] != '/') return {};
    std::string decoded;
    decoded.reserve(rest.size());
    for (size_t i = 0; i < rest.size(); ++i) {
        const char c = rest[i];
        if (c == '%') {
            if (i + 2 >= rest.size()) return {};
            const int hi = hexValue(rest[i + 1]);
            const int lo = hexValue(rest[i + 2]);
            if (hi < 0 || lo < 0) return {};
            const char byte = static_cast<char>((hi << 4) | lo);
            if (byte == '\0') return {};
            decoded.push_back(byte);
            i += 2;
        } else {
            decoded.push_back(c);
        }
    }
    if (decoded.empty()) return {};
    return pal::fromUtf8(decoded);
}

struct MprisSession final : IMediaSession {
    Callbacks callbacks;
    sd_bus* bus = nullptr;
    sd_bus_slot* rootSlot = nullptr;
    sd_bus_slot* playerSlot = nullptr;
    sd_bus_slot* appSlot = nullptr;

    SessionState state;
    SessionState lastState;
    SessionMetadata metadata;
    std::string trackId = "/org/mpris/MediaPlayer2/TrackList/NoTrack";
    uint64_t trackCounter = 0;

    ~MprisSession() override { shutdown(); }

    bool init(const Callbacks& cb) override;
    void shutdown() override;
    void poll() override;
    void updateState(const SessionState& next) override;
    void updateMetadata(const SessionMetadata& next) override;

    void emitChanged(const std::vector<const char*>& names);
    void emitSeeked(double seconds);
};

MprisSession* sessionOf(void* userdata) { return static_cast<MprisSession*>(userdata); }

int replyString(sd_bus_message* reply, const char* value) {
    const int r = sd_bus_message_append(reply, "s", value);
    return r < 0 ? r : 1;
}

int replyBool(sd_bus_message* reply, bool value) {
    const int r = sd_bus_message_append(reply, "b", int(value ? 1 : 0));
    return r < 0 ? r : 1;
}

int replyDouble(sd_bus_message* reply, double value) {
    const int r = sd_bus_message_append(reply, "d", value);
    return r < 0 ? r : 1;
}

// Appends one key/value entry into an open a{sv} container.
int appendDictString(sd_bus_message* reply, const char* key, const char* value) {
    int r = sd_bus_message_open_container(reply, 'e', "sv");
    if (r < 0) return r;
    r = sd_bus_message_append(reply, "s", key);
    if (r < 0) return r;
    r = sd_bus_message_append(reply, "v", "s", value);
    if (r < 0) return r;
    return sd_bus_message_close_container(reply);
}

int appendDictObjectPath(sd_bus_message* reply, const char* key, const char* value) {
    int r = sd_bus_message_open_container(reply, 'e', "sv");
    if (r < 0) return r;
    r = sd_bus_message_append(reply, "s", key);
    if (r < 0) return r;
    r = sd_bus_message_append(reply, "v", "o", value);
    if (r < 0) return r;
    return sd_bus_message_close_container(reply);
}

int appendDictInt64(sd_bus_message* reply, const char* key, int64_t value) {
    int r = sd_bus_message_open_container(reply, 'e', "sv");
    if (r < 0) return r;
    r = sd_bus_message_append(reply, "s", key);
    if (r < 0) return r;
    r = sd_bus_message_append(reply, "v", "x", value);
    if (r < 0) return r;
    return sd_bus_message_close_container(reply);
}

// ---------------------------------------------------------------- root ----

int propTrue(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*,
             sd_bus_error*) {
    return replyBool(reply, true);
}

int propFalse(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*,
              sd_bus_error*) {
    return replyBool(reply, false);
}

int propIdentity(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*,
                 sd_bus_error*) {
    return replyString(reply, "ZuraPlayer");
}

int propDesktopEntry(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply,
                     void*, sd_bus_error*) {
    return replyString(reply, "zuraplayer");
}

int propUriSchemes(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*,
                   sd_bus_error*) {
    int r = sd_bus_message_open_container(reply, 'a', "s");
    if (r < 0) return r;
    r = sd_bus_message_append(reply, "s", "file");
    if (r < 0) return r;
    r = sd_bus_message_close_container(reply);
    return r < 0 ? r : 1;
}

int propMimeTypes(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*,
                  sd_bus_error*) {
    static const char* const kTypes[] = {
        "video/mp4",  "video/x-matroska", "video/webm", "video/x-msvideo",
        "video/quicktime", "video/mpeg", "video/ogg",  "audio/mpeg",
        "audio/flac", "audio/ogg",
    };
    int r = sd_bus_message_open_container(reply, 'a', "s");
    if (r < 0) return r;
    for (const char* type : kTypes) {
        r = sd_bus_message_append(reply, "s", type);
        if (r < 0) return r;
    }
    r = sd_bus_message_close_container(reply);
    return r < 0 ? r : 1;
}

// -------------------------------------------------------------- player ----

int propPlaybackStatus(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply,
                       void* userdata, sd_bus_error*) {
    const char* value = "Stopped";
    switch (sessionOf(userdata)->state.playback) {
        case SessionPlaybackState::Playing:
            value = "Playing";
            break;
        case SessionPlaybackState::Paused:
            value = "Paused";
            break;
        case SessionPlaybackState::Stopped:
            value = "Stopped";
            break;
    }
    return replyString(reply, value);
}

int propLoopStatus(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply,
                   void* userdata, sd_bus_error*) {
    return replyString(reply, sessionOf(userdata)->state.loop ? "Playlist" : "None");
}

int propRate(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply,
             void* userdata, sd_bus_error*) {
    return replyDouble(reply, sessionOf(userdata)->state.rate);
}

int propMinimumRate(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply,
                    void*, sd_bus_error*) {
    return replyDouble(reply, kMinRate);
}

int propMaximumRate(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply,
                    void*, sd_bus_error*) {
    return replyDouble(reply, kMaxRate);
}

int propShuffle(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply,
                void* userdata, sd_bus_error*) {
    return replyBool(reply, sessionOf(userdata)->state.shuffle);
}

int propVolume(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply,
               void* userdata, sd_bus_error*) {
    return replyDouble(reply, sessionOf(userdata)->state.volume);
}

int propPosition(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply,
                 void* userdata, sd_bus_error*) {
    double position = sessionOf(userdata)->state.position;
    if (!std::isfinite(position) || position < 0.0) position = 0.0;
    const double micros = position * 1e6;
    const int64_t value = micros > 9.0e18 ? INT64_MAX : static_cast<int64_t>(std::llround(micros));
    const int r = sd_bus_message_append(reply, "x", value);
    return r < 0 ? r : 1;
}

int propMetadata(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply,
                 void* userdata, sd_bus_error*) {
    MprisSession* s = sessionOf(userdata);
    int r = sd_bus_message_open_container(reply, 'a', "{sv}");
    if (r < 0) return r;
    if (s->metadata.hasMedia) {
        r = appendDictObjectPath(reply, "mpris:trackid", s->trackId.c_str());
        if (r < 0) return r;
        const std::string title =
            pal::toUtf8(s->metadata.title.empty() ? s->metadata.path : s->metadata.title);
        r = appendDictString(reply, "xesam:title", title.c_str());
        if (r < 0) return r;
        if (s->metadata.duration > 0.0) {
            const int64_t length = static_cast<int64_t>(std::llround(s->metadata.duration * 1e6));
            r = appendDictInt64(reply, "mpris:length", length);
            if (r < 0) return r;
        }
        if (!s->metadata.path.empty()) {
            const std::string url = encodeFileUri(pal::toUtf8(s->metadata.path));
            r = appendDictString(reply, "xesam:url", url.c_str());
            if (r < 0) return r;
        }
    }
    r = sd_bus_message_close_container(reply);
    return r < 0 ? r : 1;
}

int propCapability(sd_bus*, const char*, const char*, const char* property,
                   sd_bus_message* reply, void* userdata, sd_bus_error*) {
    const SessionState& st = sessionOf(userdata)->state;
    bool value = false;
    if (std::strcmp(property, "CanGoNext") == 0) value = st.canNext;
    else if (std::strcmp(property, "CanGoPrevious") == 0) value = st.canPrevious;
    else if (std::strcmp(property, "CanPlay") == 0) value = st.canPlay;
    else if (std::strcmp(property, "CanPause") == 0) value = st.canPause;
    else if (std::strcmp(property, "CanSeek") == 0) value = st.canSeek;
    return replyBool(reply, value);
}

int setLoopStatus(sd_bus*, const char*, const char*, const char*, sd_bus_message* value,
                  void* userdata, sd_bus_error* error) {
    const char* text = nullptr;
    int r = sd_bus_message_read(value, "s", &text);
    if (r < 0) return r;
    if (!text) return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "Invalid loop status");
    bool loop = false;
    if (std::strcmp(text, "None") == 0) {
        loop = false;
    } else if (std::strcmp(text, "Playlist") == 0) {
        loop = true;
    } else if (std::strcmp(text, "Track") == 0) {
        return sd_bus_error_set(error, SD_BUS_ERROR_NOT_SUPPORTED,
                                "Single-track repeat is not supported");
    } else {
        return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "Invalid loop status");
    }
    MprisSession* s = sessionOf(userdata);
    s->state.loop = loop;
    if (s->callbacks.setLoop) s->callbacks.setLoop(loop);
    return 1;
}

int setRate(sd_bus*, const char*, const char*, const char*, sd_bus_message* value,
            void* userdata, sd_bus_error* error) {
    double rate = 1.0;
    const int r = sd_bus_message_read(value, "d", &rate);
    if (r < 0) return r;
    if (!std::isfinite(rate) || rate < kMinRate || rate > kMaxRate) {
        return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "Rate out of range");
    }
    MprisSession* s = sessionOf(userdata);
    s->state.rate = rate;
    if (s->callbacks.setRate) s->callbacks.setRate(rate);
    return 1;
}

int setShuffle(sd_bus*, const char*, const char*, const char*, sd_bus_message* value,
               void* userdata, sd_bus_error* error) {
    int flag = 0;
    const int r = sd_bus_message_read(value, "b", &flag);
    if (r < 0) return r;
    (void)error;
    MprisSession* s = sessionOf(userdata);
    s->state.shuffle = flag != 0;
    if (s->callbacks.setShuffle) s->callbacks.setShuffle(flag != 0);
    return 1;
}

int setVolume(sd_bus*, const char*, const char*, const char*, sd_bus_message* value,
              void* userdata, sd_bus_error* error) {
    double volume = 1.0;
    const int r = sd_bus_message_read(value, "d", &volume);
    if (r < 0) return r;
    if (!std::isfinite(volume) || volume < 0.0 || volume > 1.0) {
        return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS,
                                "Volume must be between 0 and 1");
    }
    MprisSession* s = sessionOf(userdata);
    s->state.volume = volume;
    if (s->callbacks.setVolume) s->callbacks.setVolume(volume);
    return 1;
}

// -------------------------------------------------------------- methods ----

int methodRaise(sd_bus_message* m, void* userdata, sd_bus_error*) {
    MprisSession* s = sessionOf(userdata);
    if (s->callbacks.raise) s->callbacks.raise();
    return sd_bus_reply_method_return(m, nullptr);
}

int methodQuit(sd_bus_message* m, void* userdata, sd_bus_error*) {
    MprisSession* s = sessionOf(userdata);
    if (s->callbacks.quit) s->callbacks.quit();
    return sd_bus_reply_method_return(m, nullptr);
}

int methodSimpleAction(sd_bus_message* m, void* userdata, sd_bus_error*,
                       std::function<void()> MprisSession::Callbacks::*which) {
    MprisSession* s = sessionOf(userdata);
    if (s->callbacks.*which) (s->callbacks.*which)();
    return sd_bus_reply_method_return(m, nullptr);
}

int methodPlay(sd_bus_message* m, void* ud, sd_bus_error* e) {
    return methodSimpleAction(m, ud, e, &IMediaSession::Callbacks::play);
}
int methodPause(sd_bus_message* m, void* ud, sd_bus_error* e) {
    return methodSimpleAction(m, ud, e, &IMediaSession::Callbacks::pause);
}
int methodPlayPause(sd_bus_message* m, void* ud, sd_bus_error* e) {
    return methodSimpleAction(m, ud, e, &IMediaSession::Callbacks::togglePause);
}
int methodStop(sd_bus_message* m, void* ud, sd_bus_error* e) {
    return methodSimpleAction(m, ud, e, &IMediaSession::Callbacks::stop);
}
int methodNext(sd_bus_message* m, void* ud, sd_bus_error* e) {
    return methodSimpleAction(m, ud, e, &IMediaSession::Callbacks::next);
}
int methodPrevious(sd_bus_message* m, void* ud, sd_bus_error* e) {
    return methodSimpleAction(m, ud, e, &IMediaSession::Callbacks::previous);
}

int methodSeek(sd_bus_message* m, void* userdata, sd_bus_error* error) {
    int64_t offsetMicros = 0;
    int r = sd_bus_message_read(m, "x", &offsetMicros);
    if (r < 0) return r;
    MprisSession* s = sessionOf(userdata);
    if (!s->state.canSeek) {
        return sd_bus_error_set(error, SD_BUS_ERROR_NOT_SUPPORTED, "Seeking is not available");
    }
    const double delta = static_cast<double>(offsetMicros) / 1e6;
    if (s->callbacks.seekRelative) s->callbacks.seekRelative(delta);
    double target = std::max(0.0, s->state.position + delta);
    if (s->state.duration > 0.0) target = std::min(target, s->state.duration);
    s->state.position = target;
    s->emitSeeked(target);
    return sd_bus_reply_method_return(m, nullptr);
}

int methodSetPosition(sd_bus_message* m, void* userdata, sd_bus_error* error) {
    const char* track = nullptr;
    int64_t positionMicros = 0;
    int r = sd_bus_message_read(m, "ox", &track, &positionMicros);
    if (r < 0) return r;
    MprisSession* s = sessionOf(userdata);
    if (!s->state.canSeek) {
        return sd_bus_error_set(error, SD_BUS_ERROR_NOT_SUPPORTED, "Seeking is not available");
    }
    if (!track || s->trackId != track) {
        return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "Unknown track id");
    }
    if (positionMicros < 0) {
        return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "Position must be non-negative");
    }
    double target = static_cast<double>(positionMicros) / 1e6;
    if (s->state.duration > 0.0) target = std::min(target, s->state.duration);
    if (s->callbacks.seekAbsolute) s->callbacks.seekAbsolute(target);
    s->state.position = target;
    s->emitSeeked(target);
    return sd_bus_reply_method_return(m, nullptr);
}

int methodOpenUri(sd_bus_message* m, void* userdata, sd_bus_error* error) {
    const char* uri = nullptr;
    int r = sd_bus_message_read(m, "s", &uri);
    if (r < 0) return r;
    const std::wstring path = uriToFilePath(uri ? uri : "");
    if (path.empty()) {
        return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS,
                                "Only file:// URIs are supported");
    }
    MprisSession* s = sessionOf(userdata);
    if (s->callbacks.openFiles) s->callbacks.openFiles({path});
    return sd_bus_reply_method_return(m, nullptr);
}

int methodOpen(sd_bus_message* m, void* userdata, sd_bus_error* error) {
    int r = sd_bus_message_enter_container(m, 'a', "s");
    if (r < 0) return r;
    std::vector<std::wstring> paths;
    for (;;) {
        const char* uri = nullptr;
        r = sd_bus_message_read(m, "s", &uri);
        if (r < 0) return r;
        if (r == 0) break;
        std::wstring path = uriToFilePath(uri ? uri : "");
        if (!path.empty()) paths.push_back(std::move(path));
    }
    r = sd_bus_message_exit_container(m);
    if (r < 0) return r;
    if (paths.empty()) {
        return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "No supported file URIs");
    }
    MprisSession* s = sessionOf(userdata);
    if (s->callbacks.openFiles) s->callbacks.openFiles(paths);
    return sd_bus_reply_method_return(m, nullptr);
}

// -------------------------------------------------------------- vtables ----

const sd_bus_vtable kRootVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Raise", nullptr, nullptr, methodRaise, 0),
    SD_BUS_METHOD("Quit", nullptr, nullptr, methodQuit, 0),
    SD_BUS_PROPERTY("CanQuit", "b", propTrue, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("CanRaise", "b", propTrue, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("HasTrackList", "b", propFalse, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Identity", "s", propIdentity, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("DesktopEntry", "s", propDesktopEntry, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("SupportedUriSchemes", "as", propUriSchemes, 0,
                    SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("SupportedMimeTypes", "as", propMimeTypes, 0,
                    SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_VTABLE_END
};

const sd_bus_vtable kPlayerVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Next", nullptr, nullptr, methodNext, 0),
    SD_BUS_METHOD("Previous", nullptr, nullptr, methodPrevious, 0),
    SD_BUS_METHOD("Pause", nullptr, nullptr, methodPause, 0),
    SD_BUS_METHOD("PlayPause", nullptr, nullptr, methodPlayPause, 0),
    SD_BUS_METHOD("Stop", nullptr, nullptr, methodStop, 0),
    SD_BUS_METHOD("Play", nullptr, nullptr, methodPlay, 0),
    SD_BUS_METHOD_WITH_ARGS("Seek", SD_BUS_ARGS("x", Offset), SD_BUS_NO_RESULT, methodSeek, 0),
    SD_BUS_METHOD_WITH_ARGS("SetPosition", SD_BUS_ARGS("o", TrackId, "x", Position),
                            SD_BUS_NO_RESULT, methodSetPosition, 0),
    SD_BUS_METHOD_WITH_ARGS("OpenUri", SD_BUS_ARGS("s", Uri), SD_BUS_NO_RESULT, methodOpenUri,
                            0),
    SD_BUS_SIGNAL_WITH_ARGS("Seeked", SD_BUS_ARGS("x", Position), 0),
    SD_BUS_PROPERTY("PlaybackStatus", "s", propPlaybackStatus, 0, 0),
    SD_BUS_WRITABLE_PROPERTY("LoopStatus", "s", propLoopStatus, setLoopStatus, 0, 0),
    SD_BUS_WRITABLE_PROPERTY("Rate", "d", propRate, setRate, 0, 0),
    SD_BUS_WRITABLE_PROPERTY("Shuffle", "b", propShuffle, setShuffle, 0, 0),
    SD_BUS_PROPERTY("Metadata", "a{sv}", propMetadata, 0, 0),
    SD_BUS_WRITABLE_PROPERTY("Volume", "d", propVolume, setVolume, 0, 0),
    SD_BUS_PROPERTY("Position", "x", propPosition, 0, 0),
    SD_BUS_PROPERTY("MinimumRate", "d", propMinimumRate, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("MaximumRate", "d", propMaximumRate, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("CanGoNext", "b", propCapability, 0, 0),
    SD_BUS_PROPERTY("CanGoPrevious", "b", propCapability, 0, 0),
    SD_BUS_PROPERTY("CanPlay", "b", propCapability, 0, 0),
    SD_BUS_PROPERTY("CanPause", "b", propCapability, 0, 0),
    SD_BUS_PROPERTY("CanSeek", "b", propCapability, 0, 0),
    SD_BUS_PROPERTY("CanControl", "b", propTrue, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_VTABLE_END
};

const sd_bus_vtable kAppVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD_WITH_ARGS("Open", SD_BUS_ARGS("as", Uris), SD_BUS_NO_RESULT, methodOpen, 0),
    SD_BUS_VTABLE_END
};

// ---------------------------------------------------------- MprisSession ----

bool MprisSession::init(const Callbacks& cb) {
    callbacks = cb;
    sd_bus* b = nullptr;
    if (sd_bus_open_user(&b) < 0) return false;
    sd_bus_set_exit_on_disconnect(b, 0);
    const int nameResult = sd_bus_request_name(b, kBusName, 0);
    if (nameResult < 0) {
        sd_bus_unref(b);
        return false;
    }
    bus = b;
    if (sd_bus_add_object_vtable(bus, &rootSlot, kObjectPath, kRootInterface, kRootVtable,
                                 this) < 0 ||
        sd_bus_add_object_vtable(bus, &playerSlot, kObjectPath, kPlayerInterface, kPlayerVtable,
                                 this) < 0 ||
        sd_bus_add_object_vtable(bus, &appSlot, kObjectPath, kAppInterface, kAppVtable, this) <
            0) {
        shutdown();
        return false;
    }
    sd_bus_flush(bus);
    return true;
}

void MprisSession::shutdown() {
    if (!bus) return;
    if (rootSlot) {
        sd_bus_slot_unref(rootSlot);
        rootSlot = nullptr;
    }
    if (playerSlot) {
        sd_bus_slot_unref(playerSlot);
        playerSlot = nullptr;
    }
    if (appSlot) {
        sd_bus_slot_unref(appSlot);
        appSlot = nullptr;
    }
    sd_bus_flush(bus);
    sd_bus_close(bus);
    sd_bus_unref(bus);
    bus = nullptr;
}

void MprisSession::poll() {
    if (!bus) return;
    for (int i = 0; i < 64; ++i) {
        const int r = sd_bus_process(bus, nullptr);
        if (r < 0) {
            shutdown();
            return;
        }
        if (r == 0) break;
    }
    if (sd_bus_flush(bus) < 0) shutdown();
}

void MprisSession::emitChanged(const std::vector<const char*>& names) {
    if (!bus || names.empty()) return;
    std::vector<char*> raw;
    raw.reserve(names.size() + 1);
    for (const char* name : names) raw.push_back(const_cast<char*>(name));
    raw.push_back(nullptr);
    sd_bus_emit_properties_changed_strv(bus, kObjectPath, kPlayerInterface, raw.data());
}

void MprisSession::emitSeeked(double seconds) {
    if (!bus) return;
    const double clamped = std::max(0.0, seconds);
    const int64_t micros = clamped > 9.0e12
                               ? INT64_MAX
                               : static_cast<int64_t>(std::llround(clamped * 1e6));
    sd_bus_emit_signal(bus, kObjectPath, kPlayerInterface, "Seeked", "x", micros);
}

void MprisSession::updateState(const SessionState& next) {
    std::vector<const char*> changed;
    if (next.playback != lastState.playback) changed.push_back("PlaybackStatus");
    if (next.volume != lastState.volume) changed.push_back("Volume");
    if (next.rate != lastState.rate) changed.push_back("Rate");
    if (next.loop != lastState.loop) changed.push_back("LoopStatus");
    if (next.shuffle != lastState.shuffle) changed.push_back("Shuffle");
    if (next.canNext != lastState.canNext) changed.push_back("CanGoNext");
    if (next.canPrevious != lastState.canPrevious) changed.push_back("CanGoPrevious");
    if (next.canPlay != lastState.canPlay) changed.push_back("CanPlay");
    if (next.canPause != lastState.canPause) changed.push_back("CanPause");
    if (next.canSeek != lastState.canSeek) changed.push_back("CanSeek");
    state = next;
    lastState = next;
    emitChanged(changed);
}

void MprisSession::updateMetadata(const SessionMetadata& next) {
    const bool changed = next.hasMedia != metadata.hasMedia || next.path != metadata.path ||
                         next.title != metadata.title || next.duration != metadata.duration;
    bool trackChanged = false;
    if (next.hasMedia) {
        if (!metadata.hasMedia || next.path != metadata.path) {
            ++trackCounter;
            trackId = "/org/mpris/MediaPlayer2/zuraplayer/Track/" + std::to_string(trackCounter);
            trackChanged = true;
        }
    } else {
        trackId = "/org/mpris/MediaPlayer2/TrackList/NoTrack";
    }
    metadata = next;
    if (changed || trackChanged) emitChanged({"Metadata"});
}

}  // namespace

std::unique_ptr<IMediaSession> createMediaSession() { return std::make_unique<MprisSession>(); }

bool forwardToRunningInstance(const std::vector<std::wstring>& files) {
    sd_bus* bus = nullptr;
    if (sd_bus_open_user(&bus) < 0) return false;

    sd_bus_error error = SD_BUS_ERROR_NULL;
    int r = sd_bus_call_method(bus, kBusName, kObjectPath, kRootInterface, "Raise", &error,
                               nullptr, nullptr);
    sd_bus_error_free(&error);
    if (r < 0) {
        sd_bus_unref(bus);
        return false;
    }

    if (!files.empty()) {
        std::vector<std::string> storage;
        storage.reserve(files.size());
        for (const auto& path : files) storage.push_back(encodeFileUri(pal::toUtf8(path)));

        sd_bus_message* call = nullptr;
        if (sd_bus_message_new_method_call(bus, &call, kBusName, kObjectPath, kAppInterface,
                                           "Open") >= 0) {
            int r = sd_bus_message_open_container(call, 'a', "s");
            for (const std::string& uri : storage) {
                if (r < 0) break;
                r = sd_bus_message_append(call, "s", uri.c_str());
            }
            if (r >= 0) r = sd_bus_message_close_container(call);
            if (r >= 0) {
                sd_bus_error callError = SD_BUS_ERROR_NULL;
                sd_bus_call(bus, call, 0, &callError, nullptr);
                sd_bus_error_free(&callError);
            }
            sd_bus_message_unref(call);
        }
    }

    sd_bus_flush(bus);
    sd_bus_unref(bus);
    return true;
}

}  // namespace platform

#endif  // ZURA_HAVE_MPRIS
