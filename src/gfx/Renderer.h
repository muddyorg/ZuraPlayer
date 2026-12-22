#pragma once

#include <memory>

#include "core/VideoFrame.h"
#include "ui/Ui.h"

// Renderer abstraction (M4-B).
//
// The shell composites two layers every frame:
//   * video  - the decoded frame (GPU texture when the backend gives us one),
//   * UI     - the self-drawn interface, which goes through gfx::Painter.
// How those two end up on screen is the only platform-specific part:
//   gfx/RendererWin32.cpp  D3D11 + DirectComposition (two swap chains)
//   gfx/RendererSkia.cpp   Skia surface + SDL texture (Linux)
//
// App only talks to this interface, so the ~3000 lines of UI and the whole
// playback layer stay free of platform graphics APIs.
namespace gfx {

class Painter;

class Renderer {
public:
    virtual ~Renderer() = default;

    // nativeWindow is the OS window handle (HWND on Windows, XID on X11);
    // toolkitWindow is the windowing toolkit's own handle (SDL_Window* for the
    // SDL backend, nullptr on Win32). Both are void* so this header stays
    // platform-neutral.
    virtual bool init(void* nativeWindow, void* toolkitWindow, int width, int height,
                      float dpi) = 0;
    virtual void resize(int width, int height) = 0;
    virtual void render(const UiState& state, const VideoFrame& video, float dpi, Ui& ui) = 0;
    virtual void shutdown() = 0;

    [[nodiscard]] virtual bool ok() const = 0;

    // HDR is only meaningful where the OS compositor supports a 10-bit output
    // path; the Linux backend reports false.
    [[nodiscard]] virtual bool hdrAvailable() const = 0;
    [[nodiscard]] virtual bool hdrEnabled() const = 0;
    virtual bool setHdrEnabled(bool enabled) = 0;

    // Drops the cached video texture, e.g. when playback stops.
    virtual void clearVideo() = 0;

    // The drawing surface handed to the UI. Created on first use.
    virtual Painter* painter() = 0;

    // Native graphics device for the player backend to render into
    // (ID3D11Device on Windows, GL context on Linux). nullptr when the
    // backend should fall back to CPU frames.
    virtual void* videoDevice() const = 0;
};

// Creates the renderer for the current platform.
std::unique_ptr<Renderer> createRenderer();

}  // namespace gfx