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

}  // namespace platform
