#include "Ui.h"
#include "Icons.h"
#include "Theme.h"
#include "core/Strings.h"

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

std::wstring formatTime(double seconds) {
    if (!(seconds > 0.0)) seconds = 0.0;
    const int total = (int)std::floor(seconds + 0.5);
    const int hh = total / 3600;
    const int mm = (total % 3600) / 60;
    const int ss = total % 60;

    wchar_t buffer[32]{};
    if (hh > 0) {
        std::swprintf(buffer, 32, L"%d:%02d:%02d", hh, mm, ss);
    } else {
        std::swprintf(buffer, 32, L"%02d:%02d", mm, ss);
    }
    return buffer;
}

}  // namespace

void Ui::init(gfx::Painter& painter) {
    m_painter = &painter;

    auto make = [&](const wchar_t* family, gfx::FontWeight weight, float size,
                    gfx::TextAlign align, std::unique_ptr<gfx::TextFormat>& out) {
        out = m_painter->createTextFormat(family, weight, size);
        if (out) out->setAlignment(align);
    };

    const wchar_t* ui = uiFontFamily();
    make(ui, gfx::FontWeight::Normal, theme::fsBody, gfx::TextAlign::Left, m_fmtBody);
    make(ui, gfx::FontWeight::Normal, theme::fsSmall, gfx::TextAlign::Left, m_fmtSmall);
    make(ui::kIconFontFamily, gfx::FontWeight::Normal, theme::fsIcon, gfx::TextAlign::Center, m_fmtIcon);
    make(ui::kIconFontFamily, gfx::FontWeight::Normal, theme::fsIconSmall, gfx::TextAlign::Center, m_fmtIconSmall);
    make(ui::kIconFontFamily, gfx::FontWeight::Normal, theme::fsIconTiny, gfx::TextAlign::Center, m_fmtIconTiny);
    make(ui, gfx::FontWeight::SemiBold, theme::fsTitle, gfx::TextAlign::Center, m_fmtTitle);
    make(L"Palatino Linotype", gfx::FontWeight::Bold, theme::fsBrand,
         gfx::TextAlign::Center, m_fmtBrand);
    make(ui, gfx::FontWeight::Normal, theme::fsHero, gfx::TextAlign::Center, m_fmtHero);
    make(ui, gfx::FontWeight::Normal, theme::fsHint, gfx::TextAlign::Center, m_fmtHint);
    make(ui, gfx::FontWeight::SemiBold, theme::fsHeader, gfx::TextAlign::Left, m_fmtHeader);
    make(ui, gfx::FontWeight::Normal, theme::fsCaption, gfx::TextAlign::Right, m_fmtRight);
}

