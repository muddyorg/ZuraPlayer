#pragma once

#include <memory>

#include "gfx/Painter.h"

class SkFontMgr;
class SkSurface;

namespace gfx {

// Skia backend for gfx::Painter (Linux).
//
// Both handles are borrowed and must outlive the painter:
//   surface      the UI layer's Skia surface (RendererSkia owns it),
//   fontManager  fontconfig-backed manager on Linux; when null, text drawing
//                is skipped so a missing font setup degrades instead of crashing.
//
// Drawing happens immediately into the surface, so a frame is: clear surface ->
// Ui::draw through this painter -> flush to the window.
std::unique_ptr<Painter> createPainterSkia(SkSurface* surface, SkFontMgr* fontManager);

}  // namespace gfx