#pragma once

#include <memory>
#include <string>

// Platform-neutral 2D drawing surface.
//
// The whole UI is self-drawn: Ui.cpp computes layout in DIPs and issues a small,
// fixed set of primitives. This interface is deliberately that small set — it is
// exactly what Ui.cpp needs today, so the ~1700 lines of layout and hit-testing
// code do not have to know which graphics API is underneath.
//
// Backends:
//   gfx/PainterD2D.cpp    Direct2D + DirectWrite (Windows, current)
//   gfx/PainterSkia.cpp   Skia + SkParagraph    (Linux, M3)
namespace gfx {

// Alpha-premultiplied RGBA, components in 0..1.
struct Color {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;

    // 0xRRGGBB plus separate opacity, the form the theme layer works in.
    static Color rgb(unsigned hex, float alpha = 1.0f);
};

struct Point {
    float x = 0.0f;
    float y = 0.0f;
};

struct Rect {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    [[nodiscard]] float width() const { return right - left; }
    [[nodiscard]] float height() const { return bottom - top; }
    [[nodiscard]] bool contains(float px, float py) const {
        return px >= left && px < right && py >= top && py < bottom;
    }
    // Shrinks by `inset` on every side (negative values grow).
    [[nodiscard]] Rect inset(float amount) const {
        return Rect{left + amount, top + amount, right - amount, bottom - amount};
    }
};

struct RoundedRect {
    Rect rect{};
    float radiusX = 0.0f;
    float radiusY = 0.0f;
};

struct Ellipse {
    Point center{};
    float radiusX = 0.0f;
    float radiusY = 0.0f;
};

enum class FontWeight {
    Normal = 400,
    Medium = 500,
    SemiBold = 600,
    Bold = 700,
};

enum class TextAlign {
    Left,
    Center,
    Right,
};

struct GradientStop {
    float position = 0.0f;
    Color color{};
};

// A resolved paint. Solid brushes can be recoloured in place, which is how the
// UI animates hover states without allocating per frame.
class Brush {
public:
    virtual ~Brush() = default;
    virtual void setColor(Color color) = 0;
};

// Opaque stop list shared by the gradient brushes.
class GradientStops {
public:
    virtual ~GradientStops() = default;
};

// Font family + size + alignment. Text is drawn vertically centred inside the
// box it is given, which is what every widget in the UI expects.
class TextFormat {
public:
    virtual ~TextFormat() = default;
    virtual void setAlignment(TextAlign align) = 0;
    // Width of `text` in DIPs with this format.
    [[nodiscard]] virtual float measureWidth(const std::wstring& text) const = 0;
};

class Painter {
public:
    virtual ~Painter() = default;

    // ------------------------------------------------------------- paint ----
    [[nodiscard]] virtual std::unique_ptr<Brush> createSolidBrush(Color color) = 0;
    [[nodiscard]] virtual std::unique_ptr<GradientStops> createGradientStops(
        const GradientStop* stops, int count) = 0;
    [[nodiscard]] virtual std::unique_ptr<Brush> createLinearGradientBrush(
        const GradientStops& stops, Point from, Point to) = 0;
    // `offset` is the gradient origin relative to `center` (D2D semantics).
    [[nodiscard]] virtual std::unique_ptr<Brush> createRadialGradientBrush(
        const GradientStops& stops, Point center, Point offset,
        float radiusX, float radiusY) = 0;

    // -------------------------------------------------------------- text ----
    [[nodiscard]] virtual std::unique_ptr<TextFormat> createTextFormat(
        const wchar_t* family, FontWeight weight, float size) = 0;

    // --------------------------------------------------------- primitives ----
    virtual void fillRectangle(const Rect& rect, const Brush& brush) = 0;
    virtual void fillRoundedRectangle(const RoundedRect& rect, const Brush& brush) = 0;
    virtual void drawRoundedRectangle(const RoundedRect& rect, const Brush& brush,
                                      float strokeWidth) = 0;
    virtual void fillEllipse(const Ellipse& ellipse, const Brush& brush) = 0;
    virtual void drawEllipse(const Ellipse& ellipse, const Brush& brush,
                             float strokeWidth) = 0;
    // Draws one line, no wrapping, clipped to `box` when clipping is requested.
    virtual void drawText(const std::wstring& text, const TextFormat& format,
                          const Rect& box, const Brush& brush, bool clip) = 0;

    // -------------------------------------------------------------- clip ----
    virtual void pushClip(const Rect& rect) = 0;
    virtual void popClip() = 0;
};

}  // namespace gfx