void Ui::layout(const UiState& s, gfx::Rect bounds) {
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
        return ui::RectF(cx - btnW * 0.5f, btnY, cx + btnW * 0.5f, btnY + btnH);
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

    m_timelineRect = ui::RectF(bounds.left + kPad, m_barTop + 6.0f,
                                 m_contentRight - kPad, m_barTop + 32.0f);

    const float playCy = m_centerY;
    const float step = 36.0f;
    const float start = bounds.left + kPad + 16.0f;
    auto centerX = [&](int index) { return start + float(index) * step; };
    auto transportRect = [&](int index, float radius) {
        const float cx = centerX(index);
        return ui::RectF(cx - radius - 6.0f, playCy - radius - 6.0f,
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
    m_fullRect = ui::RectF(fullCx - 18.0f, playCy - 18.0f, fullCx + 18.0f, playCy + 18.0f);

    const float playlistCx = fullCx - 46.0f;
    m_playlistButtonRect =
        ui::RectF(playlistCx - 16.0f, playCy - 16.0f, playlistCx + 16.0f, playCy + 16.0f);

    const float muteCx = fullCx - 92.0f;
    m_muteRect = ui::RectF(muteCx - 16.0f, playCy - 16.0f, muteCx + 16.0f, playCy + 16.0f);

    m_volumeRight = muteCx - 26.0f;
    m_volumeLeft = m_volumeRight - 78.0f;
    m_volumeRect = ui::RectF(m_volumeLeft - 8.0f, playCy - 16.0f,
                               m_volumeRight + 8.0f, playCy + 16.0f);

    const float gearCx = m_volumeLeft - 34.0f;
    m_settingsButtonRect =
        ui::RectF(gearCx - 16.0f, playCy - 16.0f, gearCx + 16.0f, playCy + 16.0f);

    const float panelTop = bounds.top + (s.fullscreen ? 0.0f : m_titleBarHeight);
    m_playlistPanelRect = ui::RectF(m_contentRight, panelTop, bounds.right,
                                      bounds.bottom);
    m_playlistContentTop = panelTop + 54.0f;
    m_playlistContentBottom = bounds.bottom - 16.0f;

    // Settings card: two columns. Subtitle style stays on the left; playback
    // choices added later live on the right.
    const float cardWidth = std::min(700.0f, w - 2.0f * theme::padXxl);
    const float cardHeight = std::min(540.0f, h - 2.0f * theme::padXxl);
    const float cardCx = (bounds.left + bounds.right) * 0.5f;
    const float cardCy = (bounds.top + bounds.bottom) * 0.5f;
    m_settingsRect = ui::RectF(cardCx - cardWidth * 0.5f, cardCy - cardHeight * 0.5f,
                                 cardCx + cardWidth * 0.5f, cardCy + cardHeight * 0.5f);

    const float rowHeight = 52.0f;
    const float leftRight = cardCx - 20.0f;
    const float rightRight = m_settingsRect.right - 30.0f;
    const float rightLeft = rightRight - 200.0f;

    float rowY = m_settingsRect.top + 82.0f;
    m_settingsFontDown = ui::RectF(leftRight - 150.0f, rowY + 10.0f, leftRight - 118.0f,
                                     rowY + 42.0f);
    m_settingsFontUp = ui::RectF(leftRight - 48.0f, rowY + 10.0f, leftRight - 16.0f,
                                   rowY + 42.0f);
    rowY += rowHeight;
    m_settingsFontFamily = ui::RectF(leftRight - 170.0f, rowY + 8.0f, leftRight,
                                       rowY + 44.0f);
    rowY += rowHeight;
    m_settingsColor = ui::RectF(leftRight - 46.0f, rowY + 10.0f, leftRight - 20.0f,
                                  rowY + 36.0f);
    rowY += rowHeight;
    m_settingsBackground = ui::RectF(leftRight - 56.0f, rowY + 11.0f, leftRight,
                                       rowY + 39.0f);
    rowY += rowHeight;
    m_settingsBorder = ui::RectF(leftRight - 56.0f, rowY + 11.0f, leftRight, rowY + 39.0f);
    rowY += rowHeight;
    m_settingsResume = ui::RectF(leftRight - 56.0f, rowY + 11.0f, leftRight, rowY + 39.0f);
    rowY += rowHeight;
    m_settingsHdr = ui::RectF(leftRight - 56.0f, rowY + 11.0f, leftRight, rowY + 39.0f);
    rowY += rowHeight;
    m_settingsAssociation = ui::RectF(leftRight - 136.0f, rowY + 6.0f, leftRight,
                                        rowY + 44.0f);

    // Right column: playback pills, one row each.
    float playY = m_settingsRect.top + 82.0f;
    m_settingsDecoder = ui::RectF(rightLeft, playY + 8.0f, rightRight, playY + 44.0f);
    playY += rowHeight;
    m_settingsAudioDevice = ui::RectF(rightLeft, playY + 8.0f, rightRight, playY + 44.0f);
    playY += rowHeight;
    m_settingsAudioTrack = ui::RectF(rightLeft, playY + 8.0f, rightRight, playY + 44.0f);
    playY += rowHeight;
    m_settingsSubtitleTrack = ui::RectF(rightLeft, playY + 8.0f, rightRight, playY + 44.0f);
    playY += rowHeight;
    m_settingsChannel = ui::RectF(rightLeft, playY + 8.0f, rightRight, playY + 44.0f);
    playY += rowHeight;
    // Window section below the playback pills.
    m_settingsAlwaysOnTop = ui::RectF(rightRight - 56.0f, playY + 34.0f, rightRight,
                                      playY + 62.0f);

    m_settingsClose = ui::RectF(m_settingsRect.right - 52.0f, m_settingsRect.top + 16.0f,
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

    m_menuRect = ui::RectF(menuX, menuY, menuX + menuWidth, menuY + menuHeight);
    m_menuPlay = ui::RectF(menuX + menuPadding, menuY + menuPadding,
                             menuX + menuWidth - menuPadding, menuY + menuPadding + itemHeight);
    m_menuMoveUp = ui::RectF(menuX + menuPadding, m_menuPlay.bottom,
                               menuX + menuWidth - menuPadding, m_menuPlay.bottom + itemHeight);
    m_menuMoveDown = ui::RectF(menuX + menuPadding, m_menuMoveUp.bottom,
                                 menuX + menuWidth - menuPadding,
                                 m_menuMoveUp.bottom + itemHeight);
    m_menuRemove = ui::RectF(menuX + menuPadding, m_menuMoveDown.bottom,
                               menuX + menuWidth - menuPadding,
                               m_menuMoveDown.bottom + itemHeight);
    m_menuSelectAll = ui::RectF(menuX + menuPadding, m_menuRemove.bottom,
                                  menuX + menuWidth - menuPadding,
                                  m_menuRemove.bottom + itemHeight);
    m_menuClearSelection = ui::RectF(menuX + menuPadding, m_menuSelectAll.bottom,
                                       menuX + menuWidth - menuPadding,
                                       m_menuSelectAll.bottom + itemHeight);
    m_menuReveal = ui::RectF(menuX + menuPadding, m_menuClearSelection.bottom,
                               menuX + menuWidth - menuPadding,
                               m_menuClearSelection.bottom + itemHeight);
    m_menuClearAll = ui::RectF(menuX + menuPadding, m_menuReveal.bottom,
                                 menuX + menuWidth - menuPadding,
                                 m_menuReveal.bottom + itemHeight);

    (void)w;
}

bool UiState::equalsForRedraw(const UiState& o, bool backdropAnimated) const {
#define ZURA_SAME(field) \
    if (!((field) == (o.field))) return false
    ZURA_SAME(hasMedia);
    ZURA_SAME(playing);
    const bool barVisible = showControlBar && controlsAlpha > 0.01f;
    const bool otherBarVisible = o.showControlBar && o.controlsAlpha > 0.01f;
    if (barVisible || otherBarVisible) {
        ZURA_SAME(position);
        ZURA_SAME(chapters);
    }
    ZURA_SAME(duration);
    ZURA_SAME(volume);
    ZURA_SAME(muted);
    ZURA_SAME(speed);
    ZURA_SAME(title);
    ZURA_SAME(decoder);
    ZURA_SAME(hoverPlay);
    ZURA_SAME(hoverBar);
    ZURA_SAME(hoverVolume);
    ZURA_SAME(hoverMute);
    ZURA_SAME(hoverFullscreen);
    ZURA_SAME(hoverPlaylist);
    ZURA_SAME(hoverSettings);
    ZURA_SAME(transportHover);
    ZURA_SAME(dragging);
    ZURA_SAME(controlsAlpha);
    if (backdropAnimated) ZURA_SAME(time);
    ZURA_SAME(fullscreen);
    ZURA_SAME(maximized);
    ZURA_SAME(hoverMinimize);
    ZURA_SAME(hoverMaximize);
    ZURA_SAME(hoverClose);
    ZURA_SAME(showPlaylist);
    ZURA_SAME(playlistAlpha);
    ZURA_SAME(dockWidth);
    // Playlist contents (and its hover easing) are only rasterized while the
    // dock is visible. Playback progress keeps ticking in the state while the
    // playlist is closed, so ignore these fields then.
    const bool playlistVisible = playlistAlpha > 0.01f || o.playlistAlpha > 0.01f;
    if (playlistVisible) {
        ZURA_SAME(playlist);
        ZURA_SAME(playlistIndex);
        ZURA_SAME(playlistHover);
        ZURA_SAME(playlistScroll);
        ZURA_SAME(playlistHoverF);
        ZURA_SAME(playlistDragRow);
        ZURA_SAME(playlistDropRow);
        ZURA_SAME(playlistSelected);
        ZURA_SAME(playlistDurations);
        ZURA_SAME(playlistProgress);
    }
    ZURA_SAME(showSettings);
    ZURA_SAME(settingsAlpha);
    ZURA_SAME(subFontSize);
    ZURA_SAME(subFont);
    ZURA_SAME(subColor);
    ZURA_SAME(subBackground);
    ZURA_SAME(subBorder);
    ZURA_SAME(resumeEnabled);
    ZURA_SAME(hdrEnabled);
    ZURA_SAME(hdrAvailable);
    ZURA_SAME(alwaysOnTop);
    ZURA_SAME(associationRegistered);
    ZURA_SAME(decoderMode);
    ZURA_SAME(audioDeviceLabel);
    ZURA_SAME(audioTrackLabel);
    ZURA_SAME(subtitleTrackLabel);
    ZURA_SAME(channelMode);
    ZURA_SAME(settingsHover);
    ZURA_SAME(settingsHoverF);
    ZURA_SAME(contextHoverF);
    ZURA_SAME(showMenu);
    ZURA_SAME(menuX);
    ZURA_SAME(menuY);
    ZURA_SAME(menuIndex);
    ZURA_SAME(menuSelectionCount);
    ZURA_SAME(showContextMenu);
    ZURA_SAME(contextX);
    ZURA_SAME(contextY);
    ZURA_SAME(contextItems);
    ZURA_SAME(contextPath);
    ZURA_SAME(showControlBar);
    ZURA_SAME(showTitleBar);
    ZURA_SAME(accent);
    ZURA_SAME(accentHi);
    ZURA_SAME(showInfo);
    ZURA_SAME(infoTitle);
    ZURA_SAME(infoRows);
    ZURA_SAME(infoHint);
    ZURA_SAME(showTooltip);
    ZURA_SAME(tooltipText);
    ZURA_SAME(tooltipShortcut);
    ZURA_SAME(tooltipX);
    ZURA_SAME(tooltipY);
    ZURA_SAME(toastText);
    ZURA_SAME(toastAlpha);
#undef ZURA_SAME
    return true;
}

void Ui::drawBackdrop(gfx::Painter& p, const UiState& s, gfx::Rect bounds) {
    m_painter = &p;
    m_accent = s.accent;
    m_accentHi = s.accentHi;

    const float w = bounds.right - bounds.left;
    const float h = bounds.bottom - bounds.top;
    const float viewWidth = std::max(0.0f, w - s.dockWidth);

    gfx::GradientStop stops[2] = {
        {0.0f, theme::rgb(theme::bgTop)},
        {1.0f, theme::rgb(theme::bgBottom)},
    };
    std::unique_ptr<gfx::GradientStops> collection;
    collection = m_painter->createGradientStops(stops, 2);

    std::unique_ptr<gfx::Brush> background;
    background = m_painter->createLinearGradientBrush(*collection, ui::Point2F(0.0f, 0.0f), ui::Point2F(0.0f, h));
    m_painter->fillRectangle(bounds, *background);

    // Slow drifting accent glow; subtle, but it makes the surface feel alive.
    const float gx = w * (0.5f + 0.20f * std::sin(s.time * 0.33f));
    const float gy = h * (0.44f + 0.10f * std::cos(s.time * 0.27f));
    const float gr = std::max(w, h) * 0.5f;

    gfx::GradientStop glowStops[2] = {
        {0.0f, theme::rgb(m_accent, 0.18f)},
        {1.0f, theme::rgb(m_accent, 0.0f)},
    };
    std::unique_ptr<gfx::GradientStops> glowCollection;
    glowCollection = m_painter->createGradientStops(glowStops, 2);

    std::unique_ptr<gfx::Brush> glow;
    glow = m_painter->createRadialGradientBrush(*glowCollection, ui::Point2F(gx, gy), ui::Point2F(0.0f, 0.0f), gr, gr);
    m_painter->fillRectangle(bounds, *glow);

    std::unique_ptr<gfx::Brush> brush;
    brush = m_painter->createSolidBrush(theme::rgb(theme::text, 0.96f));

    if (!s.hasMedia) {
        const wchar_t* wordmark = L"ZuraPlayer";
        gfx::Rect titleRect = ui::RectF(0.0f, h * 0.42f - 46.0f, viewWidth,
                                            h * 0.42f + 34.0f);
        m_painter->drawText(wordmark, *m_fmtBrand, titleRect, *brush, false);

        brush->setColor(theme::rgb(theme::textDim, 0.95f));
        const wchar_t* hint = L"桂じゃない、ヅラだァァァ！！";
        gfx::Rect hintRect = ui::RectF(theme::padXxl, h * 0.42f + 36.0f,
                                           viewWidth - theme::padXxl,
                                           h * 0.42f + 82.0f);
        m_painter->drawText(hint, *m_fmtHero, hintRect, *brush, false);
    } else if (!s.title.empty()) {
        brush->setColor(theme::rgb(theme::text, 0.90f));
        gfx::Rect titleRect = ui::RectF(48.0f, h * 0.5f - 46.0f, viewWidth - 48.0f,
                                            h * 0.5f + 40.0f);
        m_painter->drawText(s.title.c_str(), *m_fmtTitle, titleRect, *brush, false);
    }
}

void Ui::draw(gfx::Painter& p, const UiState& s, gfx::Rect bounds) {
    m_painter = &p;
    m_accent = s.accent;
    m_accentHi = s.accentHi;
    m_alpha = std::clamp(s.controlsAlpha, 0.0f, 1.0f);
    m_playlistAlpha = std::clamp(s.playlistAlpha, 0.0f, 1.0f);
    m_playlistScroll = s.playlistScroll;
    m_settingsAlpha = std::clamp(s.settingsAlpha, 0.0f, 1.0f);
    layout(s, bounds);

    if (m_playlistAlpha > 0.01f) {
        drawPlaylist(p, s);
    }
    if (m_alpha > 0.01f && s.showControlBar) {
        drawBar(p, s);
    }
    if (!s.fullscreen && s.showTitleBar) {
        drawTitleBar(p, s);
    }
    if (m_settingsAlpha > 0.01f) {
        drawSettings(p, s);
    }
    if (s.showMenu) {
        drawMenu(p, s);
    }
    if (s.showContextMenu) {
        drawContextMenu(p, s);
    }
    if (s.showInfo) {
        drawInfo(p, s);
    }
    drawTooltip(p, s);
    drawToast(p, s);
}

void Ui::drawTitleBar(gfx::Painter& p, const UiState& s) {
    m_painter = &p;
    const float w = m_bounds.right - m_bounds.left;
    const float h = m_titleBarHeight;

    gfx::GradientStop stops[2] = {
        {0.0f, theme::rgb(theme::bgDeep, 0.78f)},
        {1.0f, theme::rgb(theme::bgDeep, 0.0f)},
    };
    std::unique_ptr<gfx::GradientStops> collection;
    collection = m_painter->createGradientStops(stops, 2);
    std::unique_ptr<gfx::Brush> scrim;
    scrim = m_painter->createLinearGradientBrush(*collection, ui::Point2F(0.0f, 0.0f), ui::Point2F(0.0f, h));
    m_painter->fillRectangle(ui::RectF(0.0f, 0.0f, w, h), *scrim);

    // App icon mark, aligned with the title baseline. Dark tile with an accent
    // play glyph, matching the taskbar/executable icon.
    const float mark = 18.0f;
    const float markX = theme::padLg;
    const float markY = (h - mark) * 0.5f;
    const gfx::Rect markRect =
        ui::RectF(markX, markY, markX + mark, markY + mark);
    {
        std::unique_ptr<gfx::Brush> tile;
        tile = m_painter->createSolidBrush(theme::rgb(theme::panel, 0.95f));
        m_painter->fillRoundedRectangle(ui::RoundedRect(markRect, theme::rSm, theme::rSm),
                                  *tile);

        std::unique_ptr<gfx::Brush> tileBorder;
        // The title bar is always visible; do not tie its border to the
        // auto-hiding control bar's alpha.
        tileBorder = m_painter->createSolidBrush(theme::rgb(m_accent, 0.55f));
        m_painter->drawRoundedRectangle(ui::RoundedRect(markRect, theme::rSm, theme::rSm),
                                  *tileBorder, 1.0f);

        std::unique_ptr<gfx::Brush> markGlyph;
        markGlyph = m_painter->createSolidBrush(theme::rgb(m_accent, 0.96f));
        m_painter->drawText(ui::iconGlyph(ui::Icon::Play), *m_fmtIconSmall, markRect, *markGlyph, false);
    }

    const std::wstring title =
        (s.hasMedia && !s.title.empty()) ? s.title : L"ZuraPlayer";

    std::unique_ptr<gfx::Brush> text;
    text = m_painter->createSolidBrush(theme::rgb(theme::text, 0.82f));
    m_painter->drawText(title.c_str(), *m_fmtSmall, ui::RectF(markX + mark + theme::gapMd, 0.0f,
                               m_titleMinRect.left - theme::padLg, h), *text, true);

    auto drawButton = [&](const gfx::Rect& rect, const wchar_t* glyph, float hover,
                          bool close, bool compact = false) {
        if (hover > 0.01f) {
            std::unique_ptr<gfx::Brush> background;
            background = m_painter->createSolidBrush(close ? theme::rgb(theme::danger, hover) : theme::border(0.12f * hover));
            m_painter->fillRoundedRectangle(ui::RoundedRect(rect, theme::rSm, theme::rSm),
                                      *background);
        }

        std::unique_ptr<gfx::Brush> icon;
        icon = m_painter->createSolidBrush(theme::rgb(theme::text, 0.72f + 0.28f * hover));
        const gfx::TextFormat& format = compact ? *m_fmtIconTiny : *m_fmtIconSmall;
        m_painter->drawText(glyph, format, rect, *icon, false);
    };

    drawButton(m_titleMinRect, ui::iconGlyph(ui::Icon::Minimize), s.hoverMinimize, false);
    drawButton(m_titleMaxRect,
               ui::iconGlyph(s.maximized ? ui::Icon::Restore : ui::Icon::Maximize),
               s.hoverMaximize, false, s.maximized && ui::kCompactRestoreIcon);
    drawButton(m_titleCloseRect, ui::iconGlyph(ui::Icon::Close), s.hoverClose, true);
}

void Ui::drawSettings(gfx::Painter& p, const UiState& s) {
    m_painter = &p;
    const float a = m_settingsAlpha;

    std::unique_ptr<gfx::Brush> dim;
    dim = m_painter->createSolidBrush(theme::overlay(0.45f * a));
    m_painter->fillRectangle(m_bounds, *dim);

    std::unique_ptr<gfx::Brush> card;
    card = m_painter->createSolidBrush(theme::rgb(theme::card, 0.98f * a));
    m_painter->fillRoundedRectangle(ui::RoundedRect(m_settingsRect, theme::rLg, theme::rLg), *card);

    std::unique_ptr<gfx::Brush> border;
    border = m_painter->createSolidBrush(theme::border(0.08f * a));
    m_painter->drawRoundedRectangle(ui::RoundedRect(m_settingsRect, theme::rLg, theme::rLg), *border,
                              1.0f);

    std::unique_ptr<gfx::Brush> title;
    title = m_painter->createSolidBrush(theme::rgb(theme::text, 0.96f * a));
    m_painter->drawText(tr(Str::Settings), *m_fmtHeader, ui::RectF(m_settingsRect.left + 30.0f, m_settingsRect.top + 16.0f,
                               m_settingsRect.right - 60.0f, m_settingsRect.top + 52.0f), *title, true);

    {
        const bool hover = s.settingsHover == SettingsAction::Close;
        if (hover) {
            std::unique_ptr<gfx::Brush> halo;
            halo = m_painter->createSolidBrush(theme::border(0.10f * a));
            m_painter->fillEllipse(ui::Ellipse(ui::Point2F(
                                               (m_settingsClose.left + m_settingsClose.right) * 0.5f,
                                               (m_settingsClose.top + m_settingsClose.bottom) * 0.5f),
                                           16.0f, 16.0f),
                             *halo);
        }
        std::unique_ptr<gfx::Brush> glyph;
        glyph = m_painter->createSolidBrush(theme::rgb(theme::text, 0.80f * a));
        m_painter->drawText(ui::iconGlyph(ui::Icon::Close), *m_fmtIcon, m_settingsClose, *glyph, false);
    }

    const float cardCenterX = (m_settingsRect.left + m_settingsRect.right) * 0.5f;
    const float leftLabelRight = cardCenterX - 200.0f;
    const float rightLeft = (m_settingsRect.right - 30.0f) - 200.0f;

    auto label = [&](const wchar_t* text, const gfx::Rect& control) {
        std::unique_ptr<gfx::Brush> brush;
        brush = m_painter->createSolidBrush(theme::rgb(theme::text, 0.86f * a));
        m_painter->drawText(text, *m_fmtBody, ui::RectF(m_settingsRect.left + 30.0f, control.top, leftLabelRight,
                                   control.bottom), *brush, true);
    };

    auto rightLabel = [&](const wchar_t* text, const gfx::Rect& control) {
        std::unique_ptr<gfx::Brush> brush;
        brush = m_painter->createSolidBrush(theme::rgb(theme::text, 0.86f * a));
        m_painter->drawText(text, *m_fmtBody, ui::RectF(cardCenterX + 16.0f, control.top, rightLeft - 12.0f,
                                   control.bottom), *brush, true);
    };

    // Combo-box value pill. Keep the base fill visible at rest; the eased hover
    // value only adds emphasis on top of it.
    auto pill = [&](const gfx::Rect& rect, const std::wstring& value,
                    SettingsAction action) {
        const bool hover = s.settingsHover == action;
        const float alpha = theme::kHoverAlpha +
                            (hover ? 0.08f * s.settingsHoverF : 0.0f);
        std::unique_ptr<gfx::Brush> background;
        background = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, alpha * a));
        m_painter->fillRoundedRectangle(ui::RoundedRect(rect, theme::rSm, theme::rSm), *background);

        std::unique_ptr<gfx::Brush> text;
        text = m_painter->createSolidBrush(theme::rgb(theme::text, 0.92f * a));
        m_painter->drawText(value.c_str(), *m_fmtSmall, ui::RectF(rect.left + 10.0f, rect.top, rect.right - 28.0f,
                                   rect.bottom), *text, true);

        // Combo-box affordance.
        std::unique_ptr<gfx::Brush> chevron;
        chevron = m_painter->createSolidBrush(theme::rgb(theme::textDim, 0.85f * a));
        m_painter->drawText(ui::iconGlyph(ui::Icon::ChevronDown), *m_fmtIconSmall, ui::RectF(rect.right - 24.0f, rect.top, rect.right - 6.0f,
                                   rect.bottom), *chevron, false);
    };

    auto toggle = [&](const gfx::Rect& rect, bool on, SettingsAction action) {
        const bool hover = s.settingsHover == action;
        std::unique_ptr<gfx::Brush> track;
        track = m_painter->createSolidBrush(on ? theme::rgb(m_accent, 0.88f * a)
               : theme::rgb(0xFFFFFF, (hover ? 0.24f : 0.14f) * a));
        m_painter->fillRoundedRectangle(ui::RoundedRect(rect, theme::rPill, theme::rPill), *track);

        const float knobX = on ? rect.right - 15.0f : rect.left + 15.0f;
        const float knobY = (rect.top + rect.bottom) * 0.5f;
        std::unique_ptr<gfx::Brush> knob;
        knob = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, 0.96f * a));
        m_painter->fillEllipse(ui::Ellipse(ui::Point2F(knobX, knobY), 10.0f, 10.0f),
                         *knob);
    };

    label(tr(Str::SubtitleFontSize), m_settingsFontUp);
    {
        auto button = [&](const gfx::Rect& rect, const wchar_t* glyph,
                          SettingsAction action) {
            const bool hover = s.settingsHover == action;
            const float alpha = 0.10f + (hover ? 0.10f * s.settingsHoverF : 0.0f);
            std::unique_ptr<gfx::Brush> background;
            background = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, alpha * a));
            m_painter->fillRoundedRectangle(ui::RoundedRect(rect, theme::rSm, theme::rSm), *background);

            std::unique_ptr<gfx::Brush> text;
            text = m_painter->createSolidBrush(theme::rgb(theme::text, 0.95f * a));
            m_painter->drawText(glyph, *m_fmtHint, rect, *text, false);
        };

        button(m_settingsFontDown, L"−", SettingsAction::FontDown);
        button(m_settingsFontUp, L"+", SettingsAction::FontUp);

        const std::wstring value = std::to_wstring(s.subFontSize);
        std::unique_ptr<gfx::Brush> brush;
        brush = m_painter->createSolidBrush(theme::rgb(theme::text, 0.92f * a));
        m_painter->drawText(value.c_str(), *m_fmtHint, ui::RectF(m_settingsFontDown.right, m_settingsFontDown.top, m_settingsFontUp.left,
                        m_settingsFontDown.bottom), *brush, false);
    }

    label(tr(Str::SubtitleFont), m_settingsFontFamily);
    pill(m_settingsFontFamily, s.subFont, SettingsAction::FontFamily);

    label(tr(Str::SubtitleColorSetting), m_settingsColor);
    {
        const bool hover = s.settingsHover == SettingsAction::Color;
        const float cx = (m_settingsColor.left + m_settingsColor.right) * 0.5f;
        const float cy = (m_settingsColor.top + m_settingsColor.bottom) * 0.5f;

        std::unique_ptr<gfx::Brush> swatch;
        swatch = m_painter->createSolidBrush(theme::rgb(s.subColor, a));
        m_painter->fillEllipse(ui::Ellipse(ui::Point2F(cx, cy), 12.0f, 12.0f), *swatch);

        std::unique_ptr<gfx::Brush> ring;
        ring = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, (hover ? 0.55f : 0.25f) * a));
        m_painter->drawEllipse(ui::Ellipse(ui::Point2F(cx, cy), 13.5f, 13.5f), *ring, 1.0f);
    }

    label(tr(Str::SubtitleBackground), m_settingsBackground);
    toggle(m_settingsBackground, s.subBackground, SettingsAction::Background);

    label(tr(Str::SubtitleBorder), m_settingsBorder);
    toggle(m_settingsBorder, s.subBorder, SettingsAction::Border);

    label(tr(Str::Settings_Resume), m_settingsResume);
    toggle(m_settingsResume, s.resumeEnabled, SettingsAction::Resume);

    label(tr(Str::HdrOutput), m_settingsHdr);
    if (s.hdrAvailable) {
        toggle(m_settingsHdr, s.hdrEnabled, SettingsAction::Hdr);
    } else {
        std::unique_ptr<gfx::Brush> unavailable;
        unavailable = m_painter->createSolidBrush(theme::rgb(theme::textDim, 0.7f * a));
        m_painter->drawText(tr(Str::Unavailable), *m_fmtHint, ui::RectF(m_settingsHdr.left - 90.0f, m_settingsHdr.top,
                                   m_settingsHdr.right, m_settingsHdr.bottom), *unavailable, false);
    }

    label(tr(Str::FileAssociation), m_settingsAssociation);
    {
        const bool hover = s.settingsHover == SettingsAction::Association;
        const float alpha = 0.10f + (hover ? 0.08f * s.settingsHoverF : 0.0f);
        std::unique_ptr<gfx::Brush> background;
        background = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, alpha * a));
        m_painter->fillRoundedRectangle(ui::RoundedRect(m_settingsAssociation, theme::rSm, theme::rSm),
                                  *background);

        const wchar_t* text = s.associationRegistered ? tr(Str::Assoc_Unregister) : tr(Str::Assoc_Register);
        std::unique_ptr<gfx::Brush> brush;
        brush = m_painter->createSolidBrush(theme::rgb(m_accentHi, 0.95f * a));
        m_painter->drawText(text, *m_fmtHint, m_settingsAssociation, *brush, false);
    }

    // Section header and the playback column on the right. The header starts
    // clear of the vertical divider so the two never overlap.
    std::unique_ptr<gfx::Brush> section;
    section = m_painter->createSolidBrush(theme::rgb(theme::textDim, 0.85f * a));
    m_painter->drawText(tr(Str::Play), *m_fmtSmall, ui::RectF(cardCenterX + 16.0f, m_settingsRect.top + 56.0f,
                               rightLeft - 12.0f, m_settingsRect.top + 80.0f), *section, true);

    {
        std::unique_ptr<gfx::Brush> divider;
        divider = m_painter->createSolidBrush(theme::divider(0.06f * a));
        m_painter->fillRectangle(ui::RectF(cardCenterX, m_settingsRect.top + 64.0f, cardCenterX + 1.0f,
                                       m_settingsRect.bottom - 30.0f),
                           *divider);
    }

    const wchar_t* const kDecoderNames[] = {tr(Str::AutoPreferHardware), hardwareDecoderLabel(false),
                                                   tr(Str::DecoderSoftwareShort)};
    const wchar_t* const kChannelNames[] = {tr(Str::Channel_Stereo), tr(Str::Channel_Left), tr(Str::Channel_Right)};

    rightLabel(tr(Str::Menu_Decoder), m_settingsDecoder);
    pill(m_settingsDecoder, kDecoderNames[std::clamp(s.decoderMode, 0, 2)],
         SettingsAction::Decoder);

    rightLabel(tr(Str::AudioDevice), m_settingsAudioDevice);
    pill(m_settingsAudioDevice,
         s.audioDeviceLabel.empty() ? tr(Str::Audio_DefaultDevice) : s.audioDeviceLabel,
         SettingsAction::AudioDevice);

    rightLabel(tr(Str::AudioTrack), m_settingsAudioTrack);
    pill(m_settingsAudioTrack, s.audioTrackLabel.empty() ? tr(Str::Value_None) : s.audioTrackLabel,
         SettingsAction::AudioTrack);

    rightLabel(tr(Str::SubtitleTrack), m_settingsSubtitleTrack);
    pill(m_settingsSubtitleTrack,
         s.subtitleTrackLabel.empty() ? tr(Str::Value_Off) : s.subtitleTrackLabel,
         SettingsAction::SubtitleTrack);

    rightLabel(tr(Str::Menu_Channel), m_settingsChannel);
    pill(m_settingsChannel, kChannelNames[std::clamp(s.channelMode, 0, 2)],
         SettingsAction::Channel);

    // Window section: always-on-top lives on the right so the left column
    // keeps fitting inside the card at the minimum window height.
    std::unique_ptr<gfx::Brush> windowSection;
    windowSection = m_painter->createSolidBrush(theme::rgb(theme::textDim, 0.85f * a));
    m_painter->drawText(tr(Str::Menu_Window), *m_fmtSmall,
                        ui::RectF(cardCenterX + 16.0f, m_settingsAlwaysOnTop.top - 30.0f,
                                  rightLeft - 12.0f, m_settingsAlwaysOnTop.top - 6.0f),
                        *windowSection, true);
    rightLabel(tr(Str::Window_AlwaysOnTop), m_settingsAlwaysOnTop);
    toggle(m_settingsAlwaysOnTop, s.alwaysOnTop, SettingsAction::AlwaysOnTop);
}

