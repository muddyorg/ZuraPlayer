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

#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "platform/DragPayload.h"
#include "platform/Pal.h"

namespace platform {
namespace {

constexpr uint32_t kBtnLeft = 0x110;  // BTN_LEFT from linux/input-event-codes.h

struct WaylandDragState {
    wl_display* display = nullptr;
    wl_surface* surface = nullptr;
    wl_registry* registry = nullptr;
    wl_seat* seat = nullptr;
    wl_pointer* pointer = nullptr;
    wl_data_device_manager* manager = nullptr;
    wl_data_device* device = nullptr;

    bool haveSeat = false;
    bool haveManager = false;
    bool pointerCapable = false;
    uint32_t managerVersion = 0;

    uint32_t pressSerial = 0;
};

WaylandDragState g;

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
    }
}

void registryGlobalRemove(void*, wl_registry*, uint32_t) {}

const wl_registry_listener kRegistryListener = {
    registryGlobal,
    registryGlobalRemove,
};

// -------------------------------------------------------------- data device ----

void deviceDataOffer(void*, wl_data_device*, wl_data_offer*) {}
void deviceEnter(void*, wl_data_device*, uint32_t, wl_surface*, wl_fixed_t, wl_fixed_t,
                 wl_data_offer*) {}
void deviceLeave(void*, wl_data_device*) {}
void deviceMotion(void*, wl_data_device*, uint32_t, wl_fixed_t, wl_fixed_t) {}
void deviceDrop(void*, wl_data_device*) {}
void deviceSelection(void*, wl_data_device*, wl_data_offer*) {}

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

void destroyState() {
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

    // First roundtrip receives the globals and binds seat + manager; the
    // second receives the seat capabilities.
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

    wl_data_device_start_drag(g.device, ctx.source, g.surface, nullptr, g.pressSerial);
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
    return ctx.finished;
}

}  // namespace platform

#else  // !ZURA_HAVE_WAYLAND

namespace platform {

bool waylandDragInit(void*, void*) { return false; }
void waylandDragShutdown() {}

bool startFileDragWayland(const std::vector<std::wstring>&) { return false; }

}  // namespace platform

#endif  // ZURA_HAVE_WAYLAND
