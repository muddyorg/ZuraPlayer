// Wayland native drag source.
//
// SDL3 draws the window and pumps the default Wayland event queue, but exposes
// no drag-out API. This file binds its own wl_seat/wl_data_device_manager on
// SDL's wl_display: a version-1 wl_pointer records the serial of the initiating
// button press (dispatched by SDL's normal event pumping), and a wl_data_source
// serves text/uri-list / plain text while start_drag runs its own blocking event
// loop. The loop reads the shared display fd with libwayland's prepare/read API,
// so it cooperates with SDL's event queues and cursor thread.

#include "platform/DragSourceWayland.h"

#if defined(ZURA_HAVE_WAYLAND)

#include <wayland-client.h>

#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "platform/DragPayload.h"
#include "platform/Pal.h"

namespace platform {
namespace {

constexpr uint32_t kBtnLeft = 0x110;  // BTN_LEFT from linux/input-event-codes.h

struct WaylandOffer {
    wl_data_offer* offer = nullptr;
    std::vector<std::string> mimes;
    std::string dragMime;
    uint32_t sourceActions = 0;
    uint32_t action = 0;
    bool actionReceived = false;
};

struct PendingDrop {
    WaylandOffer* offer = nullptr;
    int readFd = -1;
    std::string data;
    float x = 0.0f;
    float y = 0.0f;
    double deadline = 0.0;
};

struct WaylandDragState {
    wl_display* display = nullptr;
    wl_surface* surface = nullptr;
    wl_registry* registry = nullptr;
    wl_seat* seat = nullptr;
    wl_pointer* pointer = nullptr;
    wl_data_device_manager* manager = nullptr;
    wl_data_device* device = nullptr;
    wl_compositor* compositor = nullptr;
    wl_shm* shm = nullptr;

    bool haveSeat = false;
    bool haveManager = false;
    bool pointerCapable = false;
    uint32_t managerVersion = 0;

    uint32_t pressSerial = 0;

