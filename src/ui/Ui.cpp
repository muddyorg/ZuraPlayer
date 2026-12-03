#include "Ui.h"
#include "Theme.h"

#include <d2d1helper.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <filesystem>

namespace {

constexpr float kPad = theme::padXxl;
constexpr float kBarHeight = 96.0f;
constexpr float kRadius = 22.0f;
// Playlist rows are intentionally compact: a single text line with the
// watched percentage on the right leaves room for many episodes in the dock.
constexpr float kPlaylistRowHeight = 32.0f;

float textWidth(IDWriteFactory* factory, IDWriteTextFormat* format, const std::wstring& text) {
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(factory->CreateTextLayout(text.c_str(), (UINT32)text.size(), format,
                                         4096.0f, 4096.0f, &layout))) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    return metrics.widthIncludingTrailingWhitespace;
}

std::wstring formatTime(double seconds) {
    if (!(seconds > 0.0)) seconds = 0.0;
    const int total = (int)std::floor(seconds + 0.5);
    const int hh = total / 3600;
    const int mm = (total % 3600) / 60;
    const int ss = total % 60;

    wchar_t buffer[32]{};
    if (hh > 0) {
        swprintf_s(buffer, 32, L"%d:%02d:%02d", hh, mm, ss);
    } else {
        swprintf_s(buffer, 32, L"%02d:%02d", mm, ss);
    }
    return buffer;
}

}  // namespace

void Ui::init(IDWriteFactory* dwrite) {
    m_dwrite = dwrite;

    auto make = [&](const wchar_t* family, DWRITE_FONT_WEIGHT weight, float size,
                    DWRITE_TEXT_ALIGNMENT align, ComPtr<IDWriteTextFormat>& out) {
        m_dwrite->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                   DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", &out);
        out->SetTextAlignment(align);
        out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    };

    const wchar_t* ui = L"Microsoft YaHei UI";
    make(ui, DWRITE_FONT_WEIGHT_NORMAL, theme::fsBody, DWRITE_TEXT_ALIGNMENT_LEADING, m_fmtBody);
    make(ui, DWRITE_FONT_WEIGHT_NORMAL, theme::fsSmall, DWRITE_TEXT_ALIGNMENT_LEADING, m_fmtSmall);
    make(L"Segoe MDL2 Assets", DWRITE_FONT_WEIGHT_NORMAL, theme::fsIcon, DWRITE_TEXT_ALIGNMENT_CENTER, m_fmtIcon);
    make(L"Segoe MDL2 Assets", DWRITE_FONT_WEIGHT_NORMAL, theme::fsIconSmall, DWRITE_TEXT_ALIGNMENT_CENTER, m_fmtIconSmall);
    make(ui, DWRITE_FONT_WEIGHT_SEMI_BOLD, theme::fsTitle, DWRITE_TEXT_ALIGNMENT_CENTER, m_fmtTitle);
    make(L"Palatino Linotype", DWRITE_FONT_WEIGHT_BOLD, theme::fsBrand,
         DWRITE_TEXT_ALIGNMENT_CENTER, m_fmtBrand);
    make(ui, DWRITE_FONT_WEIGHT_NORMAL, theme::fsHero, DWRITE_TEXT_ALIGNMENT_CENTER, m_fmtHero);
    make(ui, DWRITE_FONT_WEIGHT_NORMAL, theme::fsHint, DWRITE_TEXT_ALIGNMENT_CENTER, m_fmtHint);
    make(ui, DWRITE_FONT_WEIGHT_SEMI_BOLD, theme::fsHeader, DWRITE_TEXT_ALIGNMENT_LEADING, m_fmtHeader);
    make(ui, DWRITE_FONT_WEIGHT_NORMAL, theme::fsCaption, DWRITE_TEXT_ALIGNMENT_TRAILING, m_fmtRight);
}

void Ui::layout(const UiState& s, D2D1_RECT_F bounds) {
    m_bounds = bounds;
    m_controlBarVisible = s.showControlBar;
    m_titleBarVisible = s.showTitleBar;

    const float w = bounds.right - bounds.left;
    const float h = bounds.bottom - bounds.top;

    m_titleBarHeight = s.showTitleBar ? 36.0f : 0.0f;
    // Compact inset caption buttons: small rounded squares centered in the bar
    // instead of full-height edge strips.
    const float btnW = 30.0f;
    const float btnH = 26.0f;
    const float btnGap = 6.0f;
    const float btnRightPad = 8.0f;
    const float btnY = bounds.top + (m_titleBarHeight - btnH) * 0.5f;
    auto captionRect = [&](float cx) {
        return D2D1::RectF(cx - btnW * 0.5f, btnY, cx + btnW * 0.5f, btnY + btnH);
    };
    float closeCx = bounds.right - btnRightPad - btnW * 0.5f;
    float maxCx = closeCx - btnW - btnGap;
    float minCx = maxCx - btnW - btnGap;
    m_titleCloseRect = captionRect(closeCx);
    m_titleMaxRect = captionRect(maxCx);
    m_titleMinRect = captionRect(minCx);

    const float maxDock = (bounds.right - bounds.left) * 0.45f;
    const float dock = std::min({s.dockWidth, maxDock, 420.0f});
    m_contentRight = bounds.right - dock;

    m_barTop = h - kBarHeight;
    m_centerY = m_barTop + kBarHeight * 0.62f;

    m_timelineRect = D2D1::RectF(bounds.left + kPad, m_barTop + 6.0f,
                                 m_contentRight - kPad, m_barTop + 32.0f);

    const float playCy = m_centerY;
    const float step = 36.0f;
    const float start = bounds.left + kPad + 16.0f;
    auto centerX = [&](int index) { return start + float(index) * step; };
    auto transportRect = [&](int index, float radius) {
        const float cx = centerX(index);
        return D2D1::RectF(cx - radius - 6.0f, playCy - radius - 6.0f,
                           cx + radius + 6.0f, playCy + radius + 6.0f);
    };

    m_prevRect = transportRect(0, 14.0f);
    m_backRect = transportRect(1, 14.0f);
    m_playRect = transportRect(2, 20.0f);
    m_fwdRect = transportRect(3, 14.0f);
    m_nextRect = transportRect(4, 14.0f);
    m_stopRect = transportRect(5, 14.0f);
    m_playRadius = 20.0f;
    m_timeX = centerX(5) + 20.0f + 16.0f;

    const float fullCx = m_contentRight - kPad - 10.0f;
    m_fullRect = D2D1::RectF(fullCx - 18.0f, playCy - 18.0f, fullCx + 18.0f, playCy + 18.0f);

    const float playlistCx = fullCx - 46.0f;
    m_playlistButtonRect =
        D2D1::RectF(playlistCx - 16.0f, playCy - 16.0f, playlistCx + 16.0f, playCy + 16.0f);

    const float muteCx = fullCx - 92.0f;
    m_muteRect = D2D1::RectF(muteCx - 16.0f, playCy - 16.0f, muteCx + 16.0f, playCy + 16.0f);

    m_volumeRight = muteCx - 26.0f;
    m_volumeLeft = m_volumeRight - 78.0f;
    m_volumeRect = D2D1::RectF(m_volumeLeft - 8.0f, playCy - 16.0f,
                               m_volumeRight + 8.0f, playCy + 16.0f);

    const float gearCx = m_volumeLeft - 34.0f;
    m_settingsButtonRect =
        D2D1::RectF(gearCx - 16.0f, playCy - 16.0f, gearCx + 16.0f, playCy + 16.0f);

    const float panelTop = bounds.top + (s.fullscreen ? 0.0f : m_titleBarHeight);
    m_playlistPanelRect = D2D1::RectF(m_contentRight, panelTop, bounds.right,
                                      bounds.bottom);
    m_playlistContentTop = panelTop + 54.0f;
    m_playlistContentBottom = bounds.bottom - 16.0f;

    // Settings card: two columns. Subtitle style stays on the left; playback
    // choices added later live on the right.
    const float cardWidth = std::min(700.0f, w - 2.0f * theme::padXxl);
    const float cardHeight = std::min(540.0f, h - 2.0f * theme::padXxl);
    const float cardCx = (bounds.left + bounds.right) * 0.5f;
    const float cardCy = (bounds.top + bounds.bottom) * 0.5f;
    m_settingsRect = D2D1::RectF(cardCx - cardWidth * 0.5f, cardCy - cardHeight * 0.5f,
                                 cardCx + cardWidth * 0.5f, cardCy + cardHeight * 0.5f);

    const float rowHeight = 52.0f;
    const float leftRight = cardCx - 20.0f;
    const float rightRight = m_settingsRect.right - 30.0f;
    const float rightLeft = rightRight - 200.0f;

    float rowY = m_settingsRect.top + 82.0f;
    m_settingsFontDown = D2D1::RectF(leftRight - 150.0f, rowY + 10.0f, leftRight - 118.0f,
                                     rowY + 42.0f);
    m_settingsFontUp = D2D1::RectF(leftRight - 48.0f, rowY + 10.0f, leftRight - 16.0f,
                                   rowY + 42.0f);
    rowY += rowHeight;
    m_settingsFontFamily = D2D1::RectF(leftRight - 170.0f, rowY + 8.0f, leftRight,
                                       rowY + 44.0f);
    rowY += rowHeight;
    m_settingsColor = D2D1::RectF(leftRight - 46.0f, rowY + 10.0f, leftRight - 20.0f,
                                  rowY + 36.0f);
    rowY += rowHeight;
    m_settingsBackground = D2D1::RectF(leftRight - 56.0f, rowY + 11.0f, leftRight,
                                       rowY + 39.0f);
    rowY += rowHeight;
    m_settingsBorder = D2D1::RectF(leftRight - 56.0f, rowY + 11.0f, leftRight, rowY + 39.0f);
    rowY += rowHeight;
    m_settingsResume = D2D1::RectF(leftRight - 56.0f, rowY + 11.0f, leftRight, rowY + 39.0f);
    rowY += rowHeight;
    m_settingsHdr = D2D1::RectF(leftRight - 56.0f, rowY + 11.0f, leftRight, rowY + 39.0f);
    rowY += rowHeight;
    m_settingsAssociation = D2D1::RectF(leftRight - 136.0f, rowY + 6.0f, leftRight,
                                        rowY + 44.0f);

    // Right column: playback pills, one row each.
    float playY = m_settingsRect.top + 82.0f;
    m_settingsDecoder = D2D1::RectF(rightLeft, playY + 8.0f, rightRight, playY + 44.0f);
    playY += rowHeight;
    m_settingsAudioDevice = D2D1::RectF(rightLeft, playY + 8.0f, rightRight, playY + 44.0f);
    playY += rowHeight;
    m_settingsAudioTrack = D2D1::RectF(rightLeft, playY + 8.0f, rightRight, playY + 44.0f);
    playY += rowHeight;
    m_settingsSubtitleTrack = D2D1::RectF(rightLeft, playY + 8.0f, rightRight, playY + 44.0f);
    playY += rowHeight;
    m_settingsChannel = D2D1::RectF(rightLeft, playY + 8.0f, rightRight, playY + 44.0f);

    m_settingsClose = D2D1::RectF(m_settingsRect.right - 52.0f, m_settingsRect.top + 16.0f,
                                  m_settingsRect.right - 16.0f, m_settingsRect.top + 52.0f);

    // Context menu.
    const float menuWidth = 200.0f;
    const float itemHeight = 36.0f;
    const float menuPadding = 6.0f;
    float menuX = s.menuX;
    float menuY = s.menuY;
    const float menuHeight = menuPadding * 2.0f + itemHeight * 8.0f;
    if (menuX + menuWidth > bounds.right) menuX = bounds.right - menuWidth;
    if (menuY + menuHeight > bounds.bottom) menuY = bounds.bottom - menuHeight;
    if (menuX < bounds.left) menuX = bounds.left;
    if (menuY < bounds.top) menuY = bounds.top;

    m_menuRect = D2D1::RectF(menuX, menuY, menuX + menuWidth, menuY + menuHeight);
    m_menuPlay = D2D1::RectF(menuX + menuPadding, menuY + menuPadding,
                             menuX + menuWidth - menuPadding, menuY + menuPadding + itemHeight);
    m_menuMoveUp = D2D1::RectF(menuX + menuPadding, m_menuPlay.bottom,
                               menuX + menuWidth - menuPadding, m_menuPlay.bottom + itemHeight);
    m_menuMoveDown = D2D1::RectF(menuX + menuPadding, m_menuMoveUp.bottom,
                                 menuX + menuWidth - menuPadding,
                                 m_menuMoveUp.bottom + itemHeight);
    m_menuRemove = D2D1::RectF(menuX + menuPadding, m_menuMoveDown.bottom,
                               menuX + menuWidth - menuPadding,
                               m_menuMoveDown.bottom + itemHeight);
    m_menuSelectAll = D2D1::RectF(menuX + menuPadding, m_menuRemove.bottom,
                                  menuX + menuWidth - menuPadding,
                                  m_menuRemove.bottom + itemHeight);
    m_menuClearSelection = D2D1::RectF(menuX + menuPadding, m_menuSelectAll.bottom,
                                       menuX + menuWidth - menuPadding,
                                       m_menuSelectAll.bottom + itemHeight);
    m_menuReveal = D2D1::RectF(menuX + menuPadding, m_menuClearSelection.bottom,
                               menuX + menuWidth - menuPadding,
                               m_menuClearSelection.bottom + itemHeight);
    m_menuClearAll = D2D1::RectF(menuX + menuPadding, m_menuReveal.bottom,
                                 menuX + menuWidth - menuPadding,
                                 m_menuReveal.bottom + itemHeight);

    (void)w;
}

