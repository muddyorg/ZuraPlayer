#include "MpvPlayer.h"
#include "core/Strings.h"

#ifdef ZURA_WITH_MPV

#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_d3d11.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <string>

#include <cstring>

namespace {

std::wstring formatText(const wchar_t* format, ...) {
    wchar_t buffer[512]{};
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(buffer, 512, _TRUNCATE, format, args);
    va_end(args);
    return buffer;
}

std::wstring win32ErrorText(DWORD code) {
    wchar_t* buffer = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::wstring text;
    if (length && buffer) {
        text.assign(buffer, length);
        while (!text.empty() &&
               (text.back() == L'\n' || text.back() == L'\r' || text.back() == L' ')) {
            text.pop_back();
        }
    }
    if (buffer) LocalFree(buffer);
    if (text.empty()) text = L"Win32 error " + std::to_wstring(code);
    return text;
}

std::string toUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    std::string out(size_t(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), out.data(), length,
                        nullptr, nullptr);
    return out;
}

std::wstring fromUtf8(const char* text) {
    if (!text) return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (length <= 1) return {};
    std::wstring out(size_t(length - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), length);
    return out;
}

template <typename Fn>
bool resolve(HMODULE module, Fn& fn, const char* name) {
    fn = reinterpret_cast<Fn>(GetProcAddress(module, name));
    return fn != nullptr;
}

void parseTracks(const mpv_node& root, std::vector<TrackInfo>& audio,
                 std::vector<TrackInfo>& subtitles) {
    audio.clear();
    subtitles.clear();

    if (root.format != MPV_FORMAT_NODE_ARRAY || !root.u.list) return;

    const mpv_node_list* list = root.u.list;
    for (int i = 0; i < list->num; ++i) {
        const mpv_node& item = list->values[i];
        if (item.format != MPV_FORMAT_NODE_MAP || !item.u.list) continue;

        TrackInfo info;
        std::wstring type;

        const mpv_node_list* map = item.u.list;
        for (int j = 0; j < map->num; ++j) {
            const char* key = map->keys ? map->keys[j] : nullptr;
            const mpv_node& value = map->values[j];
            if (!key) continue;

            if (std::strcmp(key, "id") == 0 && value.format == MPV_FORMAT_INT64) {
                info.id = int(value.u.int64);
            } else if (std::strcmp(key, "type") == 0 && value.format == MPV_FORMAT_STRING) {
                type = fromUtf8(value.u.string);
            } else if (std::strcmp(key, "title") == 0 && value.format == MPV_FORMAT_STRING) {
                info.title = fromUtf8(value.u.string);
            } else if (std::strcmp(key, "lang") == 0 && value.format == MPV_FORMAT_STRING) {
                info.lang = fromUtf8(value.u.string);
            } else if (std::strcmp(key, "selected") == 0 && value.format == MPV_FORMAT_FLAG) {
                info.selected = value.u.flag != 0;
            } else if (std::strcmp(key, "external") == 0 && value.format == MPV_FORMAT_FLAG) {
                info.external = value.u.flag != 0;
            }
        }

        if (info.title.empty()) {
            info.title = info.lang.empty() ? L"Track " + std::to_wstring(info.id) : info.lang;
        }

        if (type == L"audio") {
            audio.push_back(std::move(info));
        } else if (type == L"sub") {
            subtitles.push_back(std::move(info));
        }
    }
}

}  // namespace

struct MpvPlayer::Api {
    HMODULE module = nullptr;

    using p_create = mpv_handle* (*)();
    using p_initialize = int (*)(mpv_handle*);
    using p_set_option_string = int (*)(mpv_handle*, const char*, const char*);
    using p_set_property_string = int (*)(mpv_handle*, const char*, const char*);
    using p_get_property = int (*)(mpv_handle*, const char*, mpv_format, void*);
    using p_set_property = int (*)(mpv_handle*, const char*, mpv_format, void*);
    using p_command = int (*)(mpv_handle*, const char**);
    using p_wait_event = mpv_event* (*)(mpv_handle*, double);
    using p_terminate_destroy = void (*)(mpv_handle*);
    using p_free = void (*)(void*);
    using p_error_string = const char* (*)(int);
    using p_client_api_version = unsigned long (*)();

