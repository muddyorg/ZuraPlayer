#pragma once

#include <string>
#include <vector>

// Wayland native drag source (wl_data_device.start_drag + wl_data_source),
// offering text/uri-list and plain UTF-8 text. SDL3 has no public drag-out
// API, so the drag source observes pointer button presses through its own
// wl_pointer on SDL's wl_display, then blocks the caller until the drop
// finishes or is cancelled (mirroring the Windows OLE / X11 XDND sources).
namespace platform {

// Call once after the SDL Wayland window exists. wlDisplay is struct
// wl_display* and wlSurface is struct wl_surface* owned by SDL.
bool waylandDragInit(void* wlDisplay, void* wlSurface);
void waylandDragShutdown();

bool startFileDragWayland(const std::vector<std::wstring>& paths);

// Starts a compositor-driven interactive move using the pending pointer press
// serial. xdgToplevel is struct xdg_toplevel* exposed by SDL's window
// properties. Returns false without a pending left-button press serial.
bool waylandBeginWindowMove(void* xdgToplevel);

// Incoming file drops. waylandDndActive() reports whether this data device is
// currently handling a drag over the window (Mutter routes drags to the last
// wl_data_device created by a client, so SDL's own drop path does not see
// them). waylandPollDrop() returns true once a drop's URI/text payload has
// been read; coordinates are surface-local logical points.
bool waylandDndActive();
bool waylandPollDrop(std::vector<std::wstring>& files, float& x, float& y);

}  // namespace platform