    // Incoming drag-and-drop target state. Mutter's get_data_device() drops
    // the client's previous data device when a second one is created, so this
    // device shadows SDL's and SDL's own Wayland drop handling never sees
    // drags. We implement the target side here instead.
    std::vector<WaylandOffer*> offers;
    WaylandOffer* dragOffer = nullptr;
    float dropX = 0.0f;
    float dropY = 0.0f;
    PendingDrop* pendingDrop = nullptr;
};

WaylandDragState g;

void destroyOffer(WaylandOffer*& offer, bool finish, bool& changed) {
    if (!offer) return;
    // finish is only valid after the compositor sent a concrete action (not
    // NONE/ASK); otherwise Mutter raises a protocol error.
    if (finish && offer->actionReceived && offer->action != 0 &&
        offer->offer &&
        wl_data_offer_get_version(offer->offer) >= WL_DATA_OFFER_FINISH_SINCE_VERSION) {
        wl_data_offer_finish(offer->offer);
    }
    if (offer->offer) wl_data_offer_destroy(offer->offer);
    auto it = std::find(g.offers.begin(), g.offers.end(), offer);
    if (it != g.offers.end()) g.offers.erase(it);
    delete offer;
    offer = nullptr;
    changed = true;
}

void destroyOffer(WaylandOffer*& offer, bool finish) {
    bool changed = false;
    destroyOffer(offer, finish, changed);
    if (changed && g.display) wl_display_flush(g.display);
}

void discardPendingDrop(bool finish) {
    PendingDrop* pending = g.pendingDrop;
    if (!pending) return;
    g.pendingDrop = nullptr;
    if (pending->readFd >= 0) ::close(pending->readFd);
    destroyOffer(pending->offer, finish);
    delete pending;
}

struct DragContext {
    wl_data_source* source = nullptr;
    std::string uriList;
    std::string plainText;
    std::string acceptedMime;
    bool dropPerformed = false;
    bool cancelled = false;
    bool finished = false;
    uint32_t managerVersion = 0;
};

// -------------------------------------------------------------- pointer ----

void pointerEnter(void*, wl_pointer*, uint32_t, wl_surface*, wl_fixed_t, wl_fixed_t) {}
void pointerLeave(void*, wl_pointer*, uint32_t, wl_surface*) {}
void pointerMotion(void*, wl_pointer*, uint32_t, wl_fixed_t, wl_fixed_t) {}
void pointerAxis(void*, wl_pointer*, uint32_t, uint32_t, wl_fixed_t) {}

void pointerButton(void* data, wl_pointer*, uint32_t serial, uint32_t, uint32_t button,
                   uint32_t state) {
    auto* s = static_cast<WaylandDragState*>(data);
    if (button != kBtnLeft) return;
    if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
        // The serial is consumed by wl_data_device.start_drag. Keep it even if
        // the release arrives in the same SDL event batch.
        s->pressSerial = serial;
    }
}

// The pointer is bound at version 1, so only the first five events can arrive.
const wl_pointer_listener kPointerListener = {
    pointerEnter,
    pointerLeave,
    pointerMotion,
    pointerButton,
    pointerAxis,
};

// -------------------------------------------------------------- seat -------

void seatCapabilities(void* data, wl_seat*, uint32_t caps) {
    auto* s = static_cast<WaylandDragState*>(data);
    s->pointerCapable = (caps & WL_SEAT_CAPABILITY_POINTER) != 0;
}

void seatName(void*, wl_seat*, const char*) {}

// wl_seat version 1 only sends capabilities; the extra entries are for newer
// headers where the listener struct has more members than we need.
const wl_seat_listener kSeatListener = {
    seatCapabilities,
    seatName,
};

// ------------------------------------------------------------- registry ----

void registryGlobal(void* data, wl_registry* registry, uint32_t name, const char* interface,
                    uint32_t version) {
    auto* s = static_cast<WaylandDragState*>(data);
    if (std::strcmp(interface, wl_seat_interface.name) == 0 && !s->seat) {
        // Version 1 is enough: we only need capabilities + pointer press serial.
        s->seat = static_cast<wl_seat*>(
            wl_registry_bind(registry, name, &wl_seat_interface, 1));
        if (s->seat) wl_seat_add_listener(s->seat, &kSeatListener, s);
    } else if (std::strcmp(interface, wl_data_device_manager_interface.name) == 0 &&
               !s->manager) {
        // Version 3 adds dnd_drop_performed / dnd_finished / actions. Older
        // compositors still work: we then finish right after the data transfer.
        const uint32_t bindVersion = std::max(1u, std::min(version, 3u));
        s->manager = static_cast<wl_data_device_manager*>(
            wl_registry_bind(registry, name, &wl_data_device_manager_interface, bindVersion));
        s->managerVersion = bindVersion;
    } else if (std::strcmp(interface, wl_compositor_interface.name) == 0 && !s->compositor) {
        // Only used to create the drag icon surface; optional for drag-out.
        const uint32_t bindVersion = std::max(1u, std::min(version, 4u));
        s->compositor = static_cast<wl_compositor*>(
            wl_registry_bind(registry, name, &wl_compositor_interface, bindVersion));
    } else if (std::strcmp(interface, wl_shm_interface.name) == 0 && !s->shm) {
        s->shm = static_cast<wl_shm*>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
    }
}

void registryGlobalRemove(void*, wl_registry*, uint32_t) {}

const wl_registry_listener kRegistryListener = {
    registryGlobal,
    registryGlobalRemove,
};

// -------------------------------------------------------------- data device ----

void offerMime(void* data, wl_data_offer*, const char* mimeType) {
    auto* offer = static_cast<WaylandOffer*>(data);
    if (offer && mimeType) offer->mimes.emplace_back(mimeType);
}

void offerSourceActions(void* data, wl_data_offer*, uint32_t actions) {
    auto* offer = static_cast<WaylandOffer*>(data);
    if (offer) offer->sourceActions = actions;
}

void offerAction(void* data, wl_data_offer*, uint32_t action) {
    auto* offer = static_cast<WaylandOffer*>(data);
    if (offer) {
        offer->action = action;
        offer->actionReceived = true;
    }
}

const wl_data_offer_listener kOfferListener = {
    offerMime,
    offerSourceActions,
    offerAction,
};

bool offerHasMime(const WaylandOffer& offer, const char* mime) {
    for (const std::string& candidate : offer.mimes) {
        if (candidate == mime) return true;
    }
    return false;
}

std::string chooseDragMime(const WaylandOffer& offer) {
    // Nautilus/GTK offer text/uri-list alongside text/plain. Prefer the file
    // list; taking the text mime yields plain paths instead of file URIs.
    static const char* const kPreferred[] = {
        "text/uri-list",
        "text/plain;charset=utf-8",
        "text/plain",
        "UTF8_STRING",
    };
    for (const char* mime : kPreferred) {
        if (offerHasMime(offer, mime)) return mime;
    }
    return {};
}

void deviceDataOffer(void*, wl_data_device*, wl_data_offer* id) {
    if (!id) return;
    auto* offer = new WaylandOffer();
    offer->offer = id;
    g.offers.push_back(offer);
    wl_data_offer_set_user_data(id, offer);
    wl_data_offer_add_listener(id, &kOfferListener, offer);
}

void deviceEnter(void*, wl_data_device*, uint32_t serial, wl_surface*, wl_fixed_t x,
                 wl_fixed_t y, wl_data_offer* id) {
    if (g.dragOffer) destroyOffer(g.dragOffer, false);
    g.dropX = static_cast<float>(wl_fixed_to_double(x));
    g.dropY = static_cast<float>(wl_fixed_to_double(y));
    if (!id) return;

    auto* offer = static_cast<WaylandOffer*>(wl_data_offer_get_user_data(id));
    if (!offer) return;
    offer->dragMime = chooseDragMime(*offer);
    g.dragOffer = offer;

    if (offer->dragMime.empty()) {
        wl_data_offer_accept(id, serial, nullptr);
        return;
    }
    wl_data_offer_accept(id, serial, offer->dragMime.c_str());
    // Only offer COPY. If the source cannot copy (e.g. move-only), let the
    // drag be cancelled rather than deleting the user's originals.
    if (wl_data_offer_get_version(id) >= WL_DATA_OFFER_SET_ACTIONS_SINCE_VERSION &&
        (offer->sourceActions & WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY) != 0) {
        wl_data_offer_set_actions(id, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY,
                                  WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    }
}

void deviceLeave(void*, wl_data_device*) {
    if (g.dragOffer) destroyOffer(g.dragOffer, false);
}

void deviceMotion(void*, wl_data_device*, uint32_t, wl_fixed_t x, wl_fixed_t y) {
    if (!g.dragOffer) return;
    g.dropX = static_cast<float>(wl_fixed_to_double(x));
    g.dropY = static_cast<float>(wl_fixed_to_double(y));
}

void deviceDrop(void*, wl_data_device*) {
    WaylandOffer* offer = g.dragOffer;
    g.dragOffer = nullptr;
    if (!offer) return;
    if (offer->dragMime.empty()) {
        destroyOffer(offer, false);
        return;
    }

    discardPendingDrop(false);
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) {
        destroyOffer(offer, false);
        return;
    }
    // Non-blocking reads on our side; the write end handed to the source stays
    // blocking so large URI lists cannot fail with EAGAIN.
    const int readFlags = ::fcntl(fds[0], F_GETFL, 0);
    if (readFlags >= 0) ::fcntl(fds[0], F_SETFL, readFlags | O_NONBLOCK);

    auto* pending = new PendingDrop();
    pending->offer = offer;
    pending->readFd = fds[0];
    pending->x = g.dropX;
    pending->y = g.dropY;
    pending->deadline = pal::monotonicSeconds() + 5.0;
    g.pendingDrop = pending;

    wl_data_offer_receive(offer->offer, offer->dragMime.c_str(), fds[1]);
    ::close(fds[1]);
    if (g.display) wl_display_flush(g.display);
}

void deviceSelection(void*, wl_data_device*, wl_data_offer* id) {
    if (!id) return;
    auto* offer = static_cast<WaylandOffer*>(wl_data_offer_get_user_data(id));
    if (offer) destroyOffer(offer, false);
}

const wl_data_device_listener kDeviceListener = {
    deviceDataOffer,
    deviceEnter,
    deviceLeave,
    deviceMotion,
    deviceDrop,
    deviceSelection,
};

// -------------------------------------------------------------- data source ----

void writeAll(int fd, const std::string& data) {
    size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t written = ::write(fd, data.data() + offset, data.size() - offset);
        if (written > 0) {
            offset += size_t(written);
        } else if (written < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}

void sourceTarget(void* data, wl_data_source*, const char* mimeType) {
    auto* ctx = static_cast<DragContext*>(data);
    ctx->acceptedMime = mimeType ? mimeType : "";
}

void sourceSend(void* data, wl_data_source*, const char* mimeType, int32_t fd) {
    auto* ctx = static_cast<DragContext*>(data);
    const std::string mime = mimeType ? mimeType : "";
    const std::string& payload =
        mime == "text/uri-list" ? ctx->uriList : ctx->plainText;
    writeAll(fd, payload);
    ::close(fd);
    // Compositors older than wl_data_device_manager v3 have no dnd_finished.
    if (ctx->managerVersion < 3) ctx->finished = true;
}

void sourceCancelled(void* data, wl_data_source*) {
    auto* ctx = static_cast<DragContext*>(data);
    ctx->cancelled = true;
    ctx->finished = true;
}

void sourceDropPerformed(void* data, wl_data_source*) {
    auto* ctx = static_cast<DragContext*>(data);
    ctx->dropPerformed = true;
}

void sourceFinished(void* data, wl_data_source*) {
    auto* ctx = static_cast<DragContext*>(data);
    ctx->finished = true;
}

void sourceAction(void*, wl_data_source*, uint32_t) {}

// Manager v3 sends all six events; for older versions the compositor only ever
// emits the first three.
const wl_data_source_listener kSourceListener = {
    sourceTarget,
    sourceSend,
    sourceCancelled,
    sourceDropPerformed,
    sourceFinished,
    sourceAction,
};

// ------------------------------------------------------------- drag icon ----

constexpr int kDragIconSize = 44;

struct PremulColor {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;
};

void over(PremulColor& dst, float r, float g, float b, float a) {
    const float inv = 1.0f - a;
    dst.r = r * a + dst.r * inv;
    dst.g = g * a + dst.g * inv;
    dst.b = b * a + dst.b * inv;
    dst.a = a + dst.a * inv;
}

// Signed distance to a rounded rectangle (negative inside).
float roundRectDistance(float x, float y, float cx, float cy, float hx, float hy, float radius) {
    const float qx = std::abs(x - cx) - (hx - radius);
    const float qy = std::abs(y - cy) - (hy - radius);
    const float dx = std::max(qx, 0.0f);
    const float dy = std::max(qy, 0.0f);
    return std::sqrt(dx * dx + dy * dy) + std::min(std::max(qx, qy), 0.0f) - radius;
}

float edge(float ax, float ay, float bx, float by, float px, float py) {
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

bool inPlayTriangle(float x, float y) {
    const float e0 = edge(16.5f, 13.0f, 31.5f, 22.0f, x, y);
    const float e1 = edge(31.5f, 22.0f, 16.5f, 31.0f, x, y);
    const float e2 = edge(16.5f, 31.0f, 16.5f, 13.0f, x, y);
    return (e0 >= 0.0f && e1 >= 0.0f && e2 >= 0.0f) ||
           (e0 <= 0.0f && e1 <= 0.0f && e2 <= 0.0f);
}

// Draws a small rounded square badge with a blue ring and a white play glyph.
// 4x4 supersampling gives anti-aliased edges; the result is premultiplied
// ARGB8888 as Wayland shm buffers expect.
void drawDragIcon(uint32_t* pixels, int size) {
    constexpr int kSamples = 4;
    const float center = static_cast<float>(size) * 0.5f;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            PremulColor acc;
            for (int sy = 0; sy < kSamples; ++sy) {
                for (int sx = 0; sx < kSamples; ++sx) {
                    const float px = static_cast<float>(x) + (sx + 0.5f) / kSamples;
                    const float py = static_cast<float>(y) + (sy + 0.5f) / kSamples;
                    PremulColor sample;
                    if (roundRectDistance(px, py, center, center, 18.0f, 18.0f, 9.0f) <= 0.0f) {
                        over(sample, 0.10f, 0.11f, 0.14f, 0.92f);
                        if (roundRectDistance(px, py, center, center, 15.6f, 15.6f, 6.8f) > 0.0f) {
                            over(sample, 0.36f, 0.62f, 1.0f, 1.0f);
                        }
                        if (inPlayTriangle(px, py)) {
                            over(sample, 1.0f, 1.0f, 1.0f, 0.97f);
                        }
                    }
                    acc.r += sample.r;
                    acc.g += sample.g;
                    acc.b += sample.b;
                    acc.a += sample.a;
                }
            }
            const float inv = 1.0f / static_cast<float>(kSamples * kSamples);
            const auto toByte = [inv](float v) -> uint32_t {
                return static_cast<uint32_t>(std::lround(std::clamp(v * inv, 0.0f, 1.0f) * 255.0f));
            };
            const uint32_t a = toByte(acc.a);
            const uint32_t r = toByte(acc.r);
            const uint32_t g = toByte(acc.g);
            const uint32_t b = toByte(acc.b);
            pixels[y * size + x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
}

void bufferRelease(void*, wl_buffer*) {}

const wl_buffer_listener kBufferListener = {
    bufferRelease,
};

struct DragIcon {
    wl_surface* surface = nullptr;
    wl_buffer* buffer = nullptr;
    void* pixels = nullptr;
    size_t bytes = 0;
    int fd = -1;

    ~DragIcon() { release(); }

    void release() {
        if (surface) {
            wl_surface_destroy(surface);
            surface = nullptr;
        }
        if (buffer) {
            wl_buffer_destroy(buffer);
            buffer = nullptr;
        }
        if (pixels) {
            ::munmap(pixels, bytes);
            pixels = nullptr;
            bytes = 0;
        }
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
};

// Creates the drag icon surface when the compositor supports wl_shm. Failure
// is non-fatal: start_drag then uses a null icon (compositor cursor only).
void createDragIcon(DragIcon& icon) {
    if (!g.compositor || !g.shm) return;
    const int size = kDragIconSize;
    const int stride = size * 4;
    const size_t bytes = static_cast<size_t>(stride) * size;
    const int fd = ::memfd_create("zura-drag-icon", MFD_CLOEXEC);
    if (fd < 0) return;
    if (::ftruncate(fd, static_cast<off_t>(bytes)) != 0) {
        ::close(fd);
        return;
    }
    void* pixels = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (pixels == MAP_FAILED) {
        ::close(fd);
        return;
    }
    drawDragIcon(static_cast<uint32_t*>(pixels), size);

    wl_shm_pool* pool = wl_shm_create_pool(g.shm, fd, static_cast<int32_t>(bytes));
    if (!pool) {
        ::munmap(pixels, bytes);
        ::close(fd);
        return;
    }
    wl_buffer* buffer =
        wl_shm_pool_create_buffer(pool, 0, size, size, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    if (!buffer) {
        ::munmap(pixels, bytes);
        ::close(fd);
        return;
    }
    wl_buffer_add_listener(buffer, &kBufferListener, nullptr);

    wl_surface* surface = wl_compositor_create_surface(g.compositor);
    if (!surface) {
        wl_buffer_destroy(buffer);
        ::munmap(pixels, bytes);
        ::close(fd);
        return;
    }
    wl_surface_attach(surface, buffer, 0, 0);
    wl_surface_damage(surface, 0, 0, size, size);
    wl_surface_commit(surface);

    icon.surface = surface;
    icon.buffer = buffer;
    icon.pixels = pixels;
    icon.bytes = bytes;
    icon.fd = fd;
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string percentDecode(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size()) {
            const int hi = hexDigit(text[i + 1]);
            const int lo = hexDigit(text[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(text[i]);
    }
    return out;
}

bool uriToLocalPath(const std::string& uri, std::string& path) {
    std::string rest;
    if (uri.compare(0, 7, "file://") == 0) {
        rest = uri.substr(7);
        if (!rest.empty() && rest[0] == '/') {
            path = percentDecode(rest);
            return true;
        }
        const size_t slash = rest.find('/');
        if (slash == std::string::npos) return false;
        const std::string host = rest.substr(0, slash);
        if (!host.empty() && host != "localhost") {
            char hostname[256] = {};
            if (::gethostname(hostname, sizeof(hostname) - 1) != 0 || host != hostname) {
                return false;
            }
        }
        path = percentDecode(rest.substr(slash));
        return !path.empty();
    }
    if (uri.compare(0, 5, "file:") == 0) {
        rest = uri.substr(5);
        if (rest.empty() || rest[0] != '/') return false;
        path = percentDecode(rest);
        return true;
    }
    return false;
}

void parseDroppedText(const std::string& data, std::vector<std::wstring>& paths) {
    size_t start = 0;
    while (start <= data.size()) {
        size_t end = data.find('\n', start);
        if (end == std::string::npos) end = data.size();
        std::string line = data.substr(start, end - start);
        start = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        size_t first = 0;
        while (first < line.size() && (line[first] == ' ' || line[first] == '\t')) ++first;
        if (first > 0) line.erase(0, first);
        if (line.empty() || line[0] == '#') continue;

        std::string local;
        bool ok = false;
        if (line[0] == '/') {
            local = line;
            ok = true;
        } else {
            ok = uriToLocalPath(line, local);
        }
        if (!ok || local.empty()) continue;
        std::wstring wide = pal::fromUtf8(local);
        if (!wide.empty()) paths.push_back(std::move(wide));
    }
}

void destroyState() {
    discardPendingDrop(false);
    if (g.dragOffer) destroyOffer(g.dragOffer, false);
    for (WaylandOffer* offer : g.offers) {
        if (offer->offer) wl_data_offer_destroy(offer->offer);
        delete offer;
    }
    g.offers.clear();
    if (g.device) {
        wl_data_device_destroy(g.device);
        g.device = nullptr;
    }
    if (g.pointer) {
        wl_pointer_destroy(g.pointer);
        g.pointer = nullptr;
    }
    if (g.manager) {
        wl_data_device_manager_destroy(g.manager);
        g.manager = nullptr;
    }
    if (g.seat) {
        wl_seat_destroy(g.seat);
        g.seat = nullptr;
    }
    if (g.compositor) {
        wl_compositor_destroy(g.compositor);
        g.compositor = nullptr;
    }
    if (g.shm) {
        wl_shm_destroy(g.shm);
        g.shm = nullptr;
    }
    if (g.registry) {
        wl_registry_destroy(g.registry);
        g.registry = nullptr;
    }
    if (g.display) wl_display_flush(g.display);
    g.display = nullptr;
    g.surface = nullptr;
    g.haveSeat = false;
    g.haveManager = false;
    g.pointerCapable = false;
    g.managerVersion = 0;
    g.pressSerial = 0;
    g.dropX = 0.0f;
    g.dropY = 0.0f;
}

}  // namespace

bool waylandDragInit(void* wlDisplay, void* wlSurface) {
    if (!wlDisplay || !wlSurface) return false;
    if (g.registry) destroyState();

    g.display = static_cast<wl_display*>(wlDisplay);
    g.surface = static_cast<wl_surface*>(wlSurface);

    g.registry = wl_display_get_registry(g.display);
    if (!g.registry) return false;
    wl_registry_add_listener(g.registry, &kRegistryListener, &g);

    // First roundtrip receives the globals and binds seat + manager (+ optional
    // compositor/shm for the drag icon); the second receives seat capabilities.
    if (wl_display_roundtrip(g.display) < 0 || wl_display_roundtrip(g.display) < 0) {
        destroyState();
        return false;
    }
    if (!g.seat || !g.manager) {
        destroyState();
        return false;
    }

    g.device = wl_data_device_manager_get_data_device(g.manager, g.seat);
    if (!g.device) {
        destroyState();
        return false;
    }
    wl_data_device_add_listener(g.device, &kDeviceListener, &g);

    if (g.pointerCapable) {
        g.pointer = wl_seat_get_pointer(g.seat);
        if (g.pointer) wl_pointer_add_listener(g.pointer, &kPointerListener, &g);
    }
    wl_display_flush(g.display);
    return true;
}

void waylandDragShutdown() { destroyState(); }

bool waylandDndActive() {
    return g.dragOffer != nullptr || g.pendingDrop != nullptr;
}

bool waylandPollDrop(std::vector<std::wstring>& files, float& x, float& y) {
    PendingDrop* pending = g.pendingDrop;
    if (!pending) return false;

    bool eof = false;
    bool failed = false;
    char buffer[8192];
    while (!eof && !failed) {
        const ssize_t n = ::read(pending->readFd, buffer, sizeof(buffer));
        if (n > 0) {
            constexpr size_t kMaxDropBytes = 4u * 1024u * 1024u;
            if (pending->data.size() < kMaxDropBytes) {
                const size_t room = kMaxDropBytes - pending->data.size();
                pending->data.append(buffer, std::min(size_t(n), room));
            }
            continue;
        }
        if (n == 0) {
            eof = true;
        } else if (errno == EINTR) {
            continue;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            break;
        } else {
            failed = true;
        }
    }

    const bool timedOut =
        !eof && !failed && pal::monotonicSeconds() > pending->deadline;
    if (!eof && !failed && !timedOut) return false;

    bool delivered = false;
    if (eof && !failed) {
        std::vector<std::wstring> parsed;
        parseDroppedText(pending->data, parsed);
        if (!parsed.empty()) {
            files = std::move(parsed);
            x = pending->x;
            y = pending->y;
            delivered = true;
        }
    }

    g.pendingDrop = nullptr;
    if (pending->readFd >= 0) ::close(pending->readFd);
    bool changed = false;
    destroyOffer(pending->offer, eof && !failed, changed);
    delete pending;
    if (changed && g.display) wl_display_flush(g.display);
    return delivered;
}

bool waylandBeginWindowMove(void* xdgToplevel) {
    if (!g.display || !xdgToplevel || !g.seat || g.pressSerial == 0) return false;

    // xdg_toplevel.move is request opcode 5 in the stable xdg-shell protocol.
    // Calling it through wl_proxy_marshal_flags avoids pulling in generated
    // xdg-shell headers just for this one request.
    constexpr uint32_t kXdgToplevelMove = 5;
    auto* proxy = static_cast<wl_proxy*>(xdgToplevel);
    wl_proxy_marshal_flags(proxy, kXdgToplevelMove, nullptr,
                           wl_proxy_get_version(proxy), 0, g.seat, g.pressSerial);
    g.pressSerial = 0;
    wl_display_flush(g.display);
    return true;
}

bool startFileDragWayland(const std::vector<std::wstring>& paths) {
    if (paths.empty() || !g.display || !g.manager || !g.device || !g.surface) return false;
    if (!g.pointer || g.pressSerial == 0) return false;

    DragContext ctx;
    if (!buildDragPayload(paths, ctx.uriList, ctx.plainText)) return false;
    ctx.managerVersion = g.managerVersion;

    ctx.source = wl_data_device_manager_create_data_source(g.manager);
    if (!ctx.source) return false;
    wl_data_source_add_listener(ctx.source, &kSourceListener, &ctx);
    wl_data_source_offer(ctx.source, "text/uri-list");
    wl_data_source_offer(ctx.source, "text/plain;charset=utf-8");
    wl_data_source_offer(ctx.source, "text/plain");
    if (g.managerVersion >= 3) {
        wl_data_source_set_actions(ctx.source, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    }

    DragIcon icon;
    createDragIcon(icon);
    wl_data_device_start_drag(g.device, ctx.source, g.surface, icon.surface, g.pressSerial);
    g.pressSerial = 0;
    wl_display_flush(g.display);

    const double startTime = pal::monotonicSeconds();
    while (!ctx.finished) {
        if (wl_display_dispatch_pending(g.display) < 0) break;
        if (ctx.finished) break;
        if (wl_display_get_error(g.display) != 0) break;
        if (pal::monotonicSeconds() - startTime > 120.0) break;

        if (wl_display_prepare_read(g.display) == 0) {
            wl_display_flush(g.display);
            pollfd pfd{wl_display_get_fd(g.display), POLLIN, 0};
            const int ready = ::poll(&pfd, 1, 50);
            if (ready > 0 && (pfd.revents & POLLIN)) {
                if (wl_display_read_events(g.display) < 0) break;
            } else {
                wl_display_cancel_read(g.display);
                if (ready < 0 && errno != EINTR) break;
            }
        } else {
            // Pending events or another SDL thread holds the read lock; yield
            // briefly instead of spinning.
            if (wl_display_dispatch_pending(g.display) < 0) break;
            if (wl_display_get_error(g.display) != 0) break;
            ::poll(nullptr, 0, 5);
        }
    }

    // Destroy while ctx is still alive: libwayland discards queued events for
    // destroyed proxies, and any already-queued callback runs here.
    wl_data_source_destroy(ctx.source);
    ctx.source = nullptr;
    wl_display_dispatch_pending(g.display);
    wl_display_flush(g.display);
    icon.release();
    wl_display_flush(g.display);
    return ctx.finished;
}

}  // namespace platform

#else  // !ZURA_HAVE_WAYLAND

namespace platform {

bool waylandDragInit(void*, void*) { return false; }
void waylandDragShutdown() {}

bool waylandDndActive() { return false; }
bool waylandPollDrop(std::vector<std::wstring>&, float&, float&) { return false; }

bool startFileDragWayland(const std::vector<std::wstring>&) { return false; }
bool waylandBeginWindowMove(void*) { return false; }

}  // namespace platform

#endif  // ZURA_HAVE_WAYLAND
