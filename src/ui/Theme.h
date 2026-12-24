#pragma once

#include "gfx/Painter.h"

namespace theme {

// ---------------------------------------------------------------------------
// Color helpers
// ---------------------------------------------------------------------------

inline gfx::Color rgb(unsigned c, float a = 1.0f) { return gfx::Color::rgb(c, a); }

// ---------------------------------------------------------------------------
// Accent pairs (shared between the main window and the
// "皮肤 → 主题色" menu). Keep the order in sync with the menu builder.
// ---------------------------------------------------------------------------

struct AccentPair {
    unsigned base;
    unsigned hi;
};

inline constexpr AccentPair kAccents[] = {
    {0x7C6CFF, 0xA89BFF},  // 紫罗兰
    {0x3FA9F5, 0x8FD0FF},  // 海蓝
    {0xF2A93B, 0xFFD08A},  // 琥珀
    {0x3FCFA0, 0x92EFCE},  // 薄荷
    {0xE5649A, 0xFFA3C4},  // 玫红
};

inline constexpr int kAccentCount = int(sizeof(kAccents) / sizeof(kAccents[0]));

inline const wchar_t* const kAccentNames[] = {L"紫罗兰", L"海蓝", L"琥珀", L"薄荷",
                                               L"玫红"};

// ---------------------------------------------------------------------------
// Semantic palette (dark theme). Raw hex values live here only; draw code
// should reference the semantic tokens below instead of inlining colors.
// ---------------------------------------------------------------------------

// Existing accent / text roles.
constexpr unsigned accent = 0x7C6CFF;
constexpr unsigned accentHi = 0xA89BFF;
constexpr unsigned text = 0xF2F3F7;
constexpr unsigned textDim = 0x9AA0AE;

// Surfaces.
constexpr unsigned bgTop = 0x15171F;        // backdrop gradient top
constexpr unsigned bgBottom = 0x08090C;     // backdrop gradient bottom
constexpr unsigned bgDeep = 0x07080B;       // title bar scrim
constexpr unsigned panel = 0x0D0F14;        // playlist dock panel
constexpr unsigned card = 0x12141B;         // settings / info modal card
constexpr unsigned cardAlt = 0x1B1E26;      // tooltip / toast bubble
constexpr unsigned menu = 0x15171F;         // playlist / context menu panel
constexpr unsigned danger = 0xE81123;      // close button hover

// White-on-dark overlay alphas. Surfaces that are not a fixed color are drawn
// as white (or black) at a controlled alpha over the video/backdrop.
constexpr float kBorderAlpha = 0.10f;
constexpr float kDividerAlpha = 0.06f;
constexpr float kHoverAlpha = 0.10f;
constexpr float kHoverStrongAlpha = 0.18f;
constexpr float kTrackAlpha = 0.14f;
constexpr float kOverlayAlpha = 0.45f;
constexpr float kScrimAlpha = 0.80f;

inline gfx::Color border(float a = kBorderAlpha) { return rgb(0xFFFFFF, a); }
inline gfx::Color divider(float a = kDividerAlpha) { return rgb(0xFFFFFF, a); }
inline gfx::Color track(float a = kTrackAlpha) { return rgb(0xFFFFFF, a); }
inline gfx::Color overlay(float a = kOverlayAlpha) { return rgb(0x000000, a); }
inline gfx::Color scrim(float a = kScrimAlpha) { return rgb(0x000000, a); }
// Hover fill: base hover alpha plus an optional extra emphasis.
inline gfx::Color hoverFill(float extra = 0.0f) {
    return rgb(0xFFFFFF, kHoverAlpha + extra);
}

// Text opacity ramps.
constexpr float opTextHigh = 0.96f;
constexpr float opText = 0.92f;
constexpr float opTextMid = 0.82f;
constexpr float opTextDim = 0.72f;
constexpr float opTextFaint = 0.34f;

// ---------------------------------------------------------------------------
// Corner radius scale (DIPs)
// ---------------------------------------------------------------------------

constexpr float rSm = 8.0f;   // controls, pills, list rows
constexpr float rMd = 10.0f;  // cards, menu panels
constexpr float rLg = 16.0f;  // modal cards
constexpr float rPill = 14.0f; // toggle track
constexpr float rKey = 4.0f;  // shortcut key chip

// ---------------------------------------------------------------------------
// Spacing scale (DIPs, 4px base grid)
// ---------------------------------------------------------------------------

constexpr float padSm = 8.0f;
constexpr float padMd = 12.0f;
constexpr float padLg = 16.0f;
constexpr float padXl = 20.0f;
constexpr float padXxl = 30.0f;

constexpr float gapSm = 6.0f;
constexpr float gapMd = 10.0f;
constexpr float gapLg = 16.0f;
constexpr float gapXl = 20.0f;

// Row heights.
constexpr float rowSm = 36.0f;
constexpr float rowMd = 40.0f;
constexpr float rowLg = 52.0f;

// ---------------------------------------------------------------------------
// Type scale (DIPs)
// ---------------------------------------------------------------------------

constexpr float fsCaption = 12.5f;
constexpr float fsBody = 13.5f;
constexpr float fsSmall = 13.0f;
constexpr float fsHint = 15.0f;
constexpr float fsHeader = 15.0f;
constexpr float fsIcon = 19.0f;
constexpr float fsIconSmall = 14.0f;
constexpr float fsIconTiny = 11.0f;
constexpr float fsTitle = 34.0f;
constexpr float fsBrand = 38.0f;
constexpr float fsHero = 20.0f;

}  // namespace theme