void Ui::drawBackdrop(ID2D1DeviceContext* ctx, const UiState& s, D2D1_RECT_F bounds) {
    m_accent = s.accent;
    m_accentHi = s.accentHi;

    const float w = bounds.right - bounds.left;
    const float h = bounds.bottom - bounds.top;
    const float viewWidth = std::max(0.0f, w - s.dockWidth);

    D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, theme::rgb(theme::bgTop)},
        {1.0f, theme::rgb(theme::bgBottom)},
    };
    ComPtr<ID2D1GradientStopCollection> collection;
    ctx->CreateGradientStopCollection(stops, 2, &collection);

    ComPtr<ID2D1LinearGradientBrush> background;
    ctx->CreateLinearGradientBrush(
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f),
                                            D2D1::Point2F(0.0f, h)),
        collection.Get(), &background);
    ctx->FillRectangle(bounds, background.Get());

    // Slow drifting accent glow; subtle, but it makes the surface feel alive.
    const float gx = w * (0.5f + 0.20f * std::sin(s.time * 0.33f));
    const float gy = h * (0.44f + 0.10f * std::cos(s.time * 0.27f));
    const float gr = std::max(w, h) * 0.5f;

    D2D1_GRADIENT_STOP glowStops[2] = {
        {0.0f, theme::rgb(m_accent, 0.18f)},
        {1.0f, theme::rgb(m_accent, 0.0f)},
    };
    ComPtr<ID2D1GradientStopCollection> glowCollection;
    ctx->CreateGradientStopCollection(glowStops, 2, &glowCollection);

    ComPtr<ID2D1RadialGradientBrush> glow;
    ctx->CreateRadialGradientBrush(
        D2D1::RadialGradientBrushProperties(D2D1::Point2F(gx, gy),
                                            D2D1::Point2F(0.0f, 0.0f), gr, gr),
        glowCollection.Get(), &glow);
    ctx->FillRectangle(bounds, glow.Get());

    ctx->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);

    ComPtr<ID2D1SolidColorBrush> brush;
    ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.96f), &brush);

    if (!s.hasMedia) {
        const wchar_t* wordmark = L"ZuraPlayer";
        D2D1_RECT_F titleRect = D2D1::RectF(0.0f, h * 0.42f - 46.0f, viewWidth,
                                            h * 0.42f + 34.0f);
        ctx->DrawTextW(wordmark, (UINT32)wcslen(wordmark), m_fmtBrand.Get(), titleRect,
                       brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);

        brush->SetColor(theme::rgb(theme::textDim, 0.95f));
        const wchar_t* hint = L"桂じゃない、ヅラだァァァ！！";
        D2D1_RECT_F hintRect = D2D1::RectF(theme::padXxl, h * 0.42f + 36.0f,
                                           viewWidth - theme::padXxl,
                                           h * 0.42f + 82.0f);
        ctx->DrawTextW(hint, (UINT32)wcslen(hint), m_fmtHero.Get(), hintRect,
                       brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    } else if (!s.title.empty()) {
        brush->SetColor(theme::rgb(theme::text, 0.90f));
        D2D1_RECT_F titleRect = D2D1::RectF(48.0f, h * 0.5f - 46.0f, viewWidth - 48.0f,
                                            h * 0.5f + 40.0f);
        ctx->DrawTextW(s.title.c_str(), (UINT32)s.title.size(), m_fmtTitle.Get(), titleRect,
                       brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    }
}

void Ui::draw(ID2D1DeviceContext* ctx, const UiState& s, D2D1_RECT_F bounds) {
    m_accent = s.accent;
    m_accentHi = s.accentHi;
    m_alpha = std::clamp(s.controlsAlpha, 0.0f, 1.0f);
    m_playlistAlpha = std::clamp(s.playlistAlpha, 0.0f, 1.0f);
    m_playlistScroll = s.playlistScroll;
    m_settingsAlpha = std::clamp(s.settingsAlpha, 0.0f, 1.0f);
    layout(s, bounds);

    if (m_playlistAlpha > 0.01f) {
        drawPlaylist(ctx, s);
    }
    if (m_alpha > 0.01f && s.showControlBar) {
        drawBar(ctx, s);
    }
    if (!s.fullscreen && s.showTitleBar) {
        drawTitleBar(ctx, s);
    }
    if (m_settingsAlpha > 0.01f) {
        drawSettings(ctx, s);
    }
    if (s.showMenu) {
        drawMenu(ctx, s);
    }
    if (s.showContextMenu) {
        drawContextMenu(ctx, s);
    }
    if (s.showInfo) {
        drawInfo(ctx, s);
    }
    drawTooltip(ctx, s);
    drawToast(ctx, s);
}

void Ui::drawTitleBar(ID2D1DeviceContext* ctx, const UiState& s) {
    const float w = m_bounds.right - m_bounds.left;
    const float h = m_titleBarHeight;

    D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, theme::rgb(theme::bgDeep, 0.78f)},
        {1.0f, theme::rgb(theme::bgDeep, 0.0f)},
    };
    ComPtr<ID2D1GradientStopCollection> collection;
    ctx->CreateGradientStopCollection(stops, 2, &collection);
    ComPtr<ID2D1LinearGradientBrush> scrim;
    ctx->CreateLinearGradientBrush(
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f),
                                            D2D1::Point2F(0.0f, h)),
        collection.Get(), &scrim);
    ctx->FillRectangle(D2D1::RectF(0.0f, 0.0f, w, h), scrim.Get());

    // App icon mark, aligned with the title baseline. Dark tile with an accent
    // play glyph, matching the taskbar/executable icon.
    const float mark = 18.0f;
    const float markX = theme::padLg;
    const float markY = (h - mark) * 0.5f;
    const D2D1_RECT_F markRect =
        D2D1::RectF(markX, markY, markX + mark, markY + mark);
    {
        ComPtr<ID2D1SolidColorBrush> tile;
        ctx->CreateSolidColorBrush(theme::rgb(theme::panel, 0.95f), &tile);
        ctx->FillRoundedRectangle(D2D1::RoundedRect(markRect, theme::rSm, theme::rSm),
                                  tile.Get());

        ComPtr<ID2D1SolidColorBrush> tileBorder;
        // The title bar is always visible; do not tie its border to the
        // auto-hiding control bar's alpha.
        ctx->CreateSolidColorBrush(theme::rgb(m_accent, 0.55f), &tileBorder);
        ctx->DrawRoundedRectangle(D2D1::RoundedRect(markRect, theme::rSm, theme::rSm),
                                  tileBorder.Get(), 1.0f);

        ComPtr<ID2D1SolidColorBrush> markGlyph;
        ctx->CreateSolidColorBrush(theme::rgb(m_accent, 0.96f), &markGlyph);
        ctx->DrawTextW(L"\uE768", 1, m_fmtIconSmall.Get(), markRect,
                       markGlyph.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE,
                       DWRITE_MEASURING_MODE_NATURAL);
    }

    const std::wstring title =
        (s.hasMedia && !s.title.empty()) ? s.title : L"ZuraPlayer";

    ComPtr<ID2D1SolidColorBrush> text;
    ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.82f), &text);
    ctx->DrawTextW(title.c_str(), (UINT32)title.size(), m_fmtSmall.Get(),
                   D2D1::RectF(markX + mark + theme::gapMd, 0.0f,
                               m_titleMinRect.left - theme::padLg, h),
                   text.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                   DWRITE_MEASURING_MODE_NATURAL);

    auto drawButton = [&](const D2D1_RECT_F& rect, const wchar_t* glyph, float hover,
                          bool close) {
        if (hover > 0.01f) {
            ComPtr<ID2D1SolidColorBrush> background;
            ctx->CreateSolidColorBrush(
                close ? theme::rgb(theme::danger, hover) : theme::border(0.12f * hover),
                &background);
            ctx->FillRoundedRectangle(D2D1::RoundedRect(rect, theme::rSm, theme::rSm),
                                      background.Get());
        }

        ComPtr<ID2D1SolidColorBrush> icon;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.72f + 0.28f * hover), &icon);
        ctx->DrawTextW(glyph, 1, m_fmtIconSmall.Get(), rect, icon.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    };

    drawButton(m_titleMinRect, L"\uE921", s.hoverMinimize, false);
    drawButton(m_titleMaxRect, s.maximized ? L"\uE923" : L"\uE922", s.hoverMaximize, false);
    drawButton(m_titleCloseRect, L"\uE8BB", s.hoverClose, true);
}