    using p_render_create = int (*)(mpv_render_context**, mpv_handle*, mpv_render_param*);
    using p_render_update = uint64_t (*)(mpv_render_context*);
    using p_render_render = int (*)(mpv_render_context*, mpv_render_param*);
    using p_render_report_swap = void (*)(mpv_render_context*);
    using p_render_free = void (*)(mpv_render_context*);

    using p_observe_property = int (*)(mpv_handle*, uint64_t, const char*, mpv_format);
    using p_free_node_contents = void (*)(mpv_node*);

    p_create create = nullptr;
    p_initialize initialize = nullptr;
    p_set_option_string set_option_string = nullptr;
    p_set_property_string set_property_string = nullptr;
    p_get_property get_property = nullptr;
    p_set_property set_property = nullptr;
    p_command command = nullptr;
    p_wait_event wait_event = nullptr;
    p_terminate_destroy terminate_destroy = nullptr;
    p_free free_memory = nullptr;
    p_error_string error_string = nullptr;
    p_client_api_version client_api_version = nullptr;

    p_render_create render_create = nullptr;
    p_render_update render_update = nullptr;
    p_render_render render_render = nullptr;
    p_render_report_swap render_report_swap = nullptr;
    p_render_free render_free = nullptr;

    p_observe_property observe_property = nullptr;
    p_free_node_contents free_node_contents = nullptr;
};

std::unique_ptr<MpvPlayer> MpvPlayer::create(void* d3dDevice, std::wstring* error) {
    auto player = std::unique_ptr<MpvPlayer>(new MpvPlayer());
    if (!player->initialize(d3dDevice, error)) {
        return nullptr;
    }
    return player;
}

MpvPlayer::~MpvPlayer() {
    if (m_renderCtx && m_api && m_api->render_free) {
        m_api->render_free(m_renderCtx);
    }
    m_renderCtx = nullptr;
    if (m_mpv && m_api && m_api->terminate_destroy) {
        m_api->terminate_destroy(m_mpv);
    }
    m_mpv = nullptr;
    if (m_api && m_api->module) {
        FreeLibrary(m_api->module);
    }
}

