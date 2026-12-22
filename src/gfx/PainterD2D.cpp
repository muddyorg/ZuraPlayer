// Direct2D / DirectWrite backend for gfx::Painter.
//
// This is a thin adapter: every call maps to exactly one Direct2D call, so the
// Windows rendering result stays byte-for-byte what the previous direct-D2D
// code produced. Ui.cpp talks to gfx::Painter and never sees these types.

#include "gfx/PainterD2D.h"

#include <windows.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

D2D1_COLOR_F toD2D(gfx::Color color) {
    return D2D1::ColorF(color.r, color.g, color.b, color.a);
}

D2D1_RECT_F toD2D(const gfx::Rect& rect) {
    return D2D1::RectF(rect.left, rect.top, rect.right, rect.bottom);
}

D2D1_ROUNDED_RECT toD2D(const gfx::RoundedRect& rect) {
    return D2D1::RoundedRect(toD2D(rect.rect), rect.radiusX, rect.radiusY);
}

D2D1_ELLIPSE toD2D(const gfx::Ellipse& ellipse) {
    return D2D1::Ellipse(D2D1::Point2F(ellipse.center.x, ellipse.center.y),
                         ellipse.radiusX, ellipse.radiusY);
}

DWRITE_FONT_WEIGHT toDWrite(gfx::FontWeight weight) {
    switch (weight) {
        case gfx::FontWeight::Medium: return DWRITE_FONT_WEIGHT_MEDIUM;
        case gfx::FontWeight::SemiBold: return DWRITE_FONT_WEIGHT_SEMI_BOLD;
        case gfx::FontWeight::Bold: return DWRITE_FONT_WEIGHT_BOLD;
        case gfx::FontWeight::Normal: break;
    }
    return DWRITE_FONT_WEIGHT_NORMAL;
}

DWRITE_TEXT_ALIGNMENT toDWrite(gfx::TextAlign align) {
    switch (align) {
        case gfx::TextAlign::Center: return DWRITE_TEXT_ALIGNMENT_CENTER;
        case gfx::TextAlign::Right: return DWRITE_TEXT_ALIGNMENT_TRAILING;
        case gfx::TextAlign::Left: break;
    }
    return DWRITE_TEXT_ALIGNMENT_LEADING;
}

class D2DSolidBrush final : public gfx::Brush {
public:
    explicit D2DSolidBrush(ComPtr<ID2D1SolidColorBrush> brush) : m_brush(std::move(brush)) {}

    void setColor(gfx::Color color) override { m_brush->SetColor(toD2D(color)); }

    [[nodiscard]] ID2D1SolidColorBrush* get() const { return m_brush.Get(); }

private:
    ComPtr<ID2D1SolidColorBrush> m_brush;
};

class D2DGradientBrush final : public gfx::Brush {
public:
    explicit D2DGradientBrush(ComPtr<ID2D1Brush> brush) : m_brush(std::move(brush)) {}

    // Gradient colours come from the stop collection; nothing to animate here.
    void setColor(gfx::Color) override {}

    [[nodiscard]] ID2D1Brush* get() const { return m_brush.Get(); }

private:
    ComPtr<ID2D1Brush> m_brush;
};

class D2DGradientStops final : public gfx::GradientStops {
public:
    explicit D2DGradientStops(ComPtr<ID2D1GradientStopCollection> stops)
        : m_stops(std::move(stops)) {}

    [[nodiscard]] ID2D1GradientStopCollection* get() const { return m_stops.Get(); }

private:
    ComPtr<ID2D1GradientStopCollection> m_stops;
};

class D2DTextFormat final : public gfx::TextFormat {
public:
    D2DTextFormat(ComPtr<IDWriteFactory> factory, ComPtr<IDWriteTextFormat> format)
        : m_factory(std::move(factory)), m_format(std::move(format)) {}

    void setAlignment(gfx::TextAlign align) override {
        m_format->SetTextAlignment(toDWrite(align));
    }

    [[nodiscard]] float measureWidth(const std::wstring& text) const override {
        if (!m_factory || !m_format || text.empty()) return 0.0f;
        ComPtr<IDWriteTextLayout> layout;
        if (FAILED(m_factory->CreateTextLayout(text.c_str(), UINT32(text.size()),
                                               m_format.Get(), 4096.0f, 4096.0f, &layout))) {
            return 0.0f;
        }
        DWRITE_TEXT_METRICS metrics{};
        if (FAILED(layout->GetMetrics(&metrics))) return 0.0f;
        return metrics.widthIncludingTrailingWhitespace;
    }

    [[nodiscard]] IDWriteTextFormat* get() const { return m_format.Get(); }

private:
    ComPtr<IDWriteFactory> m_factory;
    ComPtr<IDWriteTextFormat> m_format;
};

}  // namespace

namespace gfx {

Color Color::rgb(unsigned hex, float alpha) {
    return Color{float((hex >> 16) & 0xFF) / 255.0f,
                 float((hex >> 8) & 0xFF) / 255.0f,
                 float(hex & 0xFF) / 255.0f,
                 alpha};
}

class PainterD2D final : public Painter {
public:
    PainterD2D(ID2D1DeviceContext* context, IDWriteFactory* dwrite)
        : m_context(context), m_dwrite(dwrite) {}

    [[nodiscard]] std::unique_ptr<Brush> createSolidBrush(Color color) override {
        ComPtr<ID2D1SolidColorBrush> brush;
        if (FAILED(m_context->CreateSolidColorBrush(toD2D(color), &brush))) return nullptr;
        return std::make_unique<D2DSolidBrush>(brush);
    }