void Ui::drawSettings(ID2D1DeviceContext* ctx, const UiState& s) {
    const float a = m_settingsAlpha;

    ComPtr<ID2D1SolidColorBrush> dim;
    ctx->CreateSolidColorBrush(theme::overlay(0.45f * a), &dim);
    ctx->FillRectangle(m_bounds, dim.Get());

    ComPtr<ID2D1SolidColorBrush> card;
    ctx->CreateSolidColorBrush(theme::rgb(theme::card, 0.98f * a), &card);
    ctx->FillRoundedRectangle(D2D1::RoundedRect(m_settingsRect, theme::rLg, theme::rLg), card.Get());

    ComPtr<ID2D1SolidColorBrush> border;
    ctx->CreateSolidColorBrush(theme::border(0.08f * a), &border);
    ctx->DrawRoundedRectangle(D2D1::RoundedRect(m_settingsRect, theme::rLg, theme::rLg), border.Get(),
                              1.0f);

    ComPtr<ID2D1SolidColorBrush> title;
    ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.96f * a), &title);
    ctx->DrawTextW(L"设置", 2, m_fmtHeader.Get(),
                   D2D1::RectF(m_settingsRect.left + 30.0f, m_settingsRect.top + 16.0f,
                               m_settingsRect.right - 60.0f, m_settingsRect.top + 52.0f),
                   title.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);

    {
        const bool hover = s.settingsHover == SettingsAction::Close;
        if (hover) {
            ComPtr<ID2D1SolidColorBrush> halo;
            ctx->CreateSolidColorBrush(theme::border(0.10f * a), &halo);
            ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(
                                               (m_settingsClose.left + m_settingsClose.right) * 0.5f,
                                               (m_settingsClose.top + m_settingsClose.bottom) * 0.5f),
                                           16.0f, 16.0f),
                             halo.Get());
        }
        ComPtr<ID2D1SolidColorBrush> glyph;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.80f * a), &glyph);
        ctx->DrawTextW(L"\uE8BB", 1, m_fmtIcon.Get(), m_settingsClose, glyph.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    }

    const float cardCenterX = (m_settingsRect.left + m_settingsRect.right) * 0.5f;
    const float leftLabelRight = cardCenterX - 200.0f;
    const float rightLeft = (m_settingsRect.right - 30.0f) - 200.0f;

    auto label = [&](const wchar_t* text, const D2D1_RECT_F& control) {
        ComPtr<ID2D1SolidColorBrush> brush;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.86f * a), &brush);
        ctx->DrawTextW(text, (UINT32)wcslen(text), m_fmtBody.Get(),
                       D2D1::RectF(m_settingsRect.left + 30.0f, control.top, leftLabelRight,
                                   control.bottom),
                       brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                       DWRITE_MEASURING_MODE_NATURAL);
    };

    auto rightLabel = [&](const wchar_t* text, const D2D1_RECT_F& control) {
        ComPtr<ID2D1SolidColorBrush> brush;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.86f * a), &brush);
        ctx->DrawTextW(text, (UINT32)wcslen(text), m_fmtBody.Get(),
                       D2D1::RectF(cardCenterX + 16.0f, control.top, rightLeft - 12.0f,
                                   control.bottom),
                       brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                       DWRITE_MEASURING_MODE_NATURAL);
    };

    // Combo-box value pill. Keep the base fill visible at rest; the eased hover
    // value only adds emphasis on top of it.
    auto pill = [&](const D2D1_RECT_F& rect, const std::wstring& value,
                    SettingsAction action) {
        const bool hover = s.settingsHover == action;
        const float alpha = theme::kHoverAlpha +
                            (hover ? 0.08f * s.settingsHoverF : 0.0f);
        ComPtr<ID2D1SolidColorBrush> background;
        ctx->CreateSolidColorBrush(theme::rgb(0xFFFFFF, alpha * a), &background);
        ctx->FillRoundedRectangle(D2D1::RoundedRect(rect, theme::rSm, theme::rSm), background.Get());

        ComPtr<ID2D1SolidColorBrush> text;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.92f * a), &text);
        ctx->DrawTextW(value.c_str(), (UINT32)value.size(), m_fmtSmall.Get(),
                       D2D1::RectF(rect.left + 10.0f, rect.top, rect.right - 28.0f,
                                   rect.bottom),
                       text.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                       DWRITE_MEASURING_MODE_NATURAL);

        // Combo-box affordance.
        ComPtr<ID2D1SolidColorBrush> chevron;
        ctx->CreateSolidColorBrush(theme::rgb(theme::textDim, 0.85f * a), &chevron);
        ctx->DrawTextW(L"\uE70D", 1, m_fmtIconSmall.Get(),
                       D2D1::RectF(rect.right - 24.0f, rect.top, rect.right - 6.0f,
                                   rect.bottom),
                       chevron.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE,
                       DWRITE_MEASURING_MODE_NATURAL);
    };

    auto toggle = [&](const D2D1_RECT_F& rect, bool on, SettingsAction action) {
        const bool hover = s.settingsHover == action;
        ComPtr<ID2D1SolidColorBrush> track;
        ctx->CreateSolidColorBrush(
            on ? theme::rgb(m_accent, 0.88f * a)
               : theme::rgb(0xFFFFFF, (hover ? 0.24f : 0.14f) * a),
            &track);
        ctx->FillRoundedRectangle(D2D1::RoundedRect(rect, theme::rPill, theme::rPill), track.Get());

        const float knobX = on ? rect.right - 15.0f : rect.left + 15.0f;
        const float knobY = (rect.top + rect.bottom) * 0.5f;
        ComPtr<ID2D1SolidColorBrush> knob;
        ctx->CreateSolidColorBrush(theme::rgb(0xFFFFFF, 0.96f * a), &knob);
        ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, knobY), 10.0f, 10.0f),
                         knob.Get());
    };

    label(L"字幕字号", m_settingsFontUp);
    {
        auto button = [&](const D2D1_RECT_F& rect, const wchar_t* glyph,
                          SettingsAction action) {
            const bool hover = s.settingsHover == action;
            const float alpha = 0.10f + (hover ? 0.10f * s.settingsHoverF : 0.0f);
            ComPtr<ID2D1SolidColorBrush> background;
            ctx->CreateSolidColorBrush(theme::rgb(0xFFFFFF, alpha * a), &background);
            ctx->FillRoundedRectangle(D2D1::RoundedRect(rect, theme::rSm, theme::rSm), background.Get());

            ComPtr<ID2D1SolidColorBrush> text;
            ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.95f * a), &text);
            ctx->DrawTextW(glyph, 1, m_fmtHint.Get(), rect, text.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
        };

        button(m_settingsFontDown, L"−", SettingsAction::FontDown);
        button(m_settingsFontUp, L"+", SettingsAction::FontUp);

        const std::wstring value = std::to_wstring(s.subFontSize);
        ComPtr<ID2D1SolidColorBrush> brush;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.92f * a), &brush);
        ctx->DrawTextW(
            value.c_str(), (UINT32)value.size(), m_fmtHint.Get(),
            D2D1::RectF(m_settingsFontDown.right, m_settingsFontDown.top, m_settingsFontUp.left,
                        m_settingsFontDown.bottom),
            brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    }

    label(L"字幕字体", m_settingsFontFamily);
    pill(m_settingsFontFamily, s.subFont, SettingsAction::FontFamily);

    label(L"字幕颜色", m_settingsColor);
    {
        const bool hover = s.settingsHover == SettingsAction::Color;
        const float cx = (m_settingsColor.left + m_settingsColor.right) * 0.5f;
        const float cy = (m_settingsColor.top + m_settingsColor.bottom) * 0.5f;

        ComPtr<ID2D1SolidColorBrush> swatch;
        ctx->CreateSolidColorBrush(theme::rgb(s.subColor, a), &swatch);
        ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 12.0f, 12.0f), swatch.Get());

        ComPtr<ID2D1SolidColorBrush> ring;
        ctx->CreateSolidColorBrush(theme::rgb(0xFFFFFF, (hover ? 0.55f : 0.25f) * a), &ring);
        ctx->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 13.5f, 13.5f), ring.Get(), 1.0f);
    }

    label(L"字幕背景", m_settingsBackground);
    toggle(m_settingsBackground, s.subBackground, SettingsAction::Background);

    label(L"字幕描边", m_settingsBorder);
    toggle(m_settingsBorder, s.subBorder, SettingsAction::Border);

    label(L"播放记忆", m_settingsResume);
    toggle(m_settingsResume, s.resumeEnabled, SettingsAction::Resume);

    label(L"HDR 输出（实验）", m_settingsHdr);
    if (s.hdrAvailable) {
        toggle(m_settingsHdr, s.hdrEnabled, SettingsAction::Hdr);
    } else {
        ComPtr<ID2D1SolidColorBrush> unavailable;
        ctx->CreateSolidColorBrush(theme::rgb(theme::textDim, 0.7f * a), &unavailable);
        ctx->DrawTextW(L"不可用", 3, m_fmtHint.Get(),
                       D2D1::RectF(m_settingsHdr.left - 90.0f, m_settingsHdr.top,
                                   m_settingsHdr.right, m_settingsHdr.bottom),
                       unavailable.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE,
                       DWRITE_MEASURING_MODE_NATURAL);
    }

    label(L"文件关联", m_settingsAssociation);
    {
        const bool hover = s.settingsHover == SettingsAction::Association;
        const float alpha = 0.10f + (hover ? 0.08f * s.settingsHoverF : 0.0f);
        ComPtr<ID2D1SolidColorBrush> background;
        ctx->CreateSolidColorBrush(theme::rgb(0xFFFFFF, alpha * a), &background);
        ctx->FillRoundedRectangle(D2D1::RoundedRect(m_settingsAssociation, theme::rSm, theme::rSm),
                                  background.Get());

        const wchar_t* text = s.associationRegistered ? L"取消注册" : L"注册";
        ComPtr<ID2D1SolidColorBrush> brush;
        ctx->CreateSolidColorBrush(theme::rgb(m_accentHi, 0.95f * a), &brush);
        ctx->DrawTextW(text, (UINT32)wcslen(text), m_fmtHint.Get(), m_settingsAssociation,
                       brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE,
                       DWRITE_MEASURING_MODE_NATURAL);
    }

    // Section header and the playback column on the right. The header starts
    // clear of the vertical divider so the two never overlap.
    ComPtr<ID2D1SolidColorBrush> section;
    ctx->CreateSolidColorBrush(theme::rgb(theme::textDim, 0.85f * a), &section);
    ctx->DrawTextW(L"播放", 2, m_fmtSmall.Get(),
                   D2D1::RectF(cardCenterX + 16.0f, m_settingsRect.top + 56.0f,
                               rightLeft - 12.0f, m_settingsRect.top + 80.0f),
                   section.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                   DWRITE_MEASURING_MODE_NATURAL);

    {
        ComPtr<ID2D1SolidColorBrush> divider;
        ctx->CreateSolidColorBrush(theme::divider(0.06f * a), &divider);
        ctx->FillRectangle(D2D1::RectF(cardCenterX, m_settingsRect.top + 64.0f, cardCenterX + 1.0f,
                                       m_settingsRect.bottom - 30.0f),
                           divider.Get());
    }

    static const wchar_t* const kDecoderNames[] = {L"自动（优先硬件）", L"D3D11VA 硬解",
                                                   L"软件（CPU）"};
    static const wchar_t* const kChannelNames[] = {L"立体声", L"仅左声道", L"仅右声道"};

    rightLabel(L"解码方式", m_settingsDecoder);
    pill(m_settingsDecoder, kDecoderNames[std::clamp(s.decoderMode, 0, 2)],
         SettingsAction::Decoder);

    rightLabel(L"音频设备", m_settingsAudioDevice);
    pill(m_settingsAudioDevice,
         s.audioDeviceLabel.empty() ? L"默认设备" : s.audioDeviceLabel,
         SettingsAction::AudioDevice);

    rightLabel(L"音轨", m_settingsAudioTrack);
    pill(m_settingsAudioTrack, s.audioTrackLabel.empty() ? L"无" : s.audioTrackLabel,
         SettingsAction::AudioTrack);

    rightLabel(L"字幕轨道", m_settingsSubtitleTrack);
    pill(m_settingsSubtitleTrack,
         s.subtitleTrackLabel.empty() ? L"关闭" : s.subtitleTrackLabel,
         SettingsAction::SubtitleTrack);

    rightLabel(L"声道", m_settingsChannel);
    pill(m_settingsChannel, kChannelNames[std::clamp(s.channelMode, 0, 2)],
         SettingsAction::Channel);
}