bool MpvPlayer::initialize(void* d3dDevice, std::wstring* error) {
    if (d3dDevice) {
        m_device = static_cast<ID3D11Device*>(d3dDevice);
    }

    m_api = std::make_unique<Api>();

    const wchar_t* candidates[] = {L"libmpv-2.dll", L"mpv-2.dll", L"libmpv.dll"};
    DWORD loadError = 0;
    for (const wchar_t* name : candidates) {
        m_api->module = LoadLibraryW(name);
        if (m_api->module) break;
        loadError = GetLastError();
    }
    if (!m_api->module) {
        if (error) {
            const std::wstring detail = win32ErrorText(loadError);
            *error = formatText(tr(Str::Error_MpvMissingDll), loadError, detail.c_str());
        }
        return false;
    }

    HMODULE module = m_api->module;
    const char* missingSymbol = nullptr;
    auto require = [&](auto& fn, const char* name) {
        if (!missingSymbol && !resolve(module, fn, name)) {
            missingSymbol = name;
        }
    };
    require(m_api->create, "mpv_create");
    require(m_api->initialize, "mpv_initialize");
    require(m_api->set_option_string, "mpv_set_option_string");
    require(m_api->set_property_string, "mpv_set_property_string");
    require(m_api->get_property, "mpv_get_property");
    require(m_api->set_property, "mpv_set_property");
    require(m_api->command, "mpv_command");
    require(m_api->wait_event, "mpv_wait_event");
    require(m_api->terminate_destroy, "mpv_terminate_destroy");
    require(m_api->free_memory, "mpv_free");
    require(m_api->error_string, "mpv_error_string");

    if (missingSymbol) {
        if (error) {
            *error = formatText(tr(Str::Error_MpvMissingSymbol),
                                fromUtf8(missingSymbol).c_str());
        }
        FreeLibrary(module);
        m_api->module = nullptr;
        m_api.reset();
        return false;
    }

    resolve(module, m_api->render_create, "mpv_render_context_create");
    resolve(module, m_api->render_update, "mpv_render_context_update");
    resolve(module, m_api->render_render, "mpv_render_context_render");
    resolve(module, m_api->render_report_swap, "mpv_render_context_report_swap");
    resolve(module, m_api->render_free, "mpv_render_context_free");
    resolve(module, m_api->observe_property, "mpv_observe_property");
    resolve(module, m_api->free_node_contents, "mpv_free_node_contents");

    m_mpv = m_api->create();
    if (!m_mpv) {
        if (error) *error = tr(Str::Error_MpvCreateFailed);
        return false;
    }

    m_api->set_option_string(m_mpv, "vo", "libmpv");
    m_api->set_option_string(m_mpv, "hwdec", "auto-safe");
    m_api->set_option_string(m_mpv, "idle", "yes");
    m_api->set_option_string(m_mpv, "keep-open", "yes");
    m_api->set_option_string(m_mpv, "terminal", "no");
    m_api->set_option_string(m_mpv, "input-default-bindings", "no");
    m_api->set_option_string(m_mpv, "osc", "no");
    m_api->set_option_string(m_mpv, "osd-level", "0");
    m_api->set_option_string(m_mpv, "sub-auto", "fuzzy");
    m_api->set_option_string(m_mpv, "sub-visibility", "yes");
    m_api->set_option_string(m_mpv, "sub-ass-override", "force");
    m_api->set_option_string(m_mpv, "tone-mapping", "auto");
    m_api->set_option_string(m_mpv, "hdr-compute-peak", "yes");
    m_api->set_option_string(m_mpv, "audio-client-name", "ZuraPlayer");

    const int initResult = m_api->initialize(m_mpv);
    if (initResult < 0) {
        if (error) {
            const char* mpvError = m_api->error_string ? m_api->error_string(initResult) : nullptr;
            const std::wstring detail = mpvError ? fromUtf8(mpvError) : std::wstring();
            *error = formatText(tr(Str::Error_MpvInitFailed), initResult, detail.c_str());
        }
        m_api->terminate_destroy(m_mpv);
        m_mpv = nullptr;
        return false;
    }

    if (m_api->observe_property) {
        m_api->observe_property(m_mpv, 1, "track-list", MPV_FORMAT_NODE);
    }

    const bool canRender = m_api->render_create && m_api->render_update &&
                           m_api->render_render && m_api->render_free;

    if (canRender && m_device) {
        mpv_d3d11_init_params init{m_device.Get()};
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_D3D11)},
            {MPV_RENDER_PARAM_D3D11_INIT_PARAMS, &init},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        if (m_api->render_create(&m_renderCtx, m_mpv, params) >= 0) {
            m_useD3D11 = true;
        } else {
            m_renderCtx = nullptr;
        }
    }

    if (canRender && !m_renderCtx) {
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_SW)},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        if (m_api->render_create(&m_renderCtx, m_mpv, params) < 0) {
            m_renderCtx = nullptr;
        }
    }

    return true;
}

bool MpvPlayer::open(const std::wstring& path) {
    if (!m_mpv) return false;

    const std::string utf8 = toUtf8(path);
    const char* args[] = {"loadfile", utf8.c_str(), "replace", nullptr};
    if (m_api->command(m_mpv, args) < 0) return false;

    m_pendingSeek = -1.0;
    m_stopped = false;
    m_snap = {};
    m_snap.state = PlayState::Opening;
    m_snap.duration = 0.0;
    if (m_snap.volume <= 0.0) m_snap.volume = 100.0;
    m_snap.title = std::filesystem::path(path).filename().wstring();
    return true;
}

bool MpvPlayer::openAt(const std::wstring& path, double startSeconds) {
    if (!open(path)) return false;
    if (startSeconds > 0.5) {
        m_pendingSeek = startSeconds;
    }
    return true;
}

void MpvPlayer::play() {
    if (!m_mpv) return;
    int pause = 0;
    m_api->set_property(m_mpv, "pause", MPV_FORMAT_FLAG, &pause);
}

void MpvPlayer::pause() {
    if (!m_mpv) return;
    int pause = 1;
    m_api->set_property(m_mpv, "pause", MPV_FORMAT_FLAG, &pause);
}

void MpvPlayer::togglePause() {
    if (m_snap.state == PlayState::Playing) {
        pause();
    } else {
        play();
    }
}