    [[nodiscard]] std::unique_ptr<GradientStops> createGradientStops(
        const GradientStop* stops, int count) override {
        if (!stops || count <= 0) return nullptr;
        std::vector<D2D1_GRADIENT_STOP> converted;
        converted.reserve(size_t(count));
        for (int i = 0; i < count; ++i) {
            converted.push_back(D2D1_GRADIENT_STOP{stops[i].position, toD2D(stops[i].color)});
        }
        ComPtr<ID2D1GradientStopCollection> collection;
        if (FAILED(m_context->CreateGradientStopCollection(
                converted.data(), UINT32(converted.size()), &collection))) {
            return nullptr;
        }
        return std::make_unique<D2DGradientStops>(collection);
    }

    [[nodiscard]] std::unique_ptr<Brush> createLinearGradientBrush(
        const GradientStops& stops, Point from, Point to) override {
        const auto* source = dynamic_cast<const D2DGradientStops*>(&stops);
        if (!source) return nullptr;
        ComPtr<ID2D1LinearGradientBrush> brush;
        if (FAILED(m_context->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(from.x, from.y),
                                                    D2D1::Point2F(to.x, to.y)),
                source->get(), &brush))) {
            return nullptr;
        }
        return std::make_unique<D2DGradientBrush>(brush);
    }

    [[nodiscard]] std::unique_ptr<Brush> createRadialGradientBrush(
        const GradientStops& stops, Point center, Point offset,
        float radiusX, float radiusY) override {
        const auto* source = dynamic_cast<const D2DGradientStops*>(&stops);
        if (!source) return nullptr;
        ComPtr<ID2D1RadialGradientBrush> brush;
        if (FAILED(m_context->CreateRadialGradientBrush(
                D2D1::RadialGradientBrushProperties(D2D1::Point2F(center.x, center.y),
                                                    D2D1::Point2F(offset.x, offset.y),
                                                    radiusX, radiusY),
                source->get(), &brush))) {
            return nullptr;
        }
        return std::make_unique<D2DGradientBrush>(brush);
    }

    [[nodiscard]] std::unique_ptr<TextFormat> createTextFormat(
        const wchar_t* family, FontWeight weight, float size) override {
        if (!m_dwrite) return nullptr;
        ComPtr<IDWriteTextFormat> format;
        if (FAILED(m_dwrite->CreateTextFormat(family, nullptr, toDWrite(weight),
                                              DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN",
                                              &format))) {
            return nullptr;
        }
        // Every string in the UI is a single centred line.
        format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        return std::make_unique<D2DTextFormat>(m_dwrite, format);
    }

    void fillRectangle(const Rect& rect, const Brush& brush) override {
        ID2D1Brush* paint = paintOf(brush);
        if (!paint) return;
        m_context->FillRectangle(toD2D(rect), paint);
    }

    void fillRoundedRectangle(const RoundedRect& rect, const Brush& brush) override {
        ID2D1Brush* paint = paintOf(brush);
        if (!paint) return;
        m_context->FillRoundedRectangle(toD2D(rect), paint);
    }

    void drawRoundedRectangle(const RoundedRect& rect, const Brush& brush,
                              float strokeWidth) override {
        ID2D1Brush* paint = paintOf(brush);
        if (!paint) return;
        m_context->DrawRoundedRectangle(toD2D(rect), paint, strokeWidth);
    }

    void fillEllipse(const Ellipse& ellipse, const Brush& brush) override {
        ID2D1Brush* paint = paintOf(brush);
        if (!paint) return;
        m_context->FillEllipse(toD2D(ellipse), paint);
    }

    void drawEllipse(const Ellipse& ellipse, const Brush& brush, float strokeWidth) override {
        ID2D1Brush* paint = paintOf(brush);
        if (!paint) return;
        m_context->DrawEllipse(toD2D(ellipse), paint, strokeWidth);
    }

    void drawText(const std::wstring& text, const TextFormat& format, const Rect& box,
                  const Brush& brush, bool clip) override {
        const auto* d2dFormat = dynamic_cast<const D2DTextFormat*>(&format);
        ID2D1Brush* paint = paintOf(brush);
        if (!d2dFormat || !paint || text.empty()) return;
        m_context->DrawTextW(text.c_str(), UINT32(text.size()), d2dFormat->get(), toD2D(box),
                             paint,
                             clip ? D2D1_DRAW_TEXT_OPTIONS_CLIP : D2D1_DRAW_TEXT_OPTIONS_NONE,
                             DWRITE_MEASURING_MODE_NATURAL);
    }

    void pushClip(const Rect& rect) override {
        m_context->PushAxisAlignedClip(toD2D(rect), D2D1_ANTIALIAS_MODE_ALIASED);
    }

    void popClip() override { m_context->PopAxisAlignedClip(); }

private:
    static ID2D1Brush* paintOf(const Brush& brush) {
        if (const auto* solid = dynamic_cast<const D2DSolidBrush*>(&brush)) return solid->get();
        if (const auto* gradient = dynamic_cast<const D2DGradientBrush*>(&brush)) {
            return gradient->get();
        }
        return nullptr;
    }

    ID2D1DeviceContext* m_context = nullptr;
    ComPtr<IDWriteFactory> m_dwrite;
};

std::unique_ptr<Painter> createPainterD2D(ID2D1DeviceContext* context,
                                          IDWriteFactory* dwrite) {
    if (!context || !dwrite) return nullptr;
    return std::make_unique<PainterD2D>(context, dwrite);
}

}  // namespace gfx