void Ui::drawPlaylist(ID2D1DeviceContext* ctx, const UiState& s) {
    const float a = m_playlistAlpha;
    const D2D1_RECT_F panel = m_playlistPanelRect;

    ComPtr<ID2D1SolidColorBrush> background;
    ctx->CreateSolidColorBrush(theme::rgb(theme::panel, a), &background);
    ctx->FillRectangle(panel, background.Get());

    ComPtr<ID2D1SolidColorBrush> edge;
    ctx->CreateSolidColorBrush(theme::rgb(m_accent, 0.55f * a), &edge);
    ctx->FillRectangle(D2D1::RectF(panel.left, panel.top, panel.left + 1.0f, panel.bottom),
                       edge.Get());

    std::wstring title = L"播放列表";
    if (!s.playlist.empty()) {
        title += L"  ·  " + std::to_wstring(s.playlist.size());
    }

    ComPtr<ID2D1SolidColorBrush> header;
    ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.92f * a), &header);
    ctx->DrawTextW(title.c_str(), (UINT32)title.size(), m_fmtHeader.Get(),
                   D2D1::RectF(panel.left + 20.0f, panel.top + 10.0f, panel.right - 20.0f,
                               panel.top + 46.0f),
                   header.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);

    ComPtr<ID2D1SolidColorBrush> divider;
    ctx->CreateSolidColorBrush(theme::border(0.08f * a), &divider);
    ctx->FillRectangle(D2D1::RectF(panel.left + 16.0f, panel.top + 48.0f,
                                   panel.right - 16.0f, panel.top + 49.0f),
                       divider.Get());

    const float rowHeight = kPlaylistRowHeight;
    const D2D1_RECT_F content = D2D1::RectF(panel.left, m_playlistContentTop, panel.right,
                                            m_playlistContentBottom);
    ctx->PushAxisAlignedClip(content, D2D1_ANTIALIAS_MODE_ALIASED);

    for (int i = 0; i < int(s.playlist.size()); ++i) {
        const float y = m_playlistContentTop + float(i) * rowHeight - s.playlistScroll;
        const D2D1_RECT_F row = D2D1::RectF(panel.left + 8.0f, y + 2.0f, panel.right - 8.0f,
                                            y + rowHeight - 2.0f);
        if (row.bottom < content.top || row.top > content.bottom) continue;

        if (i == s.playlistIndex) {
            ComPtr<ID2D1SolidColorBrush> selected;
            ctx->CreateSolidColorBrush(theme::rgb(m_accent, 0.20f * a), &selected);
            ctx->FillRoundedRectangle(D2D1::RoundedRect(row, theme::rSm, theme::rSm), selected.Get());

            ComPtr<ID2D1SolidColorBrush> bar;
            ctx->CreateSolidColorBrush(theme::rgb(m_accent, 0.95f * a), &bar);
            ctx->FillRoundedRectangle(
                D2D1::RoundedRect(
                    D2D1::RectF(row.left, row.top + 10.0f, row.left + 3.0f, row.bottom - 10.0f),
                    1.5f, 1.5f),
                bar.Get());
        } else if (i < int(s.playlistSelected.size()) && s.playlistSelected[size_t(i)] != 0) {
            ComPtr<ID2D1SolidColorBrush> selected;
            ctx->CreateSolidColorBrush(theme::rgb(m_accent, 0.12f * a), &selected);
            ctx->FillRoundedRectangle(D2D1::RoundedRect(row, theme::rSm, theme::rSm), selected.Get());

            ComPtr<ID2D1SolidColorBrush> selectionEdge;
            ctx->CreateSolidColorBrush(theme::rgb(m_accent, 0.55f * a), &selectionEdge);
            ctx->DrawRoundedRectangle(D2D1::RoundedRect(row, theme::rSm, theme::rSm),
                                      selectionEdge.Get(), 1.0f);
        } else if (i == s.playlistHover && i != s.playlistDragRow) {
            ComPtr<ID2D1SolidColorBrush> hover;
            ctx->CreateSolidColorBrush(theme::divider(0.06f * s.playlistHoverF * a), &hover);
            ctx->FillRoundedRectangle(D2D1::RoundedRect(row, theme::rSm, theme::rSm), hover.Get());
        }

        const float rowAlpha = (i == s.playlistDragRow) ? 0.35f : 1.0f;
        ComPtr<ID2D1SolidColorBrush> text;
        ctx->CreateSolidColorBrush(
            theme::rgb(theme::text, (i == s.playlistIndex ? 0.98f : 0.78f) * a * rowAlpha),
            &text);

        // Right column: watched percentage only, right-aligned.
        const float progress =
            i < int(s.playlistProgress.size()) ? s.playlistProgress[size_t(i)] : -1.0f;

        const float infoRight = row.right - 14.0f;
        float infoLeft = infoRight;

        // Right column: duration, then the watched percentage. Both are drawn
        // right-aligned in one line so the compact 32 DIP rows stay readable.
        const double duration =
            i < int(s.playlistDurations.size()) ? s.playlistDurations[size_t(i)] : 0.0;
        std::wstring percent;
        if (progress >= 0.0f) {
            wchar_t buffer[32]{};
            swprintf_s(buffer, 32, L"%d%%", int(progress * 100.0f + 0.5f));
            percent = buffer;
        }

        if (duration > 0.5) {
            std::wstring info = formatTime(duration);
            if (!percent.empty()) {
                info += L"  ";
                info += percent;
            }

            const float infoWidth = textWidth(m_dwrite.Get(), m_fmtRight.Get(), info);
            infoLeft = infoRight - infoWidth;

            ComPtr<ID2D1SolidColorBrush> dim;
            ctx->CreateSolidColorBrush(theme::rgb(theme::textDim, 0.78f * a * rowAlpha), &dim);
            ctx->DrawTextW(info.c_str(), (UINT32)info.size(), m_fmtRight.Get(),
                           D2D1::RectF(infoLeft, row.top, infoRight, row.bottom), dim.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);

            if (!percent.empty()) {
                ComPtr<ID2D1SolidColorBrush> accent;
                ctx->CreateSolidColorBrush(
                    theme::rgb(progress > 0.01f ? m_accentHi : theme::textDim,
                               0.92f * a * rowAlpha),
                    &accent);
                ctx->DrawTextW(percent.c_str(), (UINT32)percent.size(), m_fmtRight.Get(),
                               D2D1::RectF(infoLeft, row.top, infoRight, row.bottom),
                               accent.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                               DWRITE_MEASURING_MODE_NATURAL);
            }
        }

        const std::wstring& name = s.playlist[size_t(i)];
        ctx->DrawTextW(name.c_str(), (UINT32)name.size(), m_fmtBody.Get(),
                       D2D1::RectF(row.left + 16.0f, row.top, infoLeft - 10.0f, row.bottom),
                       text.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }

    if (s.playlistDragRow >= 0 && s.playlistDropRow >= 0 &&
        s.playlistDragRow != s.playlistDropRow) {
        const float y = m_playlistContentTop + float(s.playlistDropRow) * rowHeight -
                        s.playlistScroll;
        if (y >= content.top - 1.0f && y <= content.bottom + 1.0f) {
            ComPtr<ID2D1SolidColorBrush> indicator;
            ctx->CreateSolidColorBrush(theme::rgb(m_accent, 0.95f * a), &indicator);
            ctx->FillRoundedRectangle(
                D2D1::RoundedRect(
                    D2D1::RectF(panel.left + 14.0f, y - 1.0f, panel.right - 14.0f, y + 1.0f),
                    1.0f, 1.0f),
                indicator.Get());
        }
    }

    ctx->PopAxisAlignedClip();

    // Lightweight scrollbar along the panel's right edge, only when the rows
    // overflow the visible area.
    {
        const int count = int(s.playlist.size());
        const float view = m_playlistContentBottom - m_playlistContentTop;
        const float total = float(count) * kPlaylistRowHeight;
        const float maxScroll = std::max(0.0f, total - view);
        if (maxScroll > 1.0f && view > 1.0f) {
            const float trackW = 3.0f;
            const float trackX = panel.right - trackW - theme::padSm;

            ComPtr<ID2D1SolidColorBrush> track;
            ctx->CreateSolidColorBrush(theme::divider(0.06f * a), &track);
            ctx->FillRoundedRectangle(
                D2D1::RoundedRect(
                    D2D1::RectF(trackX, content.top, trackX + trackW, content.bottom),
                    trackW * 0.5f, trackW * 0.5f),
                track.Get());

            const float thumbH = std::max(20.0f, view * view / total);
            const float thumbY =
                content.top + (s.playlistScroll / maxScroll) * (view - thumbH);
            ComPtr<ID2D1SolidColorBrush> thumb;
            ctx->CreateSolidColorBrush(theme::rgb(0xFFFFFF, 0.22f * a), &thumb);
            ctx->FillRoundedRectangle(
                D2D1::RoundedRect(
                    D2D1::RectF(trackX, thumbY, trackX + trackW, thumbY + thumbH),
                    trackW * 0.5f, trackW * 0.5f),
                thumb.Get());
        }
    }
}