void Ui::drawPlaylist(gfx::Painter& p, const UiState& s) {
    m_painter = &p;
    const float a = m_playlistAlpha;
    const gfx::Rect panel = m_playlistPanelRect;

    std::unique_ptr<gfx::Brush> background;
    background = m_painter->createSolidBrush(theme::rgb(theme::panel, a));
    m_painter->fillRectangle(panel, *background);

    std::unique_ptr<gfx::Brush> edge;
    edge = m_painter->createSolidBrush(theme::rgb(m_accent, 0.55f * a));
    m_painter->fillRectangle(ui::RectF(panel.left, panel.top, panel.left + 1.0f, panel.bottom),
                       *edge);

    std::wstring title = tr(Str::Playlist_Title);
    if (!s.playlist.empty()) {
        title += L"  ·  " + std::to_wstring(s.playlist.size());
    }

    std::unique_ptr<gfx::Brush> header;
    header = m_painter->createSolidBrush(theme::rgb(theme::text, 0.92f * a));
    m_painter->drawText(title.c_str(), *m_fmtHeader, ui::RectF(panel.left + 20.0f, panel.top + 10.0f, panel.right - 20.0f,
                               panel.top + 46.0f), *header, true);

    std::unique_ptr<gfx::Brush> divider;
    divider = m_painter->createSolidBrush(theme::border(0.08f * a));
    m_painter->fillRectangle(ui::RectF(panel.left + 16.0f, panel.top + 48.0f,
                                   panel.right - 16.0f, panel.top + 49.0f),
                       *divider);

    const float rowHeight = kPlaylistRowHeight;
    const gfx::Rect content = ui::RectF(panel.left, m_playlistContentTop, panel.right,
                                            m_playlistContentBottom);
    m_painter->pushClip(content);

    for (int i = 0; i < int(s.playlist.size()); ++i) {
        const float y = m_playlistContentTop + float(i) * rowHeight - s.playlistScroll;
        const gfx::Rect row = ui::RectF(panel.left + 8.0f, y + 2.0f, panel.right - 8.0f,
                                            y + rowHeight - 2.0f);
        if (row.bottom < content.top || row.top > content.bottom) continue;

        if (i == s.playlistIndex) {
            std::unique_ptr<gfx::Brush> selected;
            selected = m_painter->createSolidBrush(theme::rgb(m_accent, 0.20f * a));
            m_painter->fillRoundedRectangle(ui::RoundedRect(row, theme::rSm, theme::rSm), *selected);

            std::unique_ptr<gfx::Brush> bar;
            bar = m_painter->createSolidBrush(theme::rgb(m_accent, 0.95f * a));
            m_painter->fillRoundedRectangle(
                ui::RoundedRect(
                    ui::RectF(row.left, row.top + 10.0f, row.left + 3.0f, row.bottom - 10.0f),
                    1.5f, 1.5f),
                *bar);
        } else if (i < int(s.playlistSelected.size()) && s.playlistSelected[size_t(i)] != 0) {
            std::unique_ptr<gfx::Brush> selected;
            selected = m_painter->createSolidBrush(theme::rgb(m_accent, 0.12f * a));
            m_painter->fillRoundedRectangle(ui::RoundedRect(row, theme::rSm, theme::rSm), *selected);

            std::unique_ptr<gfx::Brush> selectionEdge;
            selectionEdge = m_painter->createSolidBrush(theme::rgb(m_accent, 0.55f * a));
            m_painter->drawRoundedRectangle(ui::RoundedRect(row, theme::rSm, theme::rSm),
                                      *selectionEdge, 1.0f);
        } else if (i == s.playlistHover && i != s.playlistDragRow) {
            std::unique_ptr<gfx::Brush> hover;
            hover = m_painter->createSolidBrush(theme::divider(0.06f * s.playlistHoverF * a));
            m_painter->fillRoundedRectangle(ui::RoundedRect(row, theme::rSm, theme::rSm), *hover);
        }

        const float rowAlpha = (i == s.playlistDragRow) ? 0.35f : 1.0f;
        std::unique_ptr<gfx::Brush> text;
        text = m_painter->createSolidBrush(theme::rgb(theme::text, (i == s.playlistIndex ? 0.98f : 0.78f) * a * rowAlpha));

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
            std::swprintf(buffer, 32, L"%d%%", int(progress * 100.0f + 0.5f));
            percent = buffer;
        }

        if (duration > 0.5) {
            std::wstring info = formatTime(duration);
            if (!percent.empty()) {
                info += L"  ";
                info += percent;
            }

            const float infoWidth = m_fmtRight->measureWidth(info);
            infoLeft = infoRight - infoWidth;

            std::unique_ptr<gfx::Brush> dim;
            dim = m_painter->createSolidBrush(theme::rgb(theme::textDim, 0.78f * a * rowAlpha));
            m_painter->drawText(info.c_str(), *m_fmtRight, ui::RectF(infoLeft, row.top, infoRight, row.bottom), *dim, true);

            if (!percent.empty()) {
                std::unique_ptr<gfx::Brush> accent;
                accent = m_painter->createSolidBrush(theme::rgb(progress > 0.01f ? m_accentHi : theme::textDim,
                               0.92f * a * rowAlpha));
                m_painter->drawText(percent.c_str(), *m_fmtRight, ui::RectF(infoLeft, row.top, infoRight, row.bottom), *accent, true);
            }
        }

        const std::wstring& name = s.playlist[size_t(i)];
        m_painter->drawText(name.c_str(), *m_fmtBody, ui::RectF(row.left + 16.0f, row.top, infoLeft - 10.0f, row.bottom), *text, true);
    }

    if (s.playlistDragRow >= 0 && s.playlistDropRow >= 0 &&
        s.playlistDragRow != s.playlistDropRow) {
        const float y = m_playlistContentTop + float(s.playlistDropRow) * rowHeight -
                        s.playlistScroll;
        if (y >= content.top - 1.0f && y <= content.bottom + 1.0f) {
            std::unique_ptr<gfx::Brush> indicator;
            indicator = m_painter->createSolidBrush(theme::rgb(m_accent, 0.95f * a));
            m_painter->fillRoundedRectangle(
                ui::RoundedRect(
                    ui::RectF(panel.left + 14.0f, y - 1.0f, panel.right - 14.0f, y + 1.0f),
                    1.0f, 1.0f),
                *indicator);
        }
    }

    m_painter->popClip();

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

            std::unique_ptr<gfx::Brush> track;
            track = m_painter->createSolidBrush(theme::divider(0.06f * a));
            m_painter->fillRoundedRectangle(
                ui::RoundedRect(
                    ui::RectF(trackX, content.top, trackX + trackW, content.bottom),
                    trackW * 0.5f, trackW * 0.5f),
                *track);

            const float thumbH = std::max(20.0f, view * view / total);
            const float thumbY =
                content.top + (s.playlistScroll / maxScroll) * (view - thumbH);
            std::unique_ptr<gfx::Brush> thumb;
            thumb = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, 0.22f * a));
            m_painter->fillRoundedRectangle(
                ui::RoundedRect(
                    ui::RectF(trackX, thumbY, trackX + trackW, thumbY + thumbH),
                    trackW * 0.5f, trackW * 0.5f),
                *thumb);
        }
    }
}

