#pragma once

#include <memory>

#include "gfx/Painter.h"

struct ID2D1DeviceContext;
struct IDWriteFactory;

namespace gfx {

// Direct2D backend. Both arguments are borrowed: the Renderer keeps them alive
// for the lifetime of the returned painter.
std::unique_ptr<Painter> createPainterD2D(ID2D1DeviceContext* context,
                                          IDWriteFactory* dwrite);

}  // namespace gfx