void MpvPlayer::stop() {
    if (!m_mpv) return;

    const char* args[] = {"stop", nullptr};
    m_api->command(m_mpv, args);
    m_stopped = true;

    const double volume = m_snap.volume;
    const bool muted = m_snap.muted;

    m_snap = {};
    m_snap.volume = volume;
    m_snap.muted = muted;
    m_snap.state = PlayState::Idle;

    m_pendingSeek = -1.0;
    m_texture.Reset();
    m_textureWidth = 0;
    m_textureHeight = 0;
    m_frameBuffer.clear();
    m_frameWidth = 0;
    m_frameHeight = 0;
    m_frameDirty = false;
    m_forceRender = false;
}

void MpvPlayer::seek(double seconds) {
    if (!m_mpv) return;
    m_api->set_property(m_mpv, "time-pos", MPV_FORMAT_DOUBLE, &seconds);
}

void MpvPlayer::setVolume(double volume) {
    if (!m_mpv) return;
    m_api->set_property(m_mpv, "volume", MPV_FORMAT_DOUBLE, &volume);
}

void MpvPlayer::setMuted(bool muted) {
    if (!m_mpv) return;
    int flag = muted ? 1 : 0;
    m_api->set_property(m_mpv, "mute", MPV_FORMAT_FLAG, &flag);
}

void MpvPlayer::setSpeed(double speed) {
    if (!m_mpv) return;
    m_api->set_property(m_mpv, "speed", MPV_FORMAT_DOUBLE, &speed);
}

void MpvPlayer::tick() {
    if (!m_mpv) return;

    while (true) {
        mpv_event* event = m_api->wait_event(m_mpv, 0.0);
        if (!event || event->event_id == MPV_EVENT_NONE) break;
        if (event->event_id == MPV_EVENT_SHUTDOWN) break;

        if (event->event_id == MPV_EVENT_PROPERTY_CHANGE && event->data) {
            auto* property = static_cast<mpv_event_property*>(event->data);
            if (property->name && std::strcmp(property->name, "track-list") == 0 &&
                property->format == MPV_FORMAT_NODE && property->data) {
                parseTracks(*static_cast<mpv_node*>(property->data), m_audioTracks,
                            m_subtitleTracks);
            }
        }
    }

    if (m_stopped) {
        int idle = 0;
        m_api->get_property(m_mpv, "idle-active", MPV_FORMAT_FLAG, &idle);
        if (idle) m_stopped = false;
        m_snap.state = PlayState::Idle;
        m_snap.position = 0.0;
        return;
    }

    double value = 0.0;
    if (m_api->get_property(m_mpv, "duration", MPV_FORMAT_DOUBLE, &value) >= 0 && value > 0.0) {
        m_snap.duration = value;
    }
    if (m_api->get_property(m_mpv, "time-pos", MPV_FORMAT_DOUBLE, &value) >= 0) {
        m_snap.position = value;
    }
    if (m_api->get_property(m_mpv, "volume", MPV_FORMAT_DOUBLE, &value) >= 0) {
        m_snap.volume = value;
    }
    if (m_api->get_property(m_mpv, "speed", MPV_FORMAT_DOUBLE, &value) >= 0) {
        m_snap.speed = value;
    }

    if (m_pendingSeek >= 0.0 && m_snap.duration > 0.0) {
        const double target = m_pendingSeek;
        m_pendingSeek = -1.0;
        seek(target);
    }

    int mute = 0;
    if (m_api->get_property(m_mpv, "mute", MPV_FORMAT_FLAG, &mute) >= 0) {
        m_snap.muted = mute != 0;
    }

    int idle = 0;
    int eof = 0;
    int pause = 0;
    m_api->get_property(m_mpv, "idle-active", MPV_FORMAT_FLAG, &idle);
    m_api->get_property(m_mpv, "eof-reached", MPV_FORMAT_FLAG, &eof);
    m_api->get_property(m_mpv, "pause", MPV_FORMAT_FLAG, &pause);

    if (idle) {
        if (m_snap.state != PlayState::Opening) m_snap.state = PlayState::Idle;
    } else if (eof) {
        m_snap.state = PlayState::Ended;
    } else if (pause) {
        m_snap.state = PlayState::Paused;
    } else {
        m_snap.state = PlayState::Playing;
    }

    char* title = nullptr;
    if (m_api->get_property(m_mpv, "media-title", MPV_FORMAT_STRING, &title) >= 0 && title) {
        std::wstring wide = fromUtf8(title);
        if (!wide.empty()) m_snap.title = std::move(wide);
        m_api->free_memory(title);
    }

    char* hwdec = nullptr;
    if (m_api->get_property(m_mpv, "hwdec-current", MPV_FORMAT_STRING, &hwdec) >= 0 && hwdec) {
        std::wstring hwdecName = fromUtf8(hwdec);
        if (hwdecName.empty() || hwdecName == L"no") hwdecName = L"software";
        m_snap.decoder = std::move(hwdecName);
        m_api->free_memory(hwdec);
    }

    updateVideo();
}