void Ui::drawBar(ID2D1DeviceContext* ctx, const UiState& s) {
    const float w = m_contentRight;
    const float h = m_bounds.bottom - m_bounds.top;
    const float a = m_alpha;
    const float cy = m_centerY;

    // Scrim behind the chrome so text stays readable over any frame.
    {
        D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, theme::scrim(0.0f)},
            {1.0f, theme::scrim(0.80f * a)},
        };
        ComPtr<ID2D1GradientStopCollection> collection;
        ctx->CreateGradientStopCollection(stops, 2, &collection);
        ComPtr<ID2D1LinearGradientBrush> scrim;
        ctx->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, m_barTop - 44.0f),
                                                D2D1::Point2F(0.0f, h)),
            collection.Get(), &scrim);
        ctx->FillRectangle(D2D1::RectF(0.0f, m_barTop - 44.0f, w, h), scrim.Get());
    }

    // Transport: previous / rewind / play-pause / forward / next / stop.
    auto drawTransport = [&](const D2D1_RECT_F& rect, const wchar_t* glyph, float radius,
                             int index, bool primary) {
        const float cx = (rect.left + rect.right) * 0.5f;
        const float cy = (rect.top + rect.bottom) * 0.5f;
        const bool hover = s.transportHover == index;

        if (primary) {
            ComPtr<ID2D1SolidColorBrush> fill;
            ctx->CreateSolidColorBrush(theme::rgb(0xFFFFFF, (0.10f + 0.16f * s.hoverPlay) * a),
                                       &fill);
            ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius),
                             fill.Get());

            ComPtr<ID2D1SolidColorBrush> ring;
            ctx->CreateSolidColorBrush(theme::rgb(0xFFFFFF, (0.16f + 0.24f * s.hoverPlay) * a),
                                       &ring);
            ctx->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius),
                             ring.Get(), 1.0f);
        } else if (hover) {
            ComPtr<ID2D1SolidColorBrush> fill;
            ctx->CreateSolidColorBrush(theme::rgb(0xFFFFFF, 0.12f * a), &fill);
            ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius),
                             fill.Get());
        }

        ComPtr<ID2D1SolidColorBrush> icon;
        const float alpha = (primary ? 0.96f : (hover ? 0.95f : 0.62f)) * a;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, alpha), &icon);
        IDWriteTextFormat* format = primary ? m_fmtIcon.Get() : m_fmtIconSmall.Get();
        ctx->DrawTextW(glyph, 1, format,
                       D2D1::RectF(cx - radius, cy - radius, cx + radius, cy + radius),
                       icon.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE,
                       DWRITE_MEASURING_MODE_NATURAL);
    };

    drawTransport(m_prevRect, L"\uE892", 14.0f, 0, false);
    drawTransport(m_backRect, L"\uE72B", 14.0f, 1, false);
    drawTransport(m_playRect, s.playing ? L"\uE769" : L"\uE768", m_playRadius, 2, true);
    drawTransport(m_fwdRect, L"\uE72A", 14.0f, 3, false);
    drawTransport(m_nextRect, L"\uE893", 14.0f, 4, false);
    drawTransport(m_stopRect, L"\uE71A", 14.0f, 5, false);

    // Timeline.
    const float timelineY = m_barTop + 19.0f;
    const float x0 = m_timelineRect.left;
    const float x1 = m_timelineRect.right;
    const float span = x1 - x0;
    {
        const float trackH = 3.0f + 3.0f * s.hoverBar;
        const float r = trackH * 0.5f;
        const float ratio = s.duration > 0.001
                                ? float(std::clamp(s.position / s.duration, 0.0, 1.0))
                                : 0.0f;
        const float px = x0 + span * ratio;

        ComPtr<ID2D1SolidColorBrush> track;
        ctx->CreateSolidColorBrush(theme::track(0.14f * a), &track);
        ctx->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(x0, timelineY - r, x1, timelineY + r), r, r),
            track.Get());

        if (ratio > 0.0005f) {
            ComPtr<ID2D1SolidColorBrush> progress;
            ctx->CreateSolidColorBrush(theme::rgb(m_accent, a), &progress);
            ctx->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(x0, timelineY - r, px, timelineY + r), r, r),
                progress.Get());
        }

        const float knob = std::max(s.hoverBar, s.dragging ? 1.0f : 0.0f);
        if (knob > 0.01f) {
            ComPtr<ID2D1SolidColorBrush> halo;
            ctx->CreateSolidColorBrush(theme::rgb(m_accent, 0.28f * knob * a), &halo);
            ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px, timelineY), 11.0f, 11.0f), halo.Get());

            ComPtr<ID2D1SolidColorBrush> dot;
            ctx->CreateSolidColorBrush(theme::rgb(0xFFFFFF, 0.96f * knob * a), &dot);
            ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px, timelineY), 6.5f, 6.5f), dot.Get());
        }
    }

    // Elapsed / total time.
    {
        const float tx = m_timeX;
        const std::wstring current = formatTime(s.position);
        const std::wstring total = formatTime(s.duration);

        ComPtr<ID2D1SolidColorBrush> text;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.92f * a), &text);
        ctx->DrawTextW(current.c_str(), (UINT32)current.size(), m_fmtSmall.Get(),
                       D2D1::RectF(tx, cy - 12.0f, tx + 120.0f, cy + 12.0f), text.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);

        const float width = textWidth(m_dwrite.Get(), m_fmtSmall.Get(), current);
        const std::wstring tail = L" / " + total;
        ComPtr<ID2D1SolidColorBrush> dim;
        ctx->CreateSolidColorBrush(theme::rgb(theme::textDim, 0.88f * a), &dim);
        ctx->DrawTextW(tail.c_str(), (UINT32)tail.size(), m_fmtSmall.Get(),
                       D2D1::RectF(tx + width, cy - 12.0f, tx + width + 140.0f, cy + 12.0f),
                       dim.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);

        if (!s.decoder.empty()) {
            const float decoderX =
                tx + width + textWidth(m_dwrite.Get(), m_fmtSmall.Get(), tail) + 20.0f;
            ComPtr<ID2D1SolidColorBrush> badge;
            ctx->CreateSolidColorBrush(theme::rgb(theme::textDim, 0.55f * a), &badge);
            ctx->DrawTextW(s.decoder.c_str(), (UINT32)s.decoder.size(), m_fmtSmall.Get(),
                           D2D1::RectF(decoderX, cy - 12.0f, decoderX + 200.0f, cy + 12.0f),
                           badge.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE,
                           DWRITE_MEASURING_MODE_NATURAL);
        }

        if (std::fabs(s.speed - 1.0) > 0.01) {
            const float speedX = tx + width + textWidth(m_dwrite.Get(), m_fmtSmall.Get(), tail) +
                                 20.0f +
                                 (s.decoder.empty()
                                      ? 0.0f
                                      : textWidth(m_dwrite.Get(), m_fmtSmall.Get(), s.decoder) +
                                            14.0f);
            wchar_t buffer[32]{};
            swprintf_s(buffer, 32, L"%.2fx", s.speed);
            ComPtr<ID2D1SolidColorBrush> speedBrush;
            ctx->CreateSolidColorBrush(theme::rgb(m_accentHi, 0.75f * a), &speedBrush);
            ctx->DrawTextW(buffer, (UINT32)wcslen(buffer), m_fmtSmall.Get(),
                           D2D1::RectF(speedX, cy - 12.0f, speedX + 80.0f, cy + 12.0f),
                           speedBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE,
                           DWRITE_MEASURING_MODE_NATURAL);
        }
    }

    // Mute.
    const float muteCx = (m_muteRect.left + m_muteRect.right) * 0.5f;
    {
        ComPtr<ID2D1SolidColorBrush> brush;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, (0.55f + 0.35f * s.hoverMute) * a),
                                   &brush);
        const wchar_t* glyph = (s.muted || s.volume <= 0.5) ? L"\uE74F" : L"\uE767";
        ctx->DrawTextW(glyph, 1, m_fmtIcon.Get(),
                       D2D1::RectF(muteCx - 13.0f, cy - 13.0f, muteCx + 13.0f, cy + 13.0f),
                       brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    }

    // Volume slider.
    {
        const float trackH = 3.0f + 2.0f * s.hoverVolume;
        const float r = trackH * 0.5f;
        const float ratio = s.muted ? 0.0f
                                    : float(std::clamp(s.volume / 100.0, 0.0, 1.0));
        const float vx = m_volumeLeft + (m_volumeRight - m_volumeLeft) * ratio;

        ComPtr<ID2D1SolidColorBrush> track;
        ctx->CreateSolidColorBrush(theme::track(0.14f * a), &track);
        ctx->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(m_volumeLeft, cy - r, m_volumeRight, cy + r), r, r),
            track.Get());

        ComPtr<ID2D1SolidColorBrush> fill;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, (0.62f + 0.3f * s.hoverVolume) * a),
                                   &fill);
        ctx->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(m_volumeLeft, cy - r, vx, cy + r), r, r),
            fill.Get());
    }

    // Settings toggle.
    const float gearCx = (m_settingsButtonRect.left + m_settingsButtonRect.right) * 0.5f;
    {
        ComPtr<ID2D1SolidColorBrush> brush;
        ctx->CreateSolidColorBrush(
            theme::rgb(theme::text, (0.55f + 0.35f * s.hoverSettings) * a), &brush);
        ctx->DrawTextW(L"\uE713", 1, m_fmtIcon.Get(),
                       D2D1::RectF(gearCx - 13.0f, cy - 13.0f, gearCx + 13.0f, cy + 13.0f),
                       brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    }

    // Playlist toggle.
    const float playlistCx = (m_playlistButtonRect.left + m_playlistButtonRect.right) * 0.5f;
    {
        ComPtr<ID2D1SolidColorBrush> brush;
        ctx->CreateSolidColorBrush(
            theme::rgb(theme::text, (0.55f + 0.35f * s.hoverPlaylist) * a), &brush);
        ctx->DrawTextW(L"\uE8FD", 1, m_fmtIcon.Get(),
                       D2D1::RectF(playlistCx - 13.0f, cy - 13.0f, playlistCx + 13.0f, cy + 13.0f),
                       brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    }

    // Fullscreen.
    const float fullCx = (m_fullRect.left + m_fullRect.right) * 0.5f;
    {
        ComPtr<ID2D1SolidColorBrush> brush;
        ctx->CreateSolidColorBrush(
            theme::rgb(theme::text, (0.55f + 0.35f * s.hoverFullscreen) * a), &brush);
        ctx->DrawTextW(L"\uE740", 1, m_fmtIcon.Get(),
                       D2D1::RectF(fullCx - 13.0f, cy - 13.0f, fullCx + 13.0f, cy + 13.0f),
                       brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    }
}

void Ui::drawMenu(ID2D1DeviceContext* ctx, const UiState& s) {
    (void)s;

    ComPtr<ID2D1SolidColorBrush> background;
    ctx->CreateSolidColorBrush(theme::rgb(theme::menu, 0.98f), &background);
    ctx->FillRoundedRectangle(D2D1::RoundedRect(m_menuRect, theme::rMd, theme::rMd),
                              background.Get());

    ComPtr<ID2D1SolidColorBrush> border;
    ctx->CreateSolidColorBrush(theme::border(), &border);
    ctx->DrawRoundedRectangle(D2D1::RoundedRect(m_menuRect, theme::rMd, theme::rMd), border.Get(), 1.0f);

    auto item = [&](const D2D1_RECT_F& rect, const wchar_t* text) {
        ComPtr<ID2D1SolidColorBrush> brush;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.92f), &brush);
        ctx->DrawTextW(text, (UINT32)wcslen(text), m_fmtBody.Get(),
                       D2D1::RectF(rect.left + 14.0f, rect.top, rect.right - 10.0f,
                                   rect.bottom),
                       brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                       DWRITE_MEASURING_MODE_NATURAL);
    };

    item(m_menuPlay, L"播放");
    item(m_menuMoveUp, L"上移");
    item(m_menuMoveDown, L"下移");

    std::wstring removeLabel = L"移除选中";
    if (s.menuSelectionCount > 0) {
        removeLabel += L" (" + std::to_wstring(s.menuSelectionCount) + L")";
    }
    item(m_menuRemove, removeLabel.c_str());

    item(m_menuSelectAll, L"全选");
    item(m_menuClearSelection, L"取消选择");
    item(m_menuReveal, L"在资源管理器中显示");
    item(m_menuClearAll, L"清空播放列表");
}