void Ui::drawBar(gfx::Painter& p, const UiState& s) {
    m_painter = &p;
    const float w = m_contentRight;
    const float h = m_bounds.bottom - m_bounds.top;
    const float a = m_alpha;
    const float cy = m_centerY;

    // Scrim behind the chrome so text stays readable over any frame.
    {
        gfx::GradientStop stops[2] = {
            {0.0f, theme::scrim(0.0f)},
            {1.0f, theme::scrim(0.80f * a)},
        };
        std::unique_ptr<gfx::GradientStops> collection;
        collection = m_painter->createGradientStops(stops, 2);
        std::unique_ptr<gfx::Brush> scrim;
        scrim = m_painter->createLinearGradientBrush(*collection, ui::Point2F(0.0f, m_barTop - 44.0f), ui::Point2F(0.0f, h));
        m_painter->fillRectangle(ui::RectF(0.0f, m_barTop - 44.0f, w, h), *scrim);
    }

    // Transport: previous / rewind / play-pause / forward / next / stop.
    auto drawTransport = [&](const gfx::Rect& rect, const wchar_t* glyph, float radius,
                             int index, bool primary) {
        const float cx = (rect.left + rect.right) * 0.5f;
        const float cy = (rect.top + rect.bottom) * 0.5f;
        const bool hover = s.transportHover == index;

        if (primary) {
            std::unique_ptr<gfx::Brush> fill;
            fill = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, (0.10f + 0.16f * s.hoverPlay) * a));
            m_painter->fillEllipse(ui::Ellipse(ui::Point2F(cx, cy), radius, radius),
                             *fill);

            std::unique_ptr<gfx::Brush> ring;
            ring = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, (0.16f + 0.24f * s.hoverPlay) * a));
            m_painter->drawEllipse(ui::Ellipse(ui::Point2F(cx, cy), radius, radius),
                             *ring, 1.0f);
        } else if (hover) {
            std::unique_ptr<gfx::Brush> fill;
            fill = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, 0.12f * a));
            m_painter->fillEllipse(ui::Ellipse(ui::Point2F(cx, cy), radius, radius),
                             *fill);
        }

        std::unique_ptr<gfx::Brush> icon;
        const float alpha = (primary ? 0.96f : (hover ? 0.95f : 0.62f)) * a;
        icon = m_painter->createSolidBrush(theme::rgb(theme::text, alpha));
        const gfx::TextFormat* format = primary ? m_fmtIcon.get() : m_fmtIconSmall.get();
        if (!format) return;
        m_painter->drawText(glyph, *format,
                            ui::RectF(cx - radius, cy - radius, cx + radius, cy + radius),
                            *icon, false);
    };

    drawTransport(m_prevRect, ui::iconGlyph(ui::Icon::Previous), 14.0f, 0, false);
    drawTransport(m_backRect, ui::iconGlyph(ui::Icon::Rewind), 14.0f, 1, false);
    drawTransport(m_playRect,
                  ui::iconGlyph(s.playing ? ui::Icon::Pause : ui::Icon::Play),
                  m_playRadius, 2, true);
    drawTransport(m_fwdRect, ui::iconGlyph(ui::Icon::Forward), 14.0f, 3, false);
    drawTransport(m_nextRect, ui::iconGlyph(ui::Icon::Next), 14.0f, 4, false);
    drawTransport(m_stopRect, ui::iconGlyph(ui::Icon::Stop), 14.0f, 5, false);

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

        std::unique_ptr<gfx::Brush> track;
        track = m_painter->createSolidBrush(theme::track(0.14f * a));
        m_painter->fillRoundedRectangle(
            ui::RoundedRect(ui::RectF(x0, timelineY - r, x1, timelineY + r), r, r),
            *track);

        if (ratio > 0.0005f) {
            std::unique_ptr<gfx::Brush> progress;
            progress = m_painter->createSolidBrush(theme::rgb(m_accent, a));
            m_painter->fillRoundedRectangle(
                ui::RoundedRect(ui::RectF(x0, timelineY - r, px, timelineY + r), r, r),
                *progress);
        }

        // Chapter boundaries: small tick marks on the timeline.
        if (!s.chapters.empty() && s.duration > 0.001) {
            std::unique_ptr<gfx::Brush> tick;
            tick = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, 0.58f * a));
            const float tickHalf = 4.0f + 1.5f * s.hoverBar;
            for (const auto& chapter : s.chapters) {
                if (chapter.time <= 0.001) continue;
                const float chapterRatio =
                    float(std::clamp(chapter.time / s.duration, 0.0, 1.0));
                if (chapterRatio <= 0.002f || chapterRatio >= 0.998f) continue;
                const float cx = x0 + span * chapterRatio;
                m_painter->fillRoundedRectangle(
                    ui::RoundedRect(
                        ui::RectF(cx - 1.0f, timelineY - tickHalf, cx + 1.0f,
                                  timelineY + tickHalf),
                        1.0f, 1.0f),
                    *tick);
            }
        }

        const float knob = std::max(s.hoverBar, s.dragging ? 1.0f : 0.0f);
        if (knob > 0.01f) {
            std::unique_ptr<gfx::Brush> halo;
            halo = m_painter->createSolidBrush(theme::rgb(m_accent, 0.28f * knob * a));
            m_painter->fillEllipse(ui::Ellipse(ui::Point2F(px, timelineY), 11.0f, 11.0f), *halo);

            std::unique_ptr<gfx::Brush> dot;
            dot = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, 0.96f * knob * a));
            m_painter->fillEllipse(ui::Ellipse(ui::Point2F(px, timelineY), 6.5f, 6.5f), *dot);
        }
    }

    // Elapsed / total time.
    {
        const float tx = m_timeX;
        const std::wstring current = formatTime(s.position);
        const std::wstring total = formatTime(s.duration);

        std::unique_ptr<gfx::Brush> text;
        text = m_painter->createSolidBrush(theme::rgb(theme::text, 0.92f * a));
        m_painter->drawText(current.c_str(), *m_fmtSmall, ui::RectF(tx, cy - 12.0f, tx + 120.0f, cy + 12.0f), *text, false);

        const float width = m_fmtSmall->measureWidth(current);
        const std::wstring tail = L" / " + total;
        std::unique_ptr<gfx::Brush> dim;
        dim = m_painter->createSolidBrush(theme::rgb(theme::textDim, 0.88f * a));
        m_painter->drawText(tail.c_str(), *m_fmtSmall, ui::RectF(tx + width, cy - 12.0f, tx + width + 140.0f, cy + 12.0f), *dim, false);

        if (!s.decoder.empty()) {
            const float decoderX =
                tx + width + m_fmtSmall->measureWidth(tail) + 20.0f;
            std::unique_ptr<gfx::Brush> badge;
            badge = m_painter->createSolidBrush(theme::rgb(theme::textDim, 0.55f * a));
            m_painter->drawText(s.decoder.c_str(), *m_fmtSmall, ui::RectF(decoderX, cy - 12.0f, decoderX + 200.0f, cy + 12.0f), *badge, false);
        }

        if (std::fabs(s.speed - 1.0) > 0.01) {
            const float speedX = tx + width + m_fmtSmall->measureWidth(tail) +
                                 20.0f +
                                 (s.decoder.empty()
                                      ? 0.0f
                                      : m_fmtSmall->measureWidth(s.decoder) +
                                            14.0f);
            wchar_t buffer[32]{};
            std::swprintf(buffer, 32, L"%.2fx", s.speed);
            std::unique_ptr<gfx::Brush> speedBrush;
            speedBrush = m_painter->createSolidBrush(theme::rgb(m_accentHi, 0.75f * a));
            m_painter->drawText(buffer, *m_fmtSmall, ui::RectF(speedX, cy - 12.0f, speedX + 80.0f, cy + 12.0f), *speedBrush, false);
        }
    }

    // Mute.
    const float muteCx = (m_muteRect.left + m_muteRect.right) * 0.5f;
    {
        std::unique_ptr<gfx::Brush> brush;
        brush = m_painter->createSolidBrush(theme::rgb(theme::text, (0.55f + 0.35f * s.hoverMute) * a));
        const wchar_t* glyph = ui::iconGlyph((s.muted || s.volume <= 0.5) ? ui::Icon::VolumeOff
                                                                         : ui::Icon::VolumeUp);
        m_painter->drawText(glyph, *m_fmtIcon, ui::RectF(muteCx - 13.0f, cy - 13.0f, muteCx + 13.0f, cy + 13.0f), *brush, false);
    }

    // Volume slider.
    {
        const float trackH = 3.0f + 2.0f * s.hoverVolume;
        const float r = trackH * 0.5f;
        const float ratio = s.muted ? 0.0f
                                    : float(std::clamp(s.volume / 100.0, 0.0, 1.0));
        const float vx = m_volumeLeft + (m_volumeRight - m_volumeLeft) * ratio;

        std::unique_ptr<gfx::Brush> track;
        track = m_painter->createSolidBrush(theme::track(0.14f * a));
        m_painter->fillRoundedRectangle(
            ui::RoundedRect(ui::RectF(m_volumeLeft, cy - r, m_volumeRight, cy + r), r, r),
            *track);

        std::unique_ptr<gfx::Brush> fill;
        fill = m_painter->createSolidBrush(theme::rgb(theme::text, (0.62f + 0.3f * s.hoverVolume) * a));
        m_painter->fillRoundedRectangle(
            ui::RoundedRect(ui::RectF(m_volumeLeft, cy - r, vx, cy + r), r, r),
            *fill);
    }

    // Settings toggle.
    const float gearCx = (m_settingsButtonRect.left + m_settingsButtonRect.right) * 0.5f;
    {
        std::unique_ptr<gfx::Brush> brush;
        brush = m_painter->createSolidBrush(theme::rgb(theme::text, (0.55f + 0.35f * s.hoverSettings) * a));
        m_painter->drawText(ui::iconGlyph(ui::Icon::Settings), *m_fmtIcon, ui::RectF(gearCx - 13.0f, cy - 13.0f, gearCx + 13.0f, cy + 13.0f), *brush, false);
    }

    // Playlist toggle.
    const float playlistCx = (m_playlistButtonRect.left + m_playlistButtonRect.right) * 0.5f;
    {
        std::unique_ptr<gfx::Brush> brush;
        brush = m_painter->createSolidBrush(theme::rgb(theme::text, (0.55f + 0.35f * s.hoverPlaylist) * a));
        m_painter->drawText(ui::iconGlyph(ui::Icon::Playlist), *m_fmtIcon, ui::RectF(playlistCx - 13.0f, cy - 13.0f, playlistCx + 13.0f, cy + 13.0f), *brush, false);
    }

    // Fullscreen.
    const float fullCx = (m_fullRect.left + m_fullRect.right) * 0.5f;
    {
        std::unique_ptr<gfx::Brush> brush;
        brush = m_painter->createSolidBrush(theme::rgb(theme::text, (0.55f + 0.35f * s.hoverFullscreen) * a));
        m_painter->drawText(ui::iconGlyph(ui::Icon::Fullscreen), *m_fmtIcon, ui::RectF(fullCx - 13.0f, cy - 13.0f, fullCx + 13.0f, cy + 13.0f), *brush, false);
    }
}

