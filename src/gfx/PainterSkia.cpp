// Skia backend for gfx::Painter.
//
// One Skia call per Painter call, mirroring PainterD2D.cpp so the same Ui.cpp
// produces the same picture on Linux as Direct2D does on Windows:
//   * solid / linear / two-point-conical (radial) shaders for the brushes,
//   * rounded rects, ellipses, axial clips,
//   * single-line text, vertically centred in the box, aligned per TextFormat,
//     measured through SkFont (what DWrite's layout metrics gave us).
//
// Skia's gradient API changed under us: <= m13x shipped
// include/effects/SkGradientShader.h (SkGradientShader::MakeLinear), newer
// revisions ship include/effects/SkGradient.h (SkShaders::LinearGradient). Both
// are supported so the file builds against whatever vcpkg resolves to.

#include "gfx/PainterSkia.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkFontStyle.h"
#include "include/core/SkFontTypes.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"

#if __has_include("include/effects/SkGradient.h")
#include "include/effects/SkGradient.h"
#define ZURA_SKIA_NEW_GRADIENT 1
#elif __has_include("include/effects/SkGradientShader.h")
#include "include/effects/SkGradientShader.h"
#else
#error "Skia 缺少渐变头文件（SkGradient.h / SkGradientShader.h）"
#endif

#include <algorithm>
#include <string>
#include <vector>