Hit Ui::hitTest(float x, float y) const {
    auto inside = [](const D2D1_RECT_F& r, float px, float py) {
        return px >= r.left && px <= r.right && py >= r.top && py <= r.bottom;
    };

    if (m_alpha < 0.05f || !m_controlBarVisible) return Hit::None;

    if (inside(m_prevRect, x, y)) return Hit::Prev;
    if (inside(m_backRect, x, y)) return Hit::SeekBack;
    if (inside(m_playRect, x, y)) return Hit::PlayPause;
    if (inside(m_fwdRect, x, y)) return Hit::SeekForward;
    if (inside(m_nextRect, x, y)) return Hit::Next;
    if (inside(m_stopRect, x, y)) return Hit::Stop;
    if (inside(m_timelineRect, x, y)) return Hit::Timeline;
    if (inside(m_settingsButtonRect, x, y)) return Hit::Settings;
    if (inside(m_playlistButtonRect, x, y)) return Hit::Playlist;
    if (inside(m_muteRect, x, y)) return Hit::Mute;
    if (inside(m_volumeRect, x, y)) return Hit::Volume;
    if (inside(m_fullRect, x, y)) return Hit::Fullscreen;
    return Hit::None;
}

int Ui::playlistIndexAt(float x, float y) const {
    if (m_playlistAlpha < 0.05f) return -1;
    if (x < m_playlistPanelRect.left || x > m_playlistPanelRect.right) return -1;
    if (y < m_playlistContentTop || y > m_playlistContentBottom) return -1;

    const float local = y - m_playlistContentTop + m_playlistScroll;
    if (local < 0.0f) return -1;
    return int(local / kPlaylistRowHeight);
}

float Ui::playlistMaxScroll(int count) const {
    const float view = m_playlistContentBottom - m_playlistContentTop;
    const float total = float(count) * kPlaylistRowHeight;
    return std::max(0.0f, total - view);
}

float Ui::scrollForIndex(int index, int count) const {
    if (count <= 0 || index < 0) return 0.0f;
    index = std::clamp(index, 0, count - 1);
    const float view = m_playlistContentBottom - m_playlistContentTop;
    const float target =
        float(index) * kPlaylistRowHeight - view * 0.5f + kPlaylistRowHeight * 0.5f;
    return std::clamp(target, 0.0f, playlistMaxScroll(count));
}

int Ui::playlistDropIndex(float y, int count) const {
    if (count <= 0) return -1;
    const float local = y - m_playlistContentTop + m_playlistScroll;
    const int index = int(std::floor(local / kPlaylistRowHeight + 0.5f));
    return std::clamp(index, 0, count);
}

TitleButton Ui::titleButtonAt(float x, float y) const {
    if (!m_titleBarVisible) return TitleButton::None;

    auto inside = [](const D2D1_RECT_F& r, float px, float py) {
        return px >= r.left && px <= r.right && py >= r.top && py <= r.bottom;
    };

    if (inside(m_titleCloseRect, x, y)) return TitleButton::Close;
    if (inside(m_titleMaxRect, x, y)) return TitleButton::Maximize;
    if (inside(m_titleMinRect, x, y)) return TitleButton::Minimize;
    return TitleButton::None;
}

SettingsAction Ui::settingsHit(float x, float y) const {
    if (m_settingsAlpha < 0.05f) return SettingsAction::None;

    auto inside = [](const D2D1_RECT_F& r, float px, float py) {
        return px >= r.left && px <= r.right && py >= r.top && py <= r.bottom;
    };

    if (inside(m_settingsClose, x, y)) return SettingsAction::Close;
    if (inside(m_settingsFontDown, x, y)) return SettingsAction::FontDown;
    if (inside(m_settingsFontUp, x, y)) return SettingsAction::FontUp;
    if (inside(m_settingsFontFamily, x, y)) return SettingsAction::FontFamily;
    if (inside(m_settingsColor, x, y)) return SettingsAction::Color;
    if (inside(m_settingsBackground, x, y)) return SettingsAction::Background;
    if (inside(m_settingsBorder, x, y)) return SettingsAction::Border;
    if (inside(m_settingsResume, x, y)) return SettingsAction::Resume;
    if (inside(m_settingsHdr, x, y)) return SettingsAction::Hdr;
    if (inside(m_settingsAssociation, x, y)) return SettingsAction::Association;
    if (inside(m_settingsDecoder, x, y)) return SettingsAction::Decoder;
    if (inside(m_settingsAudioDevice, x, y)) return SettingsAction::AudioDevice;
    if (inside(m_settingsAudioTrack, x, y)) return SettingsAction::AudioTrack;
    if (inside(m_settingsSubtitleTrack, x, y)) return SettingsAction::SubtitleTrack;
    if (inside(m_settingsChannel, x, y)) return SettingsAction::Channel;
    return SettingsAction::None;
}

bool Ui::settingsContains(float x, float y) const {
    if (m_settingsAlpha < 0.05f) return false;
    return x >= m_settingsRect.left && x <= m_settingsRect.right &&
           y >= m_settingsRect.top && y <= m_settingsRect.bottom;
}

D2D1_RECT_F Ui::settingsControlRect(SettingsAction action) const {
    switch (action) {
        case SettingsAction::Decoder:
            return m_settingsDecoder;
        case SettingsAction::AudioDevice:
            return m_settingsAudioDevice;
        case SettingsAction::AudioTrack:
            return m_settingsAudioTrack;
        case SettingsAction::SubtitleTrack:
            return m_settingsSubtitleTrack;
        case SettingsAction::Channel:
            return m_settingsChannel;
        case SettingsAction::FontFamily:
            return m_settingsFontFamily;
        default:
            return D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    }
}

MenuAction Ui::menuHit(float x, float y) const {
    auto inside = [](const D2D1_RECT_F& r, float px, float py) {
        return px >= r.left && px <= r.right && py >= r.top && py <= r.bottom;
    };

    if (inside(m_menuPlay, x, y)) return MenuAction::Play;
    if (inside(m_menuMoveUp, x, y)) return MenuAction::MoveUp;
    if (inside(m_menuMoveDown, x, y)) return MenuAction::MoveDown;
    if (inside(m_menuRemove, x, y)) return MenuAction::Remove;
    if (inside(m_menuSelectAll, x, y)) return MenuAction::SelectAll;
    if (inside(m_menuClearSelection, x, y)) return MenuAction::ClearSelection;
    if (inside(m_menuReveal, x, y)) return MenuAction::Reveal;
    if (inside(m_menuClearAll, x, y)) return MenuAction::ClearAll;
    return MenuAction::None;
}