void Ui::drawMenu(gfx::Painter& p, const UiState& s) {
    m_painter = &p;
    (void)s;

    std::unique_ptr<gfx::Brush> background;
    background = m_painter->createSolidBrush(theme::rgb(theme::menu, 0.98f));
    m_painter->fillRoundedRectangle(ui::RoundedRect(m_menuRect, theme::rMd, theme::rMd),
                              *background);

    std::unique_ptr<gfx::Brush> border;
    border = m_painter->createSolidBrush(theme::border());
    m_painter->drawRoundedRectangle(ui::RoundedRect(m_menuRect, theme::rMd, theme::rMd), *border, 1.0f);

    auto item = [&](const gfx::Rect& rect, const wchar_t* text) {
        std::unique_ptr<gfx::Brush> brush;
        brush = m_painter->createSolidBrush(theme::rgb(theme::text, 0.92f));
        m_painter->drawText(text, *m_fmtBody, ui::RectF(rect.left + 14.0f, rect.top, rect.right - 10.0f,
                                   rect.bottom), *brush, true);
    };

    item(m_menuPlay, tr(Str::Play));
    item(m_menuMoveUp, tr(Str::MoveUp));
    item(m_menuMoveDown, tr(Str::MoveDown));

    std::wstring removeLabel = tr(Str::Playlist_RemoveSelected);
    if (s.menuSelectionCount > 0) {
        removeLabel += L" (" + std::to_wstring(s.menuSelectionCount) + L")";
    }
    item(m_menuRemove, removeLabel.c_str());

    item(m_menuSelectAll, tr(Str::SelectAll));
    item(m_menuClearSelection, tr(Str::Deselect));
    item(m_menuReveal, tr(Str::RevealInFileManager));
    item(m_menuClearAll, tr(Str::Playlist_Clear));
}