void MpvPlayer::updateVideo() {
    if (!m_renderCtx || !m_mpv) return;
    if (m_useD3D11) {
        updateVideoD3D11();
    } else {
        updateVideoSoftware();
    }
}

void MpvPlayer::updateVideoD3D11() {
    int64_t width = 0;
    int64_t height = 0;
    m_api->get_property(m_mpv, "dwidth", MPV_FORMAT_INT64, &width);
    m_api->get_property(m_mpv, "dheight", MPV_FORMAT_INT64, &height);
    if (width <= 0 || height <= 0 || !m_device) return;

    const bool resized = (int(width) != m_textureWidth || int(height) != m_textureHeight);
    if (resized) {
        m_texture.Reset();

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = UINT(width);
        desc.Height = UINT(height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = m_textureFormat;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

        if (FAILED(m_device->CreateTexture2D(&desc, nullptr, &m_texture))) {
            return;
        }
        m_textureWidth = int(width);
        m_textureHeight = int(height);
    }

    const uint64_t flags = m_api->render_update(m_renderCtx);
    if (!resized && !m_forceRender && !(flags & MPV_RENDER_UPDATE_FRAME)) return;

    mpv_d3d11_fbo fbo{m_texture.Get()};
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_D3D11_FBO, &fbo},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };

    if (m_api->render_render(m_renderCtx, params) >= 0) {
        if (m_api->render_report_swap) {
            m_api->render_report_swap(m_renderCtx);
        }
        m_frameDirty = true;
        m_forceRender = false;
    }
}

void MpvPlayer::updateVideoSoftware() {
    int64_t width = 0;
    int64_t height = 0;
    m_api->get_property(m_mpv, "dwidth", MPV_FORMAT_INT64, &width);
    m_api->get_property(m_mpv, "dheight", MPV_FORMAT_INT64, &height);
    if (width <= 0 || height <= 0) return;

    const bool resized = (int(width) != m_frameWidth || int(height) != m_frameHeight);
    if (resized) {
        m_frameWidth = int(width);
        m_frameHeight = int(height);
        m_frameBuffer.resize(size_t(m_frameWidth) * size_t(m_frameHeight) * 4);
    }

    const uint64_t flags = m_api->render_update(m_renderCtx);
    if (!resized && !m_forceRender && !(flags & MPV_RENDER_UPDATE_FRAME)) return;

    int size[2] = {m_frameWidth, m_frameHeight};
    size_t stride = size_t(m_frameWidth) * 4;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_SW_SIZE, size},
        {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>("bgr0")},
        {MPV_RENDER_PARAM_SW_STRIDE, &stride},
        {MPV_RENDER_PARAM_SW_POINTER, m_frameBuffer.data()},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };

    if (m_api->render_render(m_renderCtx, params) >= 0) {
        if (m_api->render_report_swap) {
            m_api->render_report_swap(m_renderCtx);
        }
        m_frameDirty = true;
        m_forceRender = false;
    }
}

VideoFrame MpvPlayer::videoFrame() {
    if (!m_frameDirty) {
        return {};
    }
    m_frameDirty = false;

    if (m_useD3D11 && m_texture) {
        return VideoFrame{nullptr, m_textureWidth, m_textureHeight, 0, true, m_texture.Get()};
    }
    if (m_frameBuffer.empty()) {
        return {};
    }
    return VideoFrame{m_frameBuffer.data(), m_frameWidth, m_frameHeight, m_frameWidth * 4, true,
                      nullptr};
}