bool Ui::menuContains(float x, float y) const {
    return x >= m_menuRect.left && x <= m_menuRect.right && y >= m_menuRect.top &&
           y <= m_menuRect.bottom;
}

bool Ui::dockSplitterAt(float x, float y) const {
    if (m_playlistAlpha < 0.5f) return false;
    if (y < m_playlistPanelRect.top || y > m_playlistPanelRect.bottom) return false;
    return std::fabs(x - m_contentRight) <= 6.0f;
}

bool Ui::playlistContains(float x, float y) const {
    if (m_playlistAlpha < 0.5f) return false;
    return x >= m_playlistPanelRect.left && x <= m_playlistPanelRect.right &&
           y >= m_playlistPanelRect.top && y <= m_playlistPanelRect.bottom;
}

float Ui::timelineRatio(float x) const {
    const float span = m_timelineRect.right - m_timelineRect.left;
    if (span < 1.0f) return 0.0f;
    return std::clamp((x - m_timelineRect.left) / span, 0.0f, 1.0f);
}

float Ui::volumeRatio(float x) const {
    const float span = m_volumeRight - m_volumeLeft;
    if (span < 1.0f) return 0.0f;
    return std::clamp((x - m_volumeLeft) / span, 0.0f, 1.0f);
}

bool Ui::contextContains(float x, float y) const {
    return contextLevelAt(x, y) >= 0;
}

int Ui::contextLevelAt(float x, float y) const {
    // Later levels are drawn on top of earlier ones and may legitimately
    // overlap them in tight windows, so the topmost hit wins.
    for (int level = int(m_contextLevels.size()) - 1; level >= 0; --level) {
        const D2D1_RECT_F& rect = m_contextLevels[size_t(level)].rect;
        if (x >= rect.left && x <= rect.right && y >= rect.top && y <= rect.bottom) {
            return level;
        }
    }
    return -1;
}

int Ui::contextItemAt(int level, float x, float y) const {
    if (level < 0 || level >= int(m_contextLevels.size())) return -1;

    const auto& items = m_contextLevels[size_t(level)].items;
    for (int i = 0; i < int(items.size()); ++i) {
        const D2D1_RECT_F& rect = items[size_t(i)];
        if (x >= rect.left && x <= rect.right && y >= rect.top && y <= rect.bottom) {
            return i;
        }
    }
    return -1;
}

// Draw every level of the context menu and cache its geometry for hit testing.
// Layout rules: level 0 appears at the click point, each submenu opens beside
// its parent row (flipping left when it would leave the window), the whole
// root shrinks its row height when needed to fit vertically.
void Ui::drawContextMenu(ID2D1DeviceContext* ctx, const UiState& s) {
    if (s.contextItems.empty()) return;

    const float padding = 6.0f;
    const float checkGutter = 26.0f;
    const float separatorHeight = 8.0f;

    m_contextLevels.clear();

    // The chain of panels to draw: level 0 is the root list, every follow-up
    // level comes from the item opened at the previous level.
    std::vector<const std::vector<ContextMenuItem>*> lists;
    lists.push_back(&s.contextItems);
    for (int i = 0; i < int(s.contextPath.size()); ++i) {
        const std::vector<ContextMenuItem>* list = lists.back();
        const int index = s.contextPath[size_t(i)];
        if (index < 0 || index >= int(list->size())) break;
        const ContextMenuItem& item = (*list)[size_t(index)];
        if (!item.hasChildren()) break;
        lists.push_back(&item.children);
    }
    const int panels = int(lists.size());

    // Width grows with the longest label plus its trailing arrow / shortcut,
    // capped so a single very long entry cannot push the menu off screen.
    auto panelWidth = [&](const std::vector<ContextMenuItem>& items) {
        float width = 210.0f;
        for (const auto& item : items) {
            float trailing = 0.0f;
            if (item.hasChildren()) {
                trailing = 26.0f;
            } else if (!item.shortcut.empty()) {
                trailing = textWidth(m_dwrite.Get(), m_fmtRight.Get(), item.shortcut) + 22.0f;
            }
            const float needed = padding * 2.0f + checkGutter +
                                 textWidth(m_dwrite.Get(), m_fmtBody.Get(), item.label) +
                                 trailing;
            width = std::max(width, needed);
        }
        return std::min(width, 480.0f);
    };

    auto panelHeight = [&](const std::vector<ContextMenuItem>& items, float itemH) {
        float height = padding * 2.0f;
        for (const auto& item : items) {
            height += itemH;
            if (item.separatorBefore) height += separatorHeight;
        }
        return height;
    };

    // Shrink the row height when the whole menu would not fit vertically; the
    // root menu is the tallest one, submenus keep the 32 DIP rhythm.
    auto itemHeightFor = [&](const std::vector<ContextMenuItem>& items) {
        int separators = 0;
        for (const auto& item : items) {
            if (item.separatorBefore) ++separators;
        }
        const float available = (m_bounds.bottom - m_bounds.top) - 8.0f;
        const float usable =
            available - padding * 2.0f - float(separators) * separatorHeight;
        const float height = usable / float(std::max<size_t>(1, items.size()));
        return std::clamp(height, 18.0f, 32.0f);
    };

    auto drawPanel = [&](const D2D1_RECT_F& rect) {
        ComPtr<ID2D1SolidColorBrush> background;
        ctx->CreateSolidColorBrush(theme::rgb(theme::menu, 0.98f), &background);
        ctx->FillRoundedRectangle(D2D1::RoundedRect(rect, theme::rMd, theme::rMd), background.Get());

        ComPtr<ID2D1SolidColorBrush> border;
        ctx->CreateSolidColorBrush(theme::border(), &border);
        ctx->DrawRoundedRectangle(D2D1::RoundedRect(rect, theme::rMd, theme::rMd), border.Get(), 1.0f);
    };

    auto drawItem = [&](const D2D1_RECT_F& rect, const ContextMenuItem& item, bool hovered) {
        if (hovered && item.enabled) {
            ComPtr<ID2D1SolidColorBrush> highlight;
            ctx->CreateSolidColorBrush(theme::border(0.08f * s.contextHoverF), &highlight);
            ctx->FillRoundedRectangle(D2D1::RoundedRect(rect, theme::rSm, theme::rSm), highlight.Get());
        }

        if (item.checked) {
            ComPtr<ID2D1SolidColorBrush> check;
            ctx->CreateSolidColorBrush(theme::rgb(m_accentHi, 0.95f), &check);
            ctx->DrawTextW(L"\uE73E", 1, m_fmtIconSmall.Get(),
                           D2D1::RectF(rect.left + 4.0f, rect.top, rect.left + 22.0f,
                                       rect.bottom),
                           check.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE,
                           DWRITE_MEASURING_MODE_NATURAL);
        }

        float trailing = 0.0f;
        if (item.hasChildren()) {
            trailing = 26.0f;
        } else if (!item.shortcut.empty()) {
            trailing = textWidth(m_dwrite.Get(), m_fmtRight.Get(), item.shortcut) + 22.0f;
        }

        ComPtr<ID2D1SolidColorBrush> text;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, item.enabled ? 0.92f : 0.50f),
                                   &text);
        ctx->DrawTextW(item.label.c_str(), (UINT32)item.label.size(), m_fmtBody.Get(),
                       D2D1::RectF(rect.left + checkGutter, rect.top,
                                   rect.right - trailing, rect.bottom),
                       text.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                       DWRITE_MEASURING_MODE_NATURAL);

        if (item.hasChildren()) {
            ComPtr<ID2D1SolidColorBrush> arrow;
            ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.55f), &arrow);
            ctx->DrawTextW(L"\uE76C", 1, m_fmtIconSmall.Get(),
                           D2D1::RectF(rect.right - 24.0f, rect.top, rect.right - 4.0f,
                                       rect.bottom),
                           arrow.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE,
                           DWRITE_MEASURING_MODE_NATURAL);
        } else if (!item.shortcut.empty()) {
            ComPtr<ID2D1SolidColorBrush> hint;
            ctx->CreateSolidColorBrush(theme::rgb(theme::textDim, 0.78f), &hint);
            ctx->DrawTextW(item.shortcut.c_str(), (UINT32)item.shortcut.size(),
                           m_fmtRight.Get(),
                           D2D1::RectF(rect.left, rect.top, rect.right - 8.0f, rect.bottom),
                           hint.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                           DWRITE_MEASURING_MODE_NATURAL);
        }
    };

    for (int level = 0; level < panels; ++level) {
        const std::vector<ContextMenuItem>& items = *lists[size_t(level)];
        const float width = panelWidth(items);
        const float itemH = itemHeightFor(items);
        const float height = panelHeight(items, itemH);

        float x = 0.0f;
        float y = 0.0f;
        if (level == 0) {
            x = s.contextX;
            y = s.contextY;
        } else {
            // Open to the right of the parent row; when that would cross the
            // window edge, flip to the left side. In narrow windows the panels
            // may overlap older levels, which is fine because the topmost
            // level wins hit testing.
            const auto& parent = m_contextLevels[size_t(level - 1)];
            const int parentIndex = s.contextPath[size_t(level - 1)];
            if (parentIndex < 0 || parentIndex >= int(parent.items.size())) break;
            x = parent.rect.right - 4.0f;
            if (x + width > m_bounds.right) {
                x = parent.rect.left - width + 4.0f;
            }
            y = parent.items[size_t(parentIndex)].top;
        }

        const float minX = m_bounds.left + 2.0f;
        const float maxX = std::max(minX, m_bounds.right - width - 2.0f);
        x = std::clamp(x, minX, maxX);

        // Keep the panel fully inside the window. If it is taller than the
        // client area the clamp collapses to the top edge and content is
        // clipped at the bottom rather than jumping off screen.
        const float minY = m_bounds.top + 2.0f;
        const float maxY = std::max(minY, m_bounds.bottom - height - 2.0f);
        y = std::clamp(y, minY, maxY);

        ContextLevel layout;
        layout.rect = D2D1::RectF(x, y, x + width, y + height);
        m_contextLevels.push_back(layout);

        drawPanel(m_contextLevels.back().rect);

        const int highlight =
            level < int(s.contextPath.size()) ? s.contextPath[size_t(level)] : -1;

        float cursor = y + padding;
        for (int i = 0; i < int(items.size()); ++i) {
            const ContextMenuItem& item = items[size_t(i)];

            if (item.separatorBefore) {
                ComPtr<ID2D1SolidColorBrush> line;
                ctx->CreateSolidColorBrush(theme::border(0.08f), &line);
                ctx->FillRectangle(
                    D2D1::RectF(x + 12.0f, cursor + 4.0f, x + width - 12.0f, cursor + 5.0f),
                    line.Get());
                cursor += separatorHeight;
            }

            const D2D1_RECT_F rect = D2D1::RectF(x + padding, cursor, x + width - padding,
                                                 cursor + itemH);
            m_contextLevels.back().items.push_back(rect);
            drawItem(rect, item, i == highlight);
            cursor += itemH;
        }
    }
}