Hit Ui::hitTest(float x, float y) const {
    auto inside = [](const gfx::Rect& r, float px, float py) {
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

    auto inside = [](const gfx::Rect& r, float px, float py) {
        return px >= r.left && px <= r.right && py >= r.top && py <= r.bottom;
    };

    if (inside(m_titleCloseRect, x, y)) return TitleButton::Close;
    if (inside(m_titleMaxRect, x, y)) return TitleButton::Maximize;
    if (inside(m_titleMinRect, x, y)) return TitleButton::Minimize;
    return TitleButton::None;
}

SettingsAction Ui::settingsHit(float x, float y) const {
    if (m_settingsAlpha < 0.05f) return SettingsAction::None;

    auto inside = [](const gfx::Rect& r, float px, float py) {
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
    if (inside(m_settingsAlwaysOnTop, x, y)) return SettingsAction::AlwaysOnTop;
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

gfx::Rect Ui::settingsControlRect(SettingsAction action) const {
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
            return ui::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    }
}

MenuAction Ui::menuHit(float x, float y) const {
    auto inside = [](const gfx::Rect& r, float px, float py) {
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
        const gfx::Rect& rect = m_contextLevels[size_t(level)].rect;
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
        const gfx::Rect& rect = items[size_t(i)];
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
void Ui::drawContextMenu(gfx::Painter& p, const UiState& s) {
    m_painter = &p;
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
                trailing = m_fmtRight->measureWidth(item.shortcut) + 22.0f;
            }
            const float needed = padding * 2.0f + checkGutter +
                                 m_fmtBody->measureWidth(item.label) +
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

    auto drawPanel = [&](const gfx::Rect& rect) {
        std::unique_ptr<gfx::Brush> background;
        background = m_painter->createSolidBrush(theme::rgb(theme::menu, 0.98f));
        m_painter->fillRoundedRectangle(ui::RoundedRect(rect, theme::rMd, theme::rMd), *background);

        std::unique_ptr<gfx::Brush> border;
        border = m_painter->createSolidBrush(theme::border());
        m_painter->drawRoundedRectangle(ui::RoundedRect(rect, theme::rMd, theme::rMd), *border, 1.0f);
    };

    auto drawItem = [&](const gfx::Rect& rect, const ContextMenuItem& item, bool hovered) {
        if (hovered && item.enabled) {
            std::unique_ptr<gfx::Brush> highlight;
            highlight = m_painter->createSolidBrush(theme::border(0.08f * s.contextHoverF));
            m_painter->fillRoundedRectangle(ui::RoundedRect(rect, theme::rSm, theme::rSm), *highlight);
        }

        if (item.checked) {
            std::unique_ptr<gfx::Brush> check;
            check = m_painter->createSolidBrush(theme::rgb(m_accentHi, 0.95f));
            m_painter->drawText(ui::iconGlyph(ui::Icon::Check), *m_fmtIconSmall, ui::RectF(rect.left + 4.0f, rect.top, rect.left + 22.0f,
                                       rect.bottom), *check, false);
        }

        float trailing = 0.0f;
        if (item.hasChildren()) {
            trailing = 26.0f;
        } else if (!item.shortcut.empty()) {
            trailing = m_fmtRight->measureWidth(item.shortcut) + 22.0f;
        }

        std::unique_ptr<gfx::Brush> text;
        text = m_painter->createSolidBrush(theme::rgb(theme::text, item.enabled ? 0.92f : 0.50f));
        m_painter->drawText(item.label.c_str(), *m_fmtBody, ui::RectF(rect.left + checkGutter, rect.top,
                                   rect.right - trailing, rect.bottom), *text, true);

        if (item.hasChildren()) {
            std::unique_ptr<gfx::Brush> arrow;
            arrow = m_painter->createSolidBrush(theme::rgb(theme::text, 0.55f));
            m_painter->drawText(ui::iconGlyph(ui::Icon::ChevronRight), *m_fmtIconSmall, ui::RectF(rect.right - 24.0f, rect.top, rect.right - 4.0f,
                                       rect.bottom), *arrow, false);
        } else if (!item.shortcut.empty()) {
            std::unique_ptr<gfx::Brush> hint;
            hint = m_painter->createSolidBrush(theme::rgb(theme::textDim, 0.78f));
            m_painter->drawText(item.shortcut.c_str(), *m_fmtRight, ui::RectF(rect.left, rect.top, rect.right - 8.0f, rect.bottom), *hint, true);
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
        layout.rect = ui::RectF(x, y, x + width, y + height);
        m_contextLevels.push_back(layout);

        drawPanel(m_contextLevels.back().rect);

        const int highlight =
            level < int(s.contextPath.size()) ? s.contextPath[size_t(level)] : -1;

        float cursor = y + padding;
        for (int i = 0; i < int(items.size()); ++i) {
            const ContextMenuItem& item = items[size_t(i)];

            if (item.separatorBefore) {
                std::unique_ptr<gfx::Brush> line;
                line = m_painter->createSolidBrush(theme::border(0.08f));
                m_painter->fillRectangle(
                    ui::RectF(x + 12.0f, cursor + 4.0f, x + width - 12.0f, cursor + 5.0f),
                    *line);
                cursor += separatorHeight;
            }

            const gfx::Rect rect = ui::RectF(x + padding, cursor, x + width - padding,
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
void Ui::drawInfo(gfx::Painter& p, const UiState& s) {
    m_painter = &p;
    const float padding = 28.0f;
    const float rowHeight = 26.0f;

    float labelWidth = 90.0f;
    float valueWidth = 260.0f;
    for (const auto& [label, value] : s.infoRows) {
        labelWidth = std::max(labelWidth, m_fmtSmall->measureWidth(label));
        valueWidth = std::max(valueWidth, m_fmtSmall->measureWidth(value));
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
    const gfx::Rect card =
        ui::RectF(cx - width * 0.5f, cy - height * 0.5f, cx + width * 0.5f,
                    cy + height * 0.5f);

    std::unique_ptr<gfx::Brush> dim;
    dim = m_painter->createSolidBrush(theme::overlay());
    m_painter->fillRectangle(m_bounds, *dim);

    std::unique_ptr<gfx::Brush> background;
    background = m_painter->createSolidBrush(theme::rgb(theme::card, 0.98f));
    m_painter->fillRoundedRectangle(ui::RoundedRect(card, theme::rLg, theme::rLg), *background);

    std::unique_ptr<gfx::Brush> border;
    border = m_painter->createSolidBrush(theme::border(0.08f));
    m_painter->drawRoundedRectangle(ui::RoundedRect(card, theme::rLg, theme::rLg), *border, 1.0f);

    std::unique_ptr<gfx::Brush> title;
    title = m_painter->createSolidBrush(theme::rgb(theme::text, 0.96f));
    m_painter->drawText(s.infoTitle.c_str(), *m_fmtHeader, ui::RectF(card.left + padding, card.top + 16.0f,
                               card.right - padding, card.top + 52.0f), *title, true);

    std::unique_ptr<gfx::Brush> accentLine;
    accentLine = m_painter->createSolidBrush(theme::rgb(m_accent, 0.85f));
    m_painter->fillRoundedRectangle(
        ui::RoundedRect(
            ui::RectF(card.left + padding, card.top + 58.0f, card.left + padding + 44.0f,
                        card.top + 61.0f),
            1.5f, 1.5f),
        *accentLine);

    float rowY = card.top + 70.0f;
    for (const auto& [label, value] : s.infoRows) {
        std::unique_ptr<gfx::Brush> key;
        key = m_painter->createSolidBrush(theme::rgb(theme::textDim, 0.92f));
        m_painter->drawText(label.c_str(), *m_fmtSmall, ui::RectF(card.left + padding, rowY, card.left + padding + labelWidth,
                                   rowY + rowHeight), *key, true);

        std::unique_ptr<gfx::Brush> text;
        text = m_painter->createSolidBrush(theme::rgb(theme::text, 0.92f));
        m_painter->drawText(value.c_str(), *m_fmtSmall, ui::RectF(card.left + padding + labelWidth + 24.0f, rowY,
                                   card.right - padding, rowY + rowHeight), *text, true);
        rowY += rowHeight;
    }

    if (!s.infoHint.empty()) {
        std::unique_ptr<gfx::Brush> hint;
        hint = m_painter->createSolidBrush(theme::rgb(theme::textDim, 0.72f));
        m_painter->drawText(s.infoHint.c_str(), *m_fmtSmall, ui::RectF(card.left + padding, rowY + 4.0f, card.right - padding,
                                   rowY + 30.0f), *hint, true);
    }
}

void Ui::drawTooltip(gfx::Painter& p, const UiState& s) {
    m_painter = &p;
    if (!s.showTooltip || s.tooltipText.empty()) return;

    const float labelWidth = m_fmtSmall->measureWidth(s.tooltipText);
    float shortcutWidth = 0.0f;
    if (!s.tooltipShortcut.empty()) {
        shortcutWidth = m_fmtSmall->measureWidth(s.tooltipShortcut) + 16.0f;
    }

    const float width =
        12.0f + labelWidth + (shortcutWidth > 0.0f ? shortcutWidth + 12.0f : 0.0f) + 12.0f;
    const float height = 30.0f;

    float x = s.tooltipX - width * 0.5f;
    float y = s.tooltipY - height;
    x = std::clamp(x, m_bounds.left + 6.0f, m_bounds.right - width - 6.0f);
    y = std::clamp(y, m_bounds.top + 6.0f, m_bounds.bottom - height - 6.0f);

    const gfx::Rect rect = ui::RectF(x, y, x + width, y + height);
    std::unique_ptr<gfx::Brush> background;
    background = m_painter->createSolidBrush(theme::rgb(theme::cardAlt, 0.97f));
    m_painter->fillRoundedRectangle(ui::RoundedRect(rect, theme::rSm, theme::rSm), *background);

    std::unique_ptr<gfx::Brush> border;
    border = m_painter->createSolidBrush(theme::border());
    m_painter->drawRoundedRectangle(ui::RoundedRect(rect, theme::rSm, theme::rSm), *border, 1.0f);

    std::unique_ptr<gfx::Brush> text;
    text = m_painter->createSolidBrush(theme::rgb(theme::text, 0.92f));
    m_painter->drawText(s.tooltipText.c_str(), *m_fmtSmall, ui::RectF(x + 12.0f, y, x + 12.0f + labelWidth + 2.0f, y + height), *text, false);

    if (shortcutWidth > 0.0f) {
        const float keyX = x + width - 12.0f - shortcutWidth;
        const gfx::Rect key =
            ui::RectF(keyX, y + 5.0f, keyX + shortcutWidth, y + height - 5.0f);

        std::unique_ptr<gfx::Brush> keyBackground;
        keyBackground = m_painter->createSolidBrush(theme::hoverFill());
        m_painter->fillRoundedRectangle(ui::RoundedRect(key, theme::rKey, theme::rKey),
                                  *keyBackground);

        std::unique_ptr<gfx::Brush> keyText;
        keyText = m_painter->createSolidBrush(theme::rgb(0xFFFFFF, 0.72f));
        m_painter->drawText(s.tooltipShortcut.c_str(), *m_fmtHint, key, *keyText, false);
    }
}

void Ui::drawToast(gfx::Painter& p, const UiState& s) {
    m_painter = &p;
    if (s.toastAlpha <= 0.01f || s.toastText.empty()) return;

    const float a = s.toastAlpha;
    const float width = m_fmtHint->measureWidth(s.toastText) + 36.0f;
    const float height = 36.0f;
    const float x = (m_bounds.left + m_bounds.right - width) * 0.5f;
    const float y = m_barTop - height - 20.0f;

    const gfx::Rect rect = ui::RectF(x, y, x + width, y + height);
    std::unique_ptr<gfx::Brush> background;
    background = m_painter->createSolidBrush(theme::rgb(theme::cardAlt, 0.94f * a));
    m_painter->fillRoundedRectangle(ui::RoundedRect(rect, theme::rMd, theme::rMd), *background);

    std::unique_ptr<gfx::Brush> border;
    border = m_painter->createSolidBrush(theme::border(0.10f * a));
    m_painter->drawRoundedRectangle(ui::RoundedRect(rect, theme::rMd, theme::rMd), *border, 1.0f);

    std::unique_ptr<gfx::Brush> text;
    text = m_painter->createSolidBrush(theme::rgb(theme::text, 0.94f * a));
    m_painter->drawText(s.toastText.c_str(), *m_fmtHint, rect, *text, true);
}
