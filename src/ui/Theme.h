#pragma once

#include <d2d1.h>

namespace theme {

inline D2D1_COLOR_F rgb(unsigned rgb, float a = 1.0f) {
    return D2D1::ColorF(rgb, a);
}

constexpr unsigned accent = 0x7C6CFF;
constexpr unsigned accentHi = 0xA89BFF;
constexpr unsigned text = 0xF2F3F7;
constexpr unsigned textDim = 0x9AA0AE;

}  // namespace theme
