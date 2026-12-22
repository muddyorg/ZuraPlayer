#pragma once

#include <cstdint>

// One decoded video frame handed from the playback backend to the renderer.
//
// CPU path: `pixels` points at a BGRA buffer owned by the backend; it is only
// valid until the next tick.
//
// GPU path: `texture` is an ID3D11Texture2D rendered into directly by libmpv's
// D3D11 backend (zero copy) on Windows, or the GLuint name of the OpenGL
// texture holding the frame on Linux (cast into void*). The texture is owned
// by the backend and stays valid across frames until the video size changes.
struct VideoFrame {
    const uint8_t* pixels = nullptr;
    int width = 0;
    int height = 0;
    int stride = 0;
    bool fresh = false;
    void* texture = nullptr;
};