std::vector<TrackInfo> MpvPlayer::audioTracks() const {
    return m_audioTracks;
}

std::vector<TrackInfo> MpvPlayer::subtitleTracks() const {
    return m_subtitleTracks;
}

void MpvPlayer::selectAudioTrack(int id) {
    if (!m_mpv) return;
    if (id < 0) {
        m_api->set_property_string(m_mpv, "aid", "no");
        return;
    }
    int64_t value = id;
    m_api->set_property(m_mpv, "aid", MPV_FORMAT_INT64, &value);
}

void MpvPlayer::selectSubtitleTrack(int id) {
    if (!m_mpv) return;
    m_forceRender = true;
    if (id < 0) {
        m_api->set_property_string(m_mpv, "sid", "no");
        return;
    }
    int64_t value = id;
    m_api->set_property(m_mpv, "sid", MPV_FORMAT_INT64, &value);
}

bool MpvPlayer::loadSubtitle(const std::wstring& path) {
    if (!m_mpv) return false;
    const std::string utf8 = toUtf8(path);
    const char* args[] = {"sub-add", utf8.c_str(), "select", nullptr};
    return m_api->command(m_mpv, args) >= 0;
}

void MpvPlayer::setSubtitleVisible(bool visible) {
    if (!m_mpv) return;
    int flag = visible ? 1 : 0;
    m_api->set_property(m_mpv, "sub-visibility", MPV_FORMAT_FLAG, &flag);
    m_forceRender = true;
}

bool MpvPlayer::screenshot(const std::wstring& path) {
    if (!m_mpv) return false;

    const std::string utf8 = toUtf8(path);
    const char* args[] = {"screenshot-to-file", utf8.c_str(), "video", nullptr};
    return m_api->command(m_mpv, args) >= 0;
}

void MpvPlayer::setSubtitleDelay(double seconds) {
    if (!m_mpv) return;
    m_api->set_property(m_mpv, "sub-delay", MPV_FORMAT_DOUBLE, &seconds);
}

void MpvPlayer::setAudioDelay(double seconds) {
    if (!m_mpv) return;
    m_api->set_property(m_mpv, "audio-delay", MPV_FORMAT_DOUBLE, &seconds);
}

void MpvPlayer::setAspectOverride(const std::wstring& spec) {
    if (!m_mpv) return;
    const std::string utf8 = toUtf8(spec);
    m_api->set_property_string(m_mpv, "video-aspect-override", utf8.c_str());
}

void MpvPlayer::setRotation(int degrees) {
    if (!m_mpv) return;
    int64_t value = degrees;
    m_api->set_property(m_mpv, "video-rotate", MPV_FORMAT_INT64, &value);
}

// Advances exactly one frame while paused; while playing it behaves like a
// single-step nudge and playback continues.
void MpvPlayer::stepFrame() {
    if (!m_mpv) return;
    const char* args[] = {"frame-step", nullptr};
    m_api->command(m_mpv, args);
}

// deinterlace is a plain mpv flag; the decoder picks the best available method.
void MpvPlayer::setDeinterlace(bool enabled) {
    if (!m_mpv) return;
    int flag = enabled ? 1 : 0;
    m_api->set_property(m_mpv, "deinterlace", MPV_FORMAT_FLAG, &flag);
}

void MpvPlayer::setVideoFlip(bool horizontal, bool vertical) {
    m_flipH = horizontal;
    m_flipV = vertical;
    applyVideoFilters();
}

void MpvPlayer::setVideoFilter(VideoFilter filter, bool enabled) {
    if (filter == VideoFilter::Sharpen) {
        m_sharpen = enabled;
    } else {
        m_denoise = enabled;
    }
    applyVideoFilters();
}

// mpv keeps a single video filter chain, so keep every toggle in one list and
// replace the chain whenever something changes.
void MpvPlayer::applyVideoFilters() {
    if (!m_mpv) return;

    std::string chain;
    auto append = [&chain](const char* name) {
        if (!chain.empty()) chain += ',';
        chain += name;
    };
    if (m_flipH) append("hflip");
    if (m_flipV) append("vflip");
    if (m_sharpen) append("unsharp");
    if (m_denoise) append("hqdn3d");

    m_api->set_property_string(m_mpv, "vf", chain.c_str());
}