// Modal card used by both "属性" and "关于": dim the frame, then draw a
// title, a label/value table and an optional footer hint. Width follows the
// longest row so long paths do not get truncated unless they exceed the cap.
void Ui::drawInfo(ID2D1DeviceContext* ctx, const UiState& s) {
    const float padding = 28.0f;
    const float rowHeight = 26.0f;

    float labelWidth = 90.0f;
    float valueWidth = 260.0f;
    for (const auto& [label, value] : s.infoRows) {
        labelWidth = std::max(labelWidth, textWidth(m_dwrite.Get(), m_fmtSmall.Get(), label));
        valueWidth = std::max(valueWidth, textWidth(m_dwrite.Get(), m_fmtSmall.Get(), value));
    }
    valueWidth = std::min(valueWidth, 520.0f);

    float width = labelWidth + valueWidth + padding * 2.0f + 24.0f;
    float height = padding * 2.0f + 46.0f + rowHeight * float(s.infoRows.size()) +
                   (s.infoHint.empty() ? 0.0f : 30.0f);

    // Keep the card fully inside the frame on small / high-DPI windows.
    const float maxW = (m_bounds.right - m_bounds.left) - 2.0f * theme::padLg;
    const float maxH = (m_bounds.bottom - m_bounds.top) - 2.0f * theme::padLg;
    width = std::max(theme::padXxl, std::min(width, maxW));
    height = std::max(theme::rowLg, std::min(height, maxH));

    const float cx = (m_bounds.left + m_bounds.right) * 0.5f;
    const float cy = (m_bounds.top + m_bounds.bottom) * 0.5f;
    const D2D1_RECT_F card =
        D2D1::RectF(cx - width * 0.5f, cy - height * 0.5f, cx + width * 0.5f,
                    cy + height * 0.5f);

    ComPtr<ID2D1SolidColorBrush> dim;
    ctx->CreateSolidColorBrush(theme::overlay(), &dim);
    ctx->FillRectangle(m_bounds, dim.Get());

    ComPtr<ID2D1SolidColorBrush> background;
    ctx->CreateSolidColorBrush(theme::rgb(theme::card, 0.98f), &background);
    ctx->FillRoundedRectangle(D2D1::RoundedRect(card, theme::rLg, theme::rLg), background.Get());

    ComPtr<ID2D1SolidColorBrush> border;
    ctx->CreateSolidColorBrush(theme::border(0.08f), &border);
    ctx->DrawRoundedRectangle(D2D1::RoundedRect(card, theme::rLg, theme::rLg), border.Get(), 1.0f);

    ComPtr<ID2D1SolidColorBrush> title;
    ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.96f), &title);
    ctx->DrawTextW(s.infoTitle.c_str(), (UINT32)s.infoTitle.size(), m_fmtHeader.Get(),
                   D2D1::RectF(card.left + padding, card.top + 16.0f,
                               card.right - padding, card.top + 52.0f),
                   title.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                   DWRITE_MEASURING_MODE_NATURAL);

    ComPtr<ID2D1SolidColorBrush> accentLine;
    ctx->CreateSolidColorBrush(theme::rgb(m_accent, 0.85f), &accentLine);
    ctx->FillRoundedRectangle(
        D2D1::RoundedRect(
            D2D1::RectF(card.left + padding, card.top + 58.0f, card.left + padding + 44.0f,
                        card.top + 61.0f),
            1.5f, 1.5f),
        accentLine.Get());

    float rowY = card.top + 70.0f;
    for (const auto& [label, value] : s.infoRows) {
        ComPtr<ID2D1SolidColorBrush> key;
        ctx->CreateSolidColorBrush(theme::rgb(theme::textDim, 0.92f), &key);
        ctx->DrawTextW(label.c_str(), (UINT32)label.size(), m_fmtSmall.Get(),
                       D2D1::RectF(card.left + padding, rowY, card.left + padding + labelWidth,
                                   rowY + rowHeight),
                       key.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                       DWRITE_MEASURING_MODE_NATURAL);

        ComPtr<ID2D1SolidColorBrush> text;
        ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.92f), &text);
        ctx->DrawTextW(value.c_str(), (UINT32)value.size(), m_fmtSmall.Get(),
                       D2D1::RectF(card.left + padding + labelWidth + 24.0f, rowY,
                                   card.right - padding, rowY + rowHeight),
                       text.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                       DWRITE_MEASURING_MODE_NATURAL);
        rowY += rowHeight;
    }

    if (!s.infoHint.empty()) {
        ComPtr<ID2D1SolidColorBrush> hint;
        ctx->CreateSolidColorBrush(theme::rgb(theme::textDim, 0.72f), &hint);
        ctx->DrawTextW(s.infoHint.c_str(), (UINT32)s.infoHint.size(), m_fmtSmall.Get(),
                       D2D1::RectF(card.left + padding, rowY + 4.0f, card.right - padding,
                                   rowY + 30.0f),
                       hint.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                       DWRITE_MEASURING_MODE_NATURAL);
    }
}

void Ui::drawTooltip(ID2D1DeviceContext* ctx, const UiState& s) {
    if (!s.showTooltip || s.tooltipText.empty()) return;

    const float labelWidth = textWidth(m_dwrite.Get(), m_fmtSmall.Get(), s.tooltipText);
    float shortcutWidth = 0.0f;
    if (!s.tooltipShortcut.empty()) {
        shortcutWidth = textWidth(m_dwrite.Get(), m_fmtSmall.Get(), s.tooltipShortcut) + 16.0f;
    }

    const float width =
        12.0f + labelWidth + (shortcutWidth > 0.0f ? shortcutWidth + 12.0f : 0.0f) + 12.0f;
    const float height = 30.0f;

    float x = s.tooltipX - width * 0.5f;
    float y = s.tooltipY - height;
    x = std::clamp(x, m_bounds.left + 6.0f, m_bounds.right - width - 6.0f);
    y = std::clamp(y, m_bounds.top + 6.0f, m_bounds.bottom - height - 6.0f);

    const D2D1_RECT_F rect = D2D1::RectF(x, y, x + width, y + height);
    ComPtr<ID2D1SolidColorBrush> background;
    ctx->CreateSolidColorBrush(theme::rgb(theme::cardAlt, 0.97f), &background);
    ctx->FillRoundedRectangle(D2D1::RoundedRect(rect, theme::rSm, theme::rSm), background.Get());

    ComPtr<ID2D1SolidColorBrush> border;
    ctx->CreateSolidColorBrush(theme::border(), &border);
    ctx->DrawRoundedRectangle(D2D1::RoundedRect(rect, theme::rSm, theme::rSm), border.Get(), 1.0f);

    ComPtr<ID2D1SolidColorBrush> text;
    ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.92f), &text);
    ctx->DrawTextW(s.tooltipText.c_str(), (UINT32)s.tooltipText.size(), m_fmtSmall.Get(),
                   D2D1::RectF(x + 12.0f, y, x + 12.0f + labelWidth + 2.0f, y + height),
                   text.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);

    if (shortcutWidth > 0.0f) {
        const float keyX = x + width - 12.0f - shortcutWidth;
        const D2D1_RECT_F key =
            D2D1::RectF(keyX, y + 5.0f, keyX + shortcutWidth, y + height - 5.0f);

        ComPtr<ID2D1SolidColorBrush> keyBackground;
        ctx->CreateSolidColorBrush(theme::hoverFill(), &keyBackground);
        ctx->FillRoundedRectangle(D2D1::RoundedRect(key, theme::rKey, theme::rKey),
                                  keyBackground.Get());

        ComPtr<ID2D1SolidColorBrush> keyText;
        ctx->CreateSolidColorBrush(theme::rgb(0xFFFFFF, 0.72f), &keyText);
        ctx->DrawTextW(s.tooltipShortcut.c_str(), (UINT32)s.tooltipShortcut.size(),
                       m_fmtHint.Get(), key, keyText.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE,
                       DWRITE_MEASURING_MODE_NATURAL);
    }
}

void Ui::drawToast(ID2D1DeviceContext* ctx, const UiState& s) {
    if (s.toastAlpha <= 0.01f || s.toastText.empty()) return;

    const float a = s.toastAlpha;
    const float width = textWidth(m_dwrite.Get(), m_fmtHint.Get(), s.toastText) + 36.0f;
    const float height = 36.0f;
    const float x = (m_bounds.left + m_bounds.right - width) * 0.5f;
    const float y = m_barTop - height - 20.0f;

    const D2D1_RECT_F rect = D2D1::RectF(x, y, x + width, y + height);
    ComPtr<ID2D1SolidColorBrush> background;
    ctx->CreateSolidColorBrush(theme::rgb(theme::cardAlt, 0.94f * a), &background);
    ctx->FillRoundedRectangle(D2D1::RoundedRect(rect, theme::rMd, theme::rMd), background.Get());

    ComPtr<ID2D1SolidColorBrush> border;
    ctx->CreateSolidColorBrush(theme::border(0.10f * a), &border);
    ctx->DrawRoundedRectangle(D2D1::RoundedRect(rect, theme::rMd, theme::rMd), border.Get(), 1.0f);

    ComPtr<ID2D1SolidColorBrush> text;
    ctx->CreateSolidColorBrush(theme::rgb(theme::text, 0.94f * a), &text);
    ctx->DrawTextW(s.toastText.c_str(), (UINT32)s.toastText.size(), m_fmtHint.Get(), rect,
                   text.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                   DWRITE_MEASURING_MODE_NATURAL);
}
