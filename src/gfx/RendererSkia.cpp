// Linux renderer: SDL3 OpenGL context + one small GL compositor.
//
// Video and UI are composited into the default framebuffer in the same order as
// the Windows two-swapchain stack: video underneath (letterboxed inside the
// area left of the docked playlist), UI on top with premultiplied alpha. The UI
// is drawn by Skia into a raster surface first, because Skia's raster backend
// is the only one wired into PainterSkia and does not depend on Ganesh/GL
// bindings being present in the vcpkg build.

#include "gfx/RendererSkia.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

#include "gfx/GLContext.h"
#include "gfx/PainterSkia.h"
#include "platform/Pal.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"
#if defined(__linux__)
#include <fontconfig/fontconfig.h>

#include "include/ports/SkFontMgr_fontconfig.h"
#include "include/ports/SkFontScanner_FreeType.h"
#endif

namespace gfx {

// Minimal GL types/constants so this file does not depend on system GL headers;
// every entry point is loaded through SDL_GL_GetProcAddress and goes through
// the same context libmpv resolves names from.
namespace {

using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
using GLfloat = float;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLchar = char;
using GLsizeiptr = std::ptrdiff_t;

constexpr GLenum GL_TRIANGLE_STRIP = 0x0005;
constexpr GLenum GL_TEXTURE_2D = 0x0DE1;
constexpr GLenum GL_RGBA = 0x1908;
constexpr GLenum GL_RGBA8 = 0x8058;
constexpr GLenum GL_BGRA = 0x80E1;
constexpr GLenum GL_UNSIGNED_BYTE = 0x1401;
constexpr GLenum GL_FLOAT = 0x1406;
constexpr GLenum GL_TEXTURE_MIN_FILTER = 0x2801;
constexpr GLenum GL_TEXTURE_MAG_FILTER = 0x2800;
constexpr GLenum GL_TEXTURE_WRAP_S = 0x2802;
constexpr GLenum GL_TEXTURE_WRAP_T = 0x2803;
constexpr GLint GL_LINEAR = 0x2601;
constexpr GLint GL_CLAMP_TO_EDGE = 0x812F;
constexpr GLenum GL_BLEND = 0x0BE2;
constexpr GLenum GL_ONE = 1;
constexpr GLenum GL_ONE_MINUS_SRC_ALPHA = 0x0303;
constexpr GLbitfield GL_COLOR_BUFFER_BIT = 0x4000;
constexpr GLenum GL_VERTEX_SHADER = 0x8B31;
constexpr GLenum GL_FRAGMENT_SHADER = 0x8B30;
constexpr GLenum GL_COMPILE_STATUS = 0x8B81;
constexpr GLenum GL_LINK_STATUS = 0x8B82;
constexpr GLenum GL_TEXTURE0 = 0x84C0;
constexpr GLenum GL_UNPACK_ALIGNMENT = 0x0CF5;
constexpr GLenum GL_ARRAY_BUFFER = 0x8892;
constexpr GLboolean GL_FALSE = 0;

const char* const kVertexShader =
    "#version 120\n"
    "attribute vec2 aPos;\n"
    "attribute vec2 aUv;\n"
    "varying vec2 vUv;\n"
    "void main() {\n"
    "    vUv = aUv;\n"
    "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
    "}\n";

const char* const kFragmentShader =
    "#version 120\n"
    "uniform sampler2D uTex;\n"
    "varying vec2 vUv;\n"
    "void main() {\n"
    "    gl_FragColor = texture2D(uTex, vUv);\n"
    "}\n";

void* glProc(void* userdata, const char* name) {
    (void)userdata;
    SDL_FunctionPointer fn = SDL_GL_GetProcAddress(name);
    return reinterpret_cast<void*>(fn);
}

}  // namespace

struct RendererSkia::Vertex {
    float x, y, u, v;
};

struct RendererSkia::Gl {
    const unsigned char* (*getString)(GLenum) = nullptr;
    void (*viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void (*clearColor)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
    void (*clear)(GLbitfield) = nullptr;
    void (*enable)(GLenum) = nullptr;
    void (*disable)(GLenum) = nullptr;
    void (*blendFunc)(GLenum, GLenum) = nullptr;
    void (*genTextures)(GLsizei, GLuint*) = nullptr;
    void (*deleteTextures)(GLsizei, const GLuint*) = nullptr;
    void (*bindTexture)(GLenum, GLuint) = nullptr;
    void (*texParameteri)(GLenum, GLenum, GLint) = nullptr;
    void (*texImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum,
                       const void*) = nullptr;
    void (*texSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum,
                          const void*) = nullptr;
    void (*activeTexture)(GLenum) = nullptr;
    void (*pixelStorei)(GLenum, GLint) = nullptr;
    GLuint (*createShader)(GLenum) = nullptr;
    void (*shaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*) = nullptr;
    void (*compileShader)(GLuint) = nullptr;
    void (*getShaderiv)(GLuint, GLenum, GLint*) = nullptr;
    void (*getShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    GLuint (*createProgram)() = nullptr;
    void (*attachShader)(GLuint, GLuint) = nullptr;
    void (*linkProgram)(GLuint) = nullptr;
    void (*getProgramiv)(GLuint, GLenum, GLint*) = nullptr;
    void (*getProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    void (*deleteProgram)(GLuint) = nullptr;
    void (*useProgram)(GLuint) = nullptr;
    GLint (*getUniformLocation)(GLuint, const GLchar*) = nullptr;
    GLint (*getAttribLocation)(GLuint, const GLchar*) = nullptr;
    void (*uniform1i)(GLint, GLint) = nullptr;
    void (*vertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*) = nullptr;
    void (*enableVertexAttribArray)(GLuint) = nullptr;
    void (*disableVertexAttribArray)(GLuint) = nullptr;
    void (*bindBuffer)(GLenum, GLuint) = nullptr;
    void (*drawArrays)(GLenum, GLint, GLsizei) = nullptr;

    void* handle = nullptr;

    template <typename Fn>
    bool load(const char* name, Fn& fn) {
        fn = reinterpret_cast<Fn>(glProc(nullptr, name));
        if (!fn) {
            std::fprintf(stderr, "RendererSkia: missing GL entry point %s\n", name);
            return false;
        }
        return true;
    }

    bool loadAll() {
        return load("glGetString", getString) &&
               load("glViewport", viewport) &&
               load("glClearColor", clearColor) && load("glClear", clear) &&
               load("glEnable", enable) && load("glDisable", disable) &&
               load("glBlendFunc", blendFunc) &&
               load("glGenTextures", genTextures) &&
               load("glDeleteTextures", deleteTextures) &&
               load("glBindTexture", bindTexture) &&
               load("glTexParameteri", texParameteri) &&
               load("glTexImage2D", texImage2D) &&
               load("glTexSubImage2D", texSubImage2D) &&
               load("glActiveTexture", activeTexture) &&
               load("glPixelStorei", pixelStorei) &&
               load("glCreateShader", createShader) &&
               load("glShaderSource", shaderSource) &&
               load("glCompileShader", compileShader) &&
               load("glGetShaderiv", getShaderiv) &&
               load("glGetShaderInfoLog", getShaderInfoLog) &&
               load("glCreateProgram", createProgram) &&
               load("glAttachShader", attachShader) &&
               load("glLinkProgram", linkProgram) &&
               load("glGetProgramiv", getProgramiv) &&
               load("glGetProgramInfoLog", getProgramInfoLog) &&
               load("glDeleteProgram", deleteProgram) &&
               load("glUseProgram", useProgram) &&
               load("glGetUniformLocation", getUniformLocation) &&
               load("glGetAttribLocation", getAttribLocation) &&
               load("glUniform1i", uniform1i) &&
               load("glVertexAttribPointer", vertexAttribPointer) &&
               load("glEnableVertexAttribArray", enableVertexAttribArray) &&
               load("glDisableVertexAttribArray", disableVertexAttribArray) &&
               load("glBindBuffer", bindBuffer) &&
               load("glDrawArrays", drawArrays);
    }
};

RendererSkia::RendererSkia() = default;
RendererSkia::~RendererSkia() { shutdown(); }

bool RendererSkia::init(void* nativeWindow, void* toolkitWindow, int width, int height,
                        float dpi) {
    (void)nativeWindow;
    (void)dpi;
    if (!toolkitWindow) {
        std::fprintf(stderr, "RendererSkia: no SDL_Window* supplied\n");
        return false;
    }
    m_window = static_cast<SDL_Window*>(toolkitWindow);
    m_width = width > 0 ? width : 1;
    m_height = height > 0 ? height : 1;

    // OpenGL 2.1 compatibility profile: enough for libmpv's OpenGL render API
    // and for the fixed-function-style client arrays used by the compositor.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);

    m_glContext = SDL_GL_CreateContext(m_window);
    if (!m_glContext) {
        std::fprintf(stderr, "RendererSkia: SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        return false;
    }
    SDL_GL_MakeCurrent(m_window, m_glContext);
    // IWindow::waitForVBlank() already paces App::run to the display refresh;
    // blocking again inside SDL_GL_SwapWindow causes double-wait judder.
    SDL_GL_SetSwapInterval(0);

    m_gl = std::make_unique<Gl>();
    if (!m_gl->loadAll()) return false;
    if (!createProgram()) return false;

    m_glContextInfo = std::make_unique<GLContext>();
    m_glContextInfo->getProcAddress = &glProc;
    m_glContextInfo->userdata = nullptr;

#if defined(__linux__)
    // Register the bundled Material Icons font in our own fontconfig config so
    // ui::kIconFontFamily resolves on Linux (Windows ships Segoe MDL2 Assets).
    FcConfig* fc = FcInitLoadConfigAndFonts();
    if (fc) {
        const std::wstring exeDir = pal::parentPath(pal::executablePath());
        // Build tree: <bin>/fonts; installed package: /usr/bin -> /usr/share/zuraplayer/fonts.
        const std::wstring candidates[] = {
            pal::joinPath(exeDir, L"fonts/MaterialIcons-Regular.ttf"),
            pal::joinPath(pal::parentPath(exeDir), L"share/zuraplayer/fonts/MaterialIcons-Regular.ttf"),
        };
        std::wstring fontPath;
        for (const std::wstring& candidate : candidates) {
            if (pal::fileExists(candidate)) {
                fontPath = candidate;
                break;
            }
        }
        if (fontPath.empty()) fontPath = candidates[0];
        const std::string fontUtf8 = pal::toUtf8(fontPath);
        if (pal::fileExists(fontPath)) {
            if (!FcConfigAppFontAddFile(fc, reinterpret_cast<const FcChar8*>(fontUtf8.c_str()))) {
                std::fprintf(stderr, "RendererSkia: failed to register icon font %s\n",
                             fontUtf8.c_str());
            }
        } else {
            std::fprintf(stderr, "RendererSkia: icon font not found at %s\n", fontUtf8.c_str());
        }
    }
    // SkFontMgr_New_FontConfig takes ownership of fc.
    m_fontManager = SkFontMgr_New_FontConfig(fc, SkFontScanner_Make_FreeType());
#endif

    if (!recreateTargets(m_width, m_height)) return false;
    m_ok = true;
    return true;
}

bool RendererSkia::createProgram() {
    auto compile = [&](GLenum type, const char* source) -> GLuint {
        const GLuint shader = m_gl->createShader(type);
        if (!shader) return 0;
        m_gl->shaderSource(shader, 1, &source, nullptr);
        m_gl->compileShader(shader);
        GLint ok = 0;
        m_gl->getShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[512] = {};
            m_gl->getShaderInfoLog(shader, sizeof(log), nullptr, log);
            std::fprintf(stderr, "RendererSkia: shader compile failed: %s\n", log);
            return 0;
        }
        return shader;
    };

    const GLuint vs = compile(GL_VERTEX_SHADER, kVertexShader);
    const GLuint fs = compile(GL_FRAGMENT_SHADER, kFragmentShader);
    if (!vs || !fs) return false;

    m_program = m_gl->createProgram();
    if (!m_program) return false;
    m_gl->attachShader(m_program, vs);
    m_gl->attachShader(m_program, fs);
    m_gl->linkProgram(m_program);
    GLint linked = 0;
    m_gl->getProgramiv(m_program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[512] = {};
        m_gl->getProgramInfoLog(m_program, sizeof(log), nullptr, log);
        std::fprintf(stderr, "RendererSkia: program link failed: %s\n", log);
        return false;
    }

    m_aPos = m_gl->getAttribLocation(m_program, "aPos");
    m_aUv = m_gl->getAttribLocation(m_program, "aUv");
    m_uTex = m_gl->getUniformLocation(m_program, "uTex");
    return m_aPos >= 0 && m_aUv >= 0 && m_uTex >= 0;
}

bool RendererSkia::recreateTargets(int width, int height) {
    m_width = width > 0 ? width : 1;
    m_height = height > 0 ? height : 1;

    const SkImageInfo info = SkImageInfo::MakeN32Premul(m_width, m_height);
    m_surface = SkSurfaces::Raster(info);
    if (!m_surface) return false;
    m_painter = createPainterSkia(m_surface.get(), m_fontManager.get());

    m_gl->viewport(0, 0, m_width, m_height);
    m_gl->pixelStorei(GL_UNPACK_ALIGNMENT, 4);

    if (!m_uiTex) m_gl->genTextures(1, &m_uiTex);
    m_gl->bindTexture(GL_TEXTURE_2D, m_uiTex);
    m_gl->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_gl->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    m_gl->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_gl->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_gl->texImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLsizei(m_width), GLsizei(m_height), 0,
                     GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    m_gl->bindTexture(GL_TEXTURE_2D, 0);
    // Fresh target: force the next render to rasterize and upload the UI.
    m_hasUiLayer = false;
    return true;
}

void RendererSkia::resize(int width, int height) {
    if (!m_ok || width <= 0 || height <= 0) return;
    if (width == m_width && height == m_height) return;
    recreateTargets(width, height);
}

void RendererSkia::clearVideo() {
    if (m_ownedVideoTex && m_gl) {
        m_gl->deleteTextures(1, &m_ownedVideoTex);
    }
    m_ownedVideoTex = 0;
    m_videoTex = 0;
    m_videoWidth = 0;
    m_videoHeight = 0;
    m_videoTopRowAtV0 = false;
}

void RendererSkia::uploadVideo(const VideoFrame& video) {
    if (!video.fresh) return;

    if (video.texture) {
        // Zero copy: mpv renders straight into this GL texture on the same
        // context. The texture is owned by MpvPlayer.
        if (m_ownedVideoTex) {
            m_gl->deleteTextures(1, &m_ownedVideoTex);
            m_ownedVideoTex = 0;
        }
        m_videoTex = static_cast<GLuint>(reinterpret_cast<uintptr_t>(video.texture));
        m_videoWidth = video.width;
        m_videoHeight = video.height;
        m_videoTopRowAtV0 = true;  // mpv GL FBO (FLIP_Y=0): top row is at v=0.
        return;
    }

    if (!video.pixels || video.width <= 0 || video.height <= 0) return;

    if (m_videoTex != m_ownedVideoTex || m_videoTex == 0) {
        if (m_ownedVideoTex) m_gl->deleteTextures(1, &m_ownedVideoTex);
        m_ownedVideoTex = 0;
        m_gl->genTextures(1, &m_ownedVideoTex);
        m_videoTex = m_ownedVideoTex;
        m_videoWidth = 0;
        m_videoHeight = 0;
    }

    m_gl->bindTexture(GL_TEXTURE_2D, m_videoTex);
    m_gl->pixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (m_videoWidth != video.width || m_videoHeight != video.height) {
        m_gl->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        m_gl->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        m_gl->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        m_gl->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        m_gl->texImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLsizei(video.width),
                         GLsizei(video.height), 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
        m_videoWidth = video.width;
        m_videoHeight = video.height;
    }
    m_gl->texSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLsizei(video.width),
                        GLsizei(video.height), GL_BGRA, GL_UNSIGNED_BYTE, video.pixels);
    m_gl->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_videoTopRowAtV0 = true;  // CPU BGRA rows are top-down.
}

void RendererSkia::uploadUiLayer() {
    if (!m_surface || !m_uiTex) return;
    SkPixmap pixmap;
    if (!m_surface->peekPixels(&pixmap)) return;

    m_gl->bindTexture(GL_TEXTURE_2D, m_uiTex);
    m_gl->pixelStorei(GL_UNPACK_ALIGNMENT, 4);
    m_gl->texSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLsizei(m_width), GLsizei(m_height),
                        GL_BGRA, GL_UNSIGNED_BYTE, pixmap.addr());
}

void RendererSkia::drawQuad(float x0, float y0, float x1, float y1, bool topRowAtV0) {
    const float left = 2.0f * x0 / float(m_width) - 1.0f;
    const float right = 2.0f * x1 / float(m_width) - 1.0f;
    const float top = 1.0f - 2.0f * y0 / float(m_height);
    const float bottom = 1.0f - 2.0f * y1 / float(m_height);

    Vertex vertices[4];
    if (topRowAtV0) {
        // Texture row 0 (memory order, top of the image) sits at v = 0.
        vertices[0] = {left, top, 0.0f, 0.0f};
        vertices[1] = {right, top, 1.0f, 0.0f};
        vertices[2] = {left, bottom, 0.0f, 1.0f};
        vertices[3] = {right, bottom, 1.0f, 1.0f};
    } else {
        // GL FBO texture: v = 0 is the bottom of the image.
        vertices[0] = {left, bottom, 0.0f, 0.0f};
        vertices[1] = {right, bottom, 1.0f, 0.0f};
        vertices[2] = {left, top, 0.0f, 1.0f};
        vertices[3] = {right, top, 1.0f, 1.0f};
    }

    m_gl->bindBuffer(GL_ARRAY_BUFFER, 0);
    m_gl->enableVertexAttribArray(GLuint(m_aPos));
    m_gl->enableVertexAttribArray(GLuint(m_aUv));
    m_gl->vertexAttribPointer(GLuint(m_aPos), 2, GL_FLOAT, GL_FALSE,
                              GLsizei(sizeof(Vertex)), &vertices[0].x);
    m_gl->vertexAttribPointer(GLuint(m_aUv), 2, GL_FLOAT, GL_FALSE,
                              GLsizei(sizeof(Vertex)), &vertices[0].u);
    m_gl->drawArrays(GL_TRIANGLE_STRIP, 0, 4);
    m_gl->disableVertexAttribArray(GLuint(m_aPos));
    m_gl->disableVertexAttribArray(GLuint(m_aUv));
}

void RendererSkia::drawVideoQuad(const UiState& state, float dpi) {
    if (!m_videoTex || m_videoWidth <= 0 || m_videoHeight <= 0) return;

    // Playlist dock takes DIP width from the right, matching RendererWin32.
    const float pxPerDip = dpi / 96.0f;
    const float dockPx = state.dockWidth * pxPerDip;
    const float viewWidth = float(m_width) - dockPx;
    if (viewWidth <= 0.0f) return;

    const float vw = float(m_videoWidth);
    const float vh = float(m_videoHeight);
    const float fit = std::min(viewWidth / vw, float(m_height) / vh);
    const float dw = vw * fit;
    const float dh = vh * fit;
    const float x0 = (viewWidth - dw) * 0.5f;
    const float y0 = (float(m_height) - dh) * 0.5f;

    drawQuad(x0, y0, x0 + dw, y0 + dh, m_videoTopRowAtV0);
}

void RendererSkia::drawUiQuad() {
    drawQuad(0.0f, 0.0f, float(m_width), float(m_height), true);
}

void RendererSkia::render(const UiState& state, const VideoFrame& video, float dpi, Ui& ui) {
    if (!m_ok || !m_surface || !m_painter || m_width <= 0 || m_height <= 0) return;

    SDL_GL_MakeCurrent(m_window, m_glContext);

    // PainterSkia draws in DIP, so scale the raster canvas to physical pixels.
    const float pxPerDip = dpi > 0.0f ? dpi / 96.0f : 1.0f;
    const float widthDip = float(m_width) / pxPerDip;
    const float heightDip = float(m_height) / pxPerDip;
    const Rect bounds{0.0f, 0.0f, widthDip, heightDip};

    uploadVideo(video);
    const bool hasVideo = m_videoTex != 0 && m_videoWidth > 0 && m_videoHeight > 0;

    // Rasterizing the Skia UI and uploading the whole UI texture costs ~4 ms
    // per frame. Redo it only when the rendered result can change: the video
    // layer appearing/disappearing (backdrop vs video), DPI or the visual
    // state. `time` drives only the no-video backdrop;
    // `position` only the control bar, so hidden controls let playback frames
    // reuse the cached UI layer.
    const bool uiChanged = !m_hasUiLayer || hasVideo != m_lastHasVideo ||
                           dpi != m_lastUiDpi ||
                           !state.equalsForRedraw(m_lastUiState, !hasVideo);
    if (uiChanged) {
        SkCanvas* canvas = m_surface->getCanvas();
        canvas->clear(SK_ColorTRANSPARENT);
        canvas->save();
        canvas->scale(pxPerDip, pxPerDip);
        if (!hasVideo) {
            ui.drawBackdrop(*m_painter, state, bounds);
        }
        ui.draw(*m_painter, state, bounds);
        canvas->restore();

        uploadUiLayer();
        m_lastUiState = state;
        m_hasUiLayer = true;
        m_lastHasVideo = hasVideo;
        m_lastUiDpi = dpi;
    }

    m_gl->viewport(0, 0, m_width, m_height);
    m_gl->clearColor(0.0f, 0.0f, 0.0f, 1.0f);
    m_gl->clear(GL_COLOR_BUFFER_BIT);

    m_gl->useProgram(m_program);
    m_gl->uniform1i(m_uTex, 0);
    m_gl->activeTexture(GL_TEXTURE0);

    // Video is opaque and sits underneath; UI is premultiplied and blended on
    // top, like the Windows UI swapchain.
    if (hasVideo) {
        m_gl->disable(GL_BLEND);
        m_gl->bindTexture(GL_TEXTURE_2D, m_videoTex);
        drawVideoQuad(state, dpi);
    }
    m_gl->enable(GL_BLEND);
    m_gl->blendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    m_gl->bindTexture(GL_TEXTURE_2D, m_uiTex);
    drawUiQuad();

    m_gl->bindTexture(GL_TEXTURE_2D, 0);
    m_gl->useProgram(0);

    SDL_GL_SwapWindow(m_window);
}

void* RendererSkia::videoDevice() const { return m_glContextInfo.get(); }

void RendererSkia::shutdown() {
    m_ok = false;
    m_hasUiLayer = false;
    m_painter.reset();
    m_surface.reset();
    m_fontManager.reset();
    m_glContextInfo.reset();

    if (m_gl) {
        if (m_ownedVideoTex) m_gl->deleteTextures(1, &m_ownedVideoTex);
        if (m_uiTex) m_gl->deleteTextures(1, &m_uiTex);
        if (m_program && m_gl->deleteProgram) m_gl->deleteProgram(m_program);
        m_ownedVideoTex = 0;
        m_uiTex = 0;
        m_videoTex = 0;
        m_videoWidth = 0;
        m_videoHeight = 0;
        m_program = 0;
    }
    if (m_glContext) {
        SDL_GL_DestroyContext(m_glContext);
        m_glContext = nullptr;
    }
    m_window = nullptr;
    m_gl.reset();
}

std::unique_ptr<Renderer> createRenderer() { return std::make_unique<RendererSkia>(); }

}  // namespace gfx
