#pragma once

namespace gfx {

// Native OpenGL context handed from the Linux renderer to the playback backend
// through Renderer::videoDevice(). Mirrors what mpv_opengl_init_params needs:
// libmpv resolves every GL entry point through this callback, so the player
// never links against libGL directly.
struct GLContext {
    void* (*getProcAddress)(void* userdata, const char* name) = nullptr;
    void* userdata = nullptr;
};

}  // namespace gfx