// mpv's equalizer properties are integer percentages around a neutral 0.
void MpvPlayer::setVideoEqualizer(int brightness, int contrast, int saturation,
                                  int gamma) {
    if (!m_mpv) return;

    const int64_t values[] = {brightness, contrast, saturation, gamma};
    const char* const names[] = {"brightness", "contrast", "saturation", "gamma"};
    for (int i = 0; i < 4; ++i) {
        int64_t value = std::clamp<int64_t>(values[i], -100, 100);
        m_api->set_property(m_mpv, names[i], MPV_FORMAT_INT64, &value);
    }
}

// Channel isolation is done with a pan filter; clearing the chain restores
// normal stereo mixdown.
void MpvPlayer::setAudioChannelMode(AudioChannelMode mode) {
    if (!m_mpv) return;

    switch (mode) {
        case AudioChannelMode::LeftOnly:
            m_api->set_property_string(m_mpv, "af", "pan=stereo|c0=FL|c1=FL");
            break;
        case AudioChannelMode::RightOnly:
            m_api->set_property_string(m_mpv, "af", "pan=stereo|c0=FR|c1=FR");
            break;
        case AudioChannelMode::Stereo:
        default:
            m_api->set_property_string(m_mpv, "af", "");
            break;
    }
}

// hwdec is read when a file is loaded, so the App re-opens the current file
// after changing this to make the switch immediate.
void MpvPlayer::setHardwareDecoding(HwDecMode mode) {
    if (!m_mpv) return;

    const char* value = "auto-safe";
    switch (mode) {
        case HwDecMode::D3D11VA:
            value = "d3d11va";
            break;
        case HwDecMode::Software:
            value = "no";
            break;
        case HwDecMode::Auto:
        default:
            value = "auto-safe";
            break;
    }
    m_api->set_property_string(m_mpv, "hwdec", value);
}

std::vector<AudioDeviceInfo> MpvPlayer::audioDevices() const {
    std::vector<AudioDeviceInfo> devices;
    if (!m_mpv) return devices;

    // Mark the currently routed device so the menu can tick it.
    std::wstring current;
    char* currentName = nullptr;
    if (m_api->get_property(m_mpv, "audio-device", MPV_FORMAT_STRING, &currentName) >= 0 &&
        currentName) {
        current = fromUtf8(currentName);
        m_api->free_memory(currentName);
    }

    mpv_node root{};
    if (m_api->get_property(m_mpv, "audio-device-list", MPV_FORMAT_NODE, &root) < 0) {
        return devices;
    }

    if (root.format == MPV_FORMAT_NODE_ARRAY && root.u.list) {
        for (int i = 0; i < root.u.list->num; ++i) {
            const mpv_node& entry = root.u.list->values[i];
            if (entry.format != MPV_FORMAT_NODE_MAP || !entry.u.list) continue;

            AudioDeviceInfo info;
            for (int j = 0; j < entry.u.list->num; ++j) {
                const char* key = entry.u.list->keys ? entry.u.list->keys[j] : nullptr;
                const mpv_node& value = entry.u.list->values[j];
                if (!key || value.format != MPV_FORMAT_STRING || !value.u.string) continue;

                if (std::strcmp(key, "name") == 0) {
                    info.name = fromUtf8(value.u.string);
                } else if (std::strcmp(key, "description") == 0) {
                    info.description = fromUtf8(value.u.string);
                }
            }

            if (info.name.empty()) continue;
            if (info.description.empty()) info.description = info.name;
            info.selected = info.name == current;
            devices.push_back(std::move(info));
        }
    }

    m_api->free_node_contents(&root);
    return devices;
}

void MpvPlayer::setAudioDevice(const std::wstring& name) {
    if (!m_mpv || name.empty()) return;
    const std::string utf8 = toUtf8(name);
    m_api->set_property_string(m_mpv, "audio-device", utf8.c_str());
}

