#pragma once

#include <memory>

#include <SDL3/SDL.h>

#include "gfx/GLContext.h"
#include "gfx/Renderer.h"
#include "include/core/SkRefCnt.h"
#include "ui/Ui.h"

class SkSurface;
struct SkFontMgr;

namespace gfx {

// Linux renderer: one SDL3 OpenGL context composites both layers.
//
//   * video  - libmpv renders into a GL texture/FBO (MpvPlayer's OpenGL
//              backend); the renderer draws it into the window as a letterboxed
//              quad, exactly where Windows puts the D2D video layer.
//   * UI     - Ui::draw paints through PainterSkia into an offscreen raster
//              SkSurface; the pixels are uploaded to a second GL texture and
//              alpha-blended on top.
//
// The window is expected to have been created with SDL_WINDOW_OPENGL and its
// SDL_Window* passed as `toolkitWindow` in init(). HDR output is not available
// on this backend (hdrAvailable() == false).
class RendererSkia final : public Renderer {
public:
    RendererSkia();
    ~RendererSkia() override;

    bool init(void* nativeWindow, void* toolkitWindow, int width, int height,
              float dpi) override;
    void resize(int width, int height) override;
    void render(const UiState& state, const VideoFrame& video, float dpi, Ui& ui) override;
    void shutdown() override;

    [[nodiscard]] bool ok() const override { return m_ok; }
    [[nodiscard]] bool hdrAvailable() const override { return false; }
    [[nodiscard]] bool hdrEnabled() const override { return false; }
    bool setHdrEnabled(bool enabled) override { (void)enabled; return false; }
    void clearVideo() override;

    [[nodiscard]] Painter* painter() override { return m_painter.get(); }
    // gfx::GLContext* whose getProcAddress resolves through SDL_GL_GetProcAddress.
    [[nodiscard]] void* videoDevice() const override;

private:
    struct Gl;
    struct Vertex;

    bool createProgram();
    bool recreateTargets(int width, int height);

    void uploadUiLayer();
    void uploadVideo(const VideoFrame& video);
    void drawVideoQuad(const UiState& state, float dpi);
    void drawUiQuad();
    void drawQuad(float x0, float y0, float x1, float y1, bool topRowAtV0);

    SDL_Window* m_window = nullptr;
    SDL_GLContext m_glContext = nullptr;
    std::unique_ptr<Gl> m_gl;

    unsigned int m_program = 0;
    int m_aPos = -1;
    int m_aUv = -1;
    int m_uTex = -1;

    unsigned int m_uiTex = 0;
    unsigned int m_ownedVideoTex = 0;
    unsigned int m_videoTex = 0;
    int m_videoWidth = 0;
    int m_videoHeight = 0;
    bool m_videoTopRowAtV0 = false;

    sk_sp<SkFontMgr> m_fontManager;
    sk_sp<SkSurface> m_surface;
    std::unique_ptr<Painter> m_painter;
    std::unique_ptr<GLContext> m_glContextInfo;

    int m_width = 0;
    int m_height = 0;
    bool m_ok = false;

    // Cached UI layer. Skia rasterization and the full-window texture upload
    // are skipped while UiState, video presence, DPI and target size are
    // unchanged.
    UiState m_lastUiState;
    bool m_hasUiLayer = false;
    bool m_lastHasVideo = false;
    float m_lastUiDpi = 0.0f;
};

}  // namespace gfx