namespace {

// ------------------------------------------------------------------ text ----
// std::wstring is UTF-16 on Windows, UTF-32 on Linux; handle both so this file
// also compiles on Windows (used as a syntax/API check).
std::string toUtf8(const std::wstring& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned int cp = static_cast<unsigned int>(text[i]);
        if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp <= 0xDBFF && i + 1 < text.size()) {
            const unsigned int low = static_cast<unsigned int>(text[i + 1]);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                ++i;
            }
        }
        if (cp < 0x80) {
            out.push_back(char(cp));
        } else if (cp < 0x800) {
            out.push_back(char(0xC0 | (cp >> 6)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(char(0xE0 | (cp >> 12)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(char(0xF0 | (cp >> 18)));
            out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

SkColor4f toSkia(gfx::Color color) { return SkColor4f{color.r, color.g, color.b, color.a}; }

SkRect toSkia(const gfx::Rect& rect) {
    return SkRect::MakeLTRB(rect.left, rect.top, rect.right, rect.bottom);
}

SkRRect toSkia(const gfx::RoundedRect& rect) {
    const float rx = std::min(rect.radiusX, rect.rect.width() * 0.5f);
    const float ry = std::min(rect.radiusY, rect.rect.height() * 0.5f);
    if (rx <= 0.0f || ry <= 0.0f) return SkRRect::MakeRect(toSkia(rect.rect));
    return SkRRect::MakeRectXY(toSkia(rect.rect), rx, ry);
}

SkFontStyle toSkia(gfx::FontWeight weight) {
    const int numeric = static_cast<int>(weight);
    return SkFontStyle(numeric, SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant);
}

// -------------------------------------------------------------- gradients --
sk_sp<SkShader> makeLinearShader(const SkPoint points[2], const std::vector<SkColor4f>& colors,
                                 const std::vector<float>& positions) {
#ifdef ZURA_SKIA_NEW_GRADIENT
    const SkGradient::Colors stops(SkSpan<const SkColor4f>(colors.data(), colors.size()),
                                   SkSpan<const float>(positions.data(), positions.size()),
                                   SkTileMode::kClamp);
    const SkGradient gradient(stops, SkGradient::Interpolation{});
    return SkShaders::LinearGradient(points, gradient);
#else
    return SkGradientShader::MakeLinear(points, colors.data(), positions.data(), int(colors.size()),
                                        SkTileMode::kClamp);
#endif
}

// Maps the Direct2D concept of a radial brush (centre + origin offset + two
// radii) onto a two-point conical gradient: in the shader's own space the
// ellipse becomes the unit circle.
sk_sp<SkShader> makeRadialShader(const std::vector<SkColor4f>& colors,
                                 const std::vector<float>& positions, gfx::Point center,
                                 gfx::Point offset, float radiusX, float radiusY) {
    const float rx = radiusX > 0.0f ? radiusX : 1.0f;
    const float ry = radiusY > 0.0f ? radiusY : 1.0f;

    const SkPoint start = SkPoint::Make(offset.x / rx, offset.y / ry);
    const SkPoint end = SkPoint::Make(0.0f, 0.0f);

#ifdef ZURA_SKIA_NEW_GRADIENT
    const SkGradient::Colors stops(SkSpan<const SkColor4f>(colors.data(), colors.size()),
                                   SkSpan<const float>(positions.data(), positions.size()),
                                   SkTileMode::kClamp);
    const SkGradient gradient(stops, SkGradient::Interpolation{});
    sk_sp<SkShader> shader =
        SkShaders::TwoPointConicalGradient(start, 0.0f, end, 1.0f, gradient);
#else
    sk_sp<SkShader> shader = SkGradientShader::MakeTwoPointConical(
        start, 0.0f, end, 1.0f, colors.data(), positions.data(), int(colors.size()),
        SkTileMode::kClamp, 0, nullptr);
#endif
    if (!shader) return nullptr;

    // SkShader::makeWithLocalMatrix expects the shader's local-to-canvas
    // transform: map the unit gradient circle onto the ellipse at `center`.
    SkMatrix local;
    local.setScale(rx, ry);
    local.postTranslate(center.x, center.y);
    return shader->makeWithLocalMatrix(local);
}

// ----------------------------------------------------------------- brushes --
class SkiaSolidBrush final : public gfx::Brush {
public:
    explicit SkiaSolidBrush(SkColor4f color) : m_color(color) {}

    void setColor(gfx::Color color) override { m_color = toSkia(color); }

    [[nodiscard]] const SkColor4f& color() const { return m_color; }

private:
    SkColor4f m_color;
};

class SkiaGradientBrush final : public gfx::Brush {
public:
    explicit SkiaGradientBrush(sk_sp<SkShader> shader) : m_shader(std::move(shader)) {}

    // Gradient colours live in the shader; nothing to animate in place.
    void setColor(gfx::Color) override {}

    [[nodiscard]] const sk_sp<SkShader>& shader() const { return m_shader; }

private:
    sk_sp<SkShader> m_shader;
};

class SkiaGradientStops final : public gfx::GradientStops {
public:
    SkiaGradientStops(std::vector<SkColor4f> colors, std::vector<float> positions)
        : m_colors(std::move(colors)), m_positions(std::move(positions)) {}

    [[nodiscard]] const std::vector<SkColor4f>& colors() const { return m_colors; }
    [[nodiscard]] const std::vector<float>& positions() const { return m_positions; }

private:
    std::vector<SkColor4f> m_colors;
    std::vector<float> m_positions;
};

class SkiaTextFormat final : public gfx::TextFormat {
public:
    SkiaTextFormat(SkFont font, gfx::TextAlign align) : m_font(std::move(font)), m_align(align) {}

    void setAlignment(gfx::TextAlign align) override { m_align = align; }

    [[nodiscard]] float measureWidth(const std::wstring& text) const override {
        if (text.empty()) return 0.0f;
        const std::string utf8 = toUtf8(text);
        return m_font.measureText(utf8.data(), utf8.size(), SkTextEncoding::kUTF8);
    }

    [[nodiscard]] const SkFont& font() const { return m_font; }
    [[nodiscard]] gfx::TextAlign align() const { return m_align; }

private:
    SkFont m_font;
    gfx::TextAlign m_align;
};

}  // namespace

namespace gfx {

Color Color::rgb(unsigned hex, float alpha) {
    return Color{float((hex >> 16) & 0xFF) / 255.0f,
                 float((hex >> 8) & 0xFF) / 255.0f,
                 float(hex & 0xFF) / 255.0f,
                 alpha};
}

class PainterSkia final : public Painter {
public:
    PainterSkia(SkSurface* surface, SkFontMgr* fontManager)
        : m_fontManager(fontManager),
          m_surface(surface),
          m_canvas(surface ? surface->getCanvas() : nullptr) {}

    [[nodiscard]] std::unique_ptr<Brush> createSolidBrush(Color color) override {
        return std::make_unique<SkiaSolidBrush>(toSkia(color));
    }

    [[nodiscard]] std::unique_ptr<GradientStops> createGradientStops(
        const GradientStop* stops, int count) override {
        if (!stops || count <= 0) return nullptr;
        std::vector<SkColor4f> colors;
        std::vector<float> positions;
        colors.reserve(size_t(count));
        positions.reserve(size_t(count));
        for (int i = 0; i < count; ++i) {
            colors.push_back(toSkia(stops[i].color));
            positions.push_back(std::clamp(stops[i].position, 0.0f, 1.0f));
        }
        return std::make_unique<SkiaGradientStops>(std::move(colors), std::move(positions));
    }

    [[nodiscard]] std::unique_ptr<Brush> createLinearGradientBrush(const GradientStops& stops,
                                                                  Point from, Point to) override {
        const auto* source = dynamic_cast<const SkiaGradientStops*>(&stops);
        if (!source) return nullptr;
        const SkPoint points[2] = {SkPoint::Make(from.x, from.y), SkPoint::Make(to.x, to.y)};
        sk_sp<SkShader> shader =
            makeLinearShader(points, source->colors(), source->positions());
        if (!shader) return nullptr;
        return std::make_unique<SkiaGradientBrush>(std::move(shader));
    }

    [[nodiscard]] std::unique_ptr<Brush> createRadialGradientBrush(const GradientStops& stops,
                                                                   Point center, Point offset,
                                                                   float radiusX,
                                                                   float radiusY) override {
        const auto* source = dynamic_cast<const SkiaGradientStops*>(&stops);
        if (!source) return nullptr;
        sk_sp<SkShader> shader = makeRadialShader(source->colors(), source->positions(), center,
                                                  offset, radiusX, radiusY);
        if (!shader) return nullptr;
        return std::make_unique<SkiaGradientBrush>(std::move(shader));
    }

    [[nodiscard]] std::unique_ptr<TextFormat> createTextFormat(const wchar_t* family,
                                                               FontWeight weight,
                                                               float size) override {
        if (!m_fontManager) return nullptr;

        // matchFamilyStyle falls back to the default family when the requested
        // one is missing, which is what we want for the CJK UI fonts.
        const SkFontStyle style = toSkia(weight);
        sk_sp<SkTypeface> typeface;
        if (family && *family) {
            typeface = m_fontManager->matchFamilyStyle(toUtf8(family).c_str(), style);
        }
        if (!typeface) typeface = m_fontManager->matchFamilyStyle(nullptr, style);
        if (!typeface) return nullptr;

        SkFont font(std::move(typeface));
        font.setSize(size);
        font.setSubpixel(true);
        font.setEdging(SkFont::Edging::kAntiAlias);
        return std::make_unique<SkiaTextFormat>(std::move(font), TextAlign::Left);
    }

    void fillRectangle(const Rect& rect, const Brush& brush) override {
        SkPaint paint;
        if (!resolvePaint(brush, paint)) return;
        paint.setStyle(SkPaint::kFill_Style);
        m_canvas->drawRect(toSkia(rect), paint);
    }

    void fillRoundedRectangle(const RoundedRect& rect, const Brush& brush) override {
        SkPaint paint;
        if (!resolvePaint(brush, paint)) return;
        paint.setStyle(SkPaint::kFill_Style);
        m_canvas->drawRRect(toSkia(rect), paint);
    }

    void drawRoundedRectangle(const RoundedRect& rect, const Brush& brush,
                              float strokeWidth) override {
        SkPaint paint;
        if (!resolvePaint(brush, paint)) return;
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(strokeWidth);
        m_canvas->drawRRect(toSkia(rect), paint);
    }

    void fillEllipse(const Ellipse& ellipse, const Brush& brush) override {
        SkPaint paint;
        if (!resolvePaint(brush, paint)) return;
        paint.setStyle(SkPaint::kFill_Style);
        m_canvas->drawOval(ovalOf(ellipse), paint);
    }

    void drawEllipse(const Ellipse& ellipse, const Brush& brush, float strokeWidth) override {
        SkPaint paint;
        if (!resolvePaint(brush, paint)) return;
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(strokeWidth);
        m_canvas->drawOval(ovalOf(ellipse), paint);
    }

    void drawText(const std::wstring& text, const TextFormat& format, const Rect& box,
                  const Brush& brush, bool clip) override {
        const auto* skiaFormat = dynamic_cast<const SkiaTextFormat*>(&format);
        SkPaint paint;
        if (!skiaFormat || text.empty() || !resolvePaint(brush, paint)) return;

        const SkFont& font = skiaFormat->font();
        const std::string utf8 = toUtf8(text);
        const float width = font.measureText(utf8.data(), utf8.size(), SkTextEncoding::kUTF8);
        float x = box.left;
        switch (skiaFormat->align()) {
            case TextAlign::Center: x = box.left + (box.width() - width) * 0.5f; break;
            case TextAlign::Right: x = box.right - width; break;
            case TextAlign::Left: break;
        }

        // Vertically centred inside the box, like DWrite's paragraph alignment.
        SkFontMetrics metrics{};
        font.getMetrics(&metrics);
        const float centre = (box.top + box.bottom) * 0.5f;
        const float baseline = centre - (metrics.fAscent + metrics.fDescent) * 0.5f;

        if (clip) {
            m_canvas->save();
            m_canvas->clipRect(toSkia(box), false);
        }
        m_canvas->drawString(utf8.c_str(), x, baseline, font, paint);
        if (clip) m_canvas->restore();
    }

    void pushClip(const Rect& rect) override {
        m_clipDepth += 1;
        m_canvas->save();
        m_canvas->clipRect(toSkia(rect), false);
    }

    void popClip() override {
        if (m_clipDepth == 0) return;
        m_clipDepth -= 1;
        m_canvas->restore();
    }

private:
    static SkRect ovalOf(const Ellipse& ellipse) {
        return SkRect::MakeLTRB(ellipse.center.x - ellipse.radiusX,
                                ellipse.center.y - ellipse.radiusY,
                                ellipse.center.x + ellipse.radiusX,
                                ellipse.center.y + ellipse.radiusY);
    }

    static bool resolvePaint(const Brush& brush, SkPaint& paint) {
        if (const auto* solid = dynamic_cast<const SkiaSolidBrush*>(&brush)) {
            paint.setColor4f(solid->color());
            paint.setAntiAlias(true);
            return true;
        }
        if (const auto* gradient = dynamic_cast<const SkiaGradientBrush*>(&brush)) {
            paint.setShader(gradient->shader());
            paint.setAntiAlias(true);
            return true;
        }
        return false;
    }

    SkFontMgr* m_fontManager = nullptr;
    SkSurface* m_surface = nullptr;
    SkCanvas* m_canvas = nullptr;
    int m_clipDepth = 0;
};

std::unique_ptr<Painter> createPainterSkia(SkSurface* surface, SkFontMgr* fontManager) {
    if (!surface) return nullptr;
    return std::make_unique<PainterSkia>(surface, fontManager);
}

}  // namespace gfx