// Query the properties the "属性" card needs. Every lookup is best-effort:
// missing properties (no video track, live streams, ...) leave defaults and
// the panel skips those rows.
MediaInfo MpvPlayer::mediaInfo() const {
    MediaInfo info;
    if (!m_mpv) return info;

    int64_t integer = 0;
    if (m_api->get_property(m_mpv, "width", MPV_FORMAT_INT64, &integer) >= 0) {
        info.width = int(integer);
    }
    if (m_api->get_property(m_mpv, "height", MPV_FORMAT_INT64, &integer) >= 0) {
        info.height = int(integer);
    }
    double number = 0.0;
    if (m_api->get_property(m_mpv, "container-fps", MPV_FORMAT_DOUBLE, &number) >= 0) {
        info.fps = number;
    }
    info.duration = m_snap.duration;

    auto readString = [&](const char* name, std::wstring& out) {
        char* text = nullptr;
        if (m_api->get_property(m_mpv, name, MPV_FORMAT_STRING, &text) >= 0 && text) {
            out = fromUtf8(text);
            m_api->free_memory(text);
        }
    };
    readString("video-codec", info.videoCodec);
    readString("audio-codec-name", info.audioCodec);
    readString("file-format", info.container);

    if (m_api->get_property(m_mpv, "file-size", MPV_FORMAT_INT64, &integer) >= 0) {
        info.fileSize = integer;
    }

    if (info.duration > 0.5 && info.fileSize > 0) {
        info.bitrateKbps = double(info.fileSize) * 8.0 / info.duration / 1000.0;
    }
    return info;
}

std::wstring MpvPlayer::backendName() const {
    return tr(Str::Backend_MpvD3D11);
}

void MpvPlayer::setOutputFormat(PixelFormat format) {
    const DXGI_FORMAT target = format == PixelFormat::Rgb10A2
                                   ? DXGI_FORMAT_R10G10B10A2_UNORM
                                   : DXGI_FORMAT_B8G8R8A8_UNORM;
    if (target == m_textureFormat) return;

    m_textureFormat = target;
    m_texture.Reset();
    m_textureWidth = 0;
    m_textureHeight = 0;

    if (m_mpv) {
        m_api->set_property_string(m_mpv, "target-colorspace-hint",
                                   target == DXGI_FORMAT_R10G10B10A2_UNORM ? "yes" : "no");
    }
}

void MpvPlayer::reloadSubtitleTrack() {
    if (!m_mpv || !m_api || !m_api->get_property) return;

    char* sidStr = nullptr;
    if (m_api->get_property(m_mpv, "sid", MPV_FORMAT_STRING, &sidStr) < 0 || !sidStr) {
        return;
    }
    const std::string sid = sidStr;
    m_api->free_memory(sidStr);

    if (sid == "no" || sid.empty()) return;

    int64_t id = -1;
    try {
        id = std::stoll(sid);
    } catch (...) {
        return;
    }
    if (id < 0) return;

    // External tracks: sub-reload unloads and re-adds the track.
    if (m_api->command) {
        const char* reload[] = {"sub-reload", nullptr};
        m_api->command(m_mpv, reload);
    }

    // Embedded tracks ignore sub-reload; re-selecting the track rebuilds the
    // libass session so the new style options are picked up immediately.
    m_api->set_property_string(m_mpv, "sid", "no");
    m_api->set_property(m_mpv, "sid", MPV_FORMAT_INT64, &id);
}

void MpvPlayer::setSubtitleStyle(const SubtitleStyle& style) {
    if (!m_mpv) return;

    m_forceRender = true;

    const std::string size = std::to_string(std::clamp(style.fontSize, 20, 96));
    m_api->set_property_string(m_mpv, "sub-font-size", size.c_str());
    m_api->set_property_string(m_mpv, "sub-back-color",
                               style.background ? "#B0000000" : "#00000000");
    m_api->set_property_string(m_mpv, "sub-border-size", style.border ? "3" : "0");

    const std::string font = toUtf8(style.font);
    if (!font.empty()) {
        m_api->set_property_string(m_mpv, "sub-font", font.c_str());
    }

    char color[16]{};
    snprintf(color, sizeof(color), "#%06X", style.color & 0xFFFFFFu);
    m_api->set_property_string(m_mpv, "sub-color", color);

    // Re-selecting the current track rebuilds the libass session; otherwise the
    // already-displayed subtitles keep the old style until the track reloads.
    reloadSubtitleTrack();
}

PlayerSnapshot MpvPlayer::snapshot() const {
    return m_snap;
}

#endif  // ZURA_WITH_MPV
