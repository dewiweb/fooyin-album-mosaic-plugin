/*
 * Album Mosaic Plugin
 * Copyright 2026, dewiweb
 *
 * Album Mosaic Plugin is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Album Mosaic Plugin is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Album Mosaic Plugin.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

// Painting + scaled-cover cache — split from mosaicwidgetbase.cpp for
// readability. Same class, methods only (partial-class file).

#include "mosaicwidgetbase.h"
#include "mosaiclogging.h"

#include <QPainter>
#include <QTimer>
#include <QSet>
#include <set>
#include <algorithm>
#include <cmath>
#include <QLinearGradient>
#include <QFont>
#include <QPainterPath>
#include <QDebug>
#include <gui/coverprovider.h>

void MosaicWidgetBase::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    painter.fillRect(rect(), m_bgColor);

    if(m_albums.isEmpty() || m_coverPositions.isEmpty()) {
        return;
    }

    // Feature: Adaptive cover size based on cell size
    const auto coverSize = Fooyin::CoverProvider::findThumbnailSize(m_coverPositions[0].size());

    // Duration based on speed setting (must match triggerAnimation)
    const int durationMs = [this]() {
        switch(m_animSpeed) {
            case AnimSpeed::Fast: return 250;
            case AnimSpeed::Slow: return 2000;
            default: return 800;
        }
    }();

    const int cornerRadius = tileRadius(m_coverPositions[0].size());
    auto clipRounded = [&painter, cornerRadius](const QRect& r) {
        if(cornerRadius > 0) {
            QPainterPath path;
            path.addRoundedRect(r, cornerRadius, cornerRadius);
            painter.setClipPath(path);
        }
    };

    for(int i = 0; i < m_coverPositions.size(); ++i) {
        const QRect& cell = m_coverPositions[i];
        const bool isHovered = (i == m_hoveredCellIndex);

        // Find if this cell has an active animation
        int animIdx = -1;
        float flipProgress = 0.0f;
        for(int a = 0; a < m_activeAnims.size(); ++a) {
            if(m_activeAnims[a].cellIndex == i) {
                const int elapsed = m_activeAnims[a].elapsed.elapsed() - m_activeAnims[a].delayMs;
                if(elapsed >= 0) {
                    float t = std::min(1.0f, static_cast<float>(elapsed) / static_cast<float>(durationMs));
                    flipProgress = t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) / 2.0f;
                    animIdx = a;
                    break;
                }
            }
        }
        const bool isAnimating = (animIdx >= 0);

        if(i < m_currentGridIndices.size()) {
            int albumIndex = m_currentGridIndices[i];
            if(albumIndex < m_albums.size()) {
                const AlbumInfo& album = m_albums[albumIndex];

                // Feature: Highlight currently playing item (pre-resolved index)
                const bool isPlaying = (albumIndex == m_playingAlbumIndex);

                // Use cached scaled cover — avoids loading + scaling every frame
                QPixmap scaledCover = getCoverForPaint(albumIndex, cell.size(), coverSize);

                // Always draw placeholder first (covers fade in over it)
                {
                    if(cornerRadius > 0) {
                        painter.save();
                        painter.setRenderHint(QPainter::Antialiasing, true);
                        clipRounded(cell);
                    }
                    QLinearGradient gradient(cell.topLeft(), cell.bottomRight());
                    gradient.setColorAt(0, QColor(60, 60, 70));
                    gradient.setColorAt(1, QColor(40, 40, 50));
                    painter.fillRect(cell, gradient);
                    if(cornerRadius > 0) {
                        painter.restore();
                    }
                }

                if(!scaledCover.isNull()) {
                    // Get fade progress (0-100), default to 100 if not fading
                    int fade = m_coverFadeProgress.value(albumIndex, 100);
                    qreal opacity = fade / 100.0;

                    // Fit the pixmap into the cell — handles stale-size cache
                    // entries during a resize drag (stretched until cache refreshes)
                    QRect destRect(QPoint(0, 0), scaledCover.size().scaled(cell.size(), Qt::KeepAspectRatio));
                    destRect.moveCenter(cell.center());

                    if(isAnimating) {
                        const ActiveAnim& anim = m_activeAnims[animIdx];
                        painter.save();
                        if(cornerRadius > 0) {
                            painter.setRenderHint(QPainter::Antialiasing, true);
                            clipRounded(destRect);
                        }

                        // Determine which item to show based on animation progress and cover readiness
                        const bool showNew = (flipProgress >= 0.5f && anim.newCoverReady);
                        int albumToShow = showNew ? anim.newAlbumIndex : anim.oldAlbumIndex;

                        QPixmap animCover = scaledCover;
                        QRect animRect = destRect;

                        if(albumToShow >= 0 && albumToShow < m_albums.size() && albumToShow != albumIndex) {
                            animCover = getCoverForPaint(albumToShow, cell.size(), coverSize);
                            if(!animCover.isNull()) {
                                animRect = QRect(QPoint(0, 0), animCover.size().scaled(cell.size(), Qt::KeepAspectRatio));
                                animRect.moveCenter(cell.center());
                            } else {
                                animCover = scaledCover;
                            }
                        }

                        switch(anim.animType) {
                            case AnimType::Flip3D: {
                                float angle = flipProgress * 180.0f;
                                float scaleX = std::cos(angle * M_PI / 180.0f);
                                const float absScale = std::abs(scaleX);

                                // Shadow
                                const float shadowAlpha = (1.0f - absScale) * 120.0f;
                                if(shadowAlpha > 10.0f) {
                                    QRect shadowRect = animRect.adjusted(4, 6, 4, 6);
                                    painter.setPen(Qt::NoPen);
                                    painter.setBrush(QColor(0, 0, 0, static_cast<int>(shadowAlpha)));
                                    painter.drawRoundedRect(shadowRect, 4, 4);
                                }

                                // Perspective transform
                                const float verticalLift = (1.0f - absScale) * 0.08f;
                                const float shear = (1.0f - absScale) * 0.03f * (scaleX > 0 ? 1.0f : -1.0f);
                                painter.translate(animRect.center());
                                painter.scale(absScale, 1.0f + verticalLift);
                                if(std::abs(shear) > 0.001f) painter.shear(shear, 0);
                                painter.translate(-animRect.center());

                                // Dim for depth
                                painter.setOpacity(0.5f + 0.5f * absScale);
                                painter.drawPixmap(animRect, animCover);
                                painter.setOpacity(1.0);

                                // Edge highlight
                                if(absScale < 0.15f) {
                                    const float edgeAlpha = (1.0f - absScale / 0.15f) * 200.0f;
                                    painter.setPen(QPen(QColor(220, 220, 255, static_cast<int>(edgeAlpha)), 2));
                                    painter.drawLine(animRect.topLeft(), animRect.bottomLeft());
                                    painter.drawLine(animRect.topRight(), animRect.bottomRight());
                                }
                                break;
                            }

                            case AnimType::Crossfade: {
                                // Draw new cover at full opacity as the base layer (only if ready),
                                // then overlay old cover with decreasing opacity on top.
                                // This avoids showing the black background during the transition.
                                if(showNew && albumToShow != albumIndex) {
                                    painter.drawPixmap(animRect, animCover);
                                    painter.setOpacity(1.0f - flipProgress);
                                    painter.drawPixmap(animRect, scaledCover);
                                } else {
                                    // New cover not ready — just fade old cover slightly
                                    painter.setOpacity(1.0f - flipProgress * 0.3f);
                                    painter.drawPixmap(animRect, scaledCover);
                                }
                                painter.setOpacity(1.0f);
                                break;
                            }

                            case AnimType::Slide: {
                                // Old cover slides up and out, new cover slides up from bottom
                                const int slideOffset = static_cast<int>(cell.height() * flipProgress);
                                if(!showNew || albumToShow == albumIndex) {
                                    // Still showing old — slide up
                                    QRect slideRect = animRect.translated(0, -slideOffset);
                                    painter.setOpacity(1.0f - flipProgress);
                                    painter.drawPixmap(slideRect, scaledCover);
                                } else {
                                    // Old slides up and out
                                    QRect oldRect = animRect.translated(0, -slideOffset);
                                    painter.setOpacity(1.0f - flipProgress);
                                    painter.drawPixmap(oldRect, scaledCover);

                                    // New slides up from bottom
                                    QRect newRect = animRect.translated(0, cell.height() - slideOffset);
                                    painter.setOpacity(flipProgress);
                                    painter.drawPixmap(newRect, animCover);
                                }
                                painter.setOpacity(1.0f);
                                break;
                            }

                            case AnimType::Zoom: {
                                // Old cover zooms out and fades, new cover zooms in and fades in
                                const float oldScale = 1.0f - flipProgress * 0.5f;
                                const float newScale = 0.5f + flipProgress * 0.5f;

                                // Draw old (zooming out)
                                painter.setOpacity(1.0f - flipProgress);
                                painter.translate(animRect.center());
                                painter.scale(oldScale, oldScale);
                                painter.translate(-animRect.center());
                                painter.drawPixmap(animRect, scaledCover);
                                painter.restore();
                                painter.save();
                                if(cornerRadius > 0) {
                                    painter.setRenderHint(QPainter::Antialiasing, true);
                                    clipRounded(destRect);
                                }

                                // Draw new (zooming in) if ready
                                if(showNew && albumToShow != albumIndex) {
                                    painter.setOpacity(flipProgress);
                                    painter.translate(animRect.center());
                                    painter.scale(newScale, newScale);
                                    painter.translate(-animRect.center());
                                    painter.drawPixmap(animRect, animCover);
                                }
                                painter.setOpacity(1.0f);
                                break;
                            }

                            case AnimType::PageCurl: {
                                // Simulate page curl: clip reveals new cover progressively
                                // from the right edge, old cover curls away
                                const float curlWidth = flipProgress * animRect.width();

                                // Draw old cover with curl shadow
                                painter.drawPixmap(animRect, scaledCover);

                                // Darken the curling part
                                if(flipProgress > 0.01f && flipProgress < 0.99f) {
                                    QRect curlRect = animRect;
                                    curlRect.setLeft(animRect.right() - static_cast<int>(curlWidth));
                                    QLinearGradient curlGrad(curlRect.topLeft(), curlRect.topRight());
                                    curlGrad.setColorAt(0, QColor(0, 0, 0, 0));
                                    curlGrad.setColorAt(1, QColor(0, 0, 0, static_cast<int>(120 * flipProgress)));
                                    painter.fillRect(curlRect, curlGrad);
                                }

                                // Draw new cover revealed from left
                                if(showNew && albumToShow != albumIndex) {
                                    painter.save();
                                    QRect clipRect = animRect;
                                    clipRect.setWidth(static_cast<int>(animRect.width() * flipProgress));
                                    painter.setClipRect(clipRect);
                                    painter.drawPixmap(animRect, animCover);
                                    painter.restore();

                                    // Curl edge shadow on new cover
                                    if(flipProgress > 0.01f && flipProgress < 0.99f) {
                                        QRect edgeRect = animRect;
                                        edgeRect.setLeft(static_cast<int>(animRect.width() * flipProgress) - 3);
                                        edgeRect.setWidth(6);
                                        QLinearGradient edgeGrad(edgeRect.topLeft(), edgeRect.topRight());
                                        edgeGrad.setColorAt(0, QColor(0, 0, 0, 80));
                                        edgeGrad.setColorAt(0.5, QColor(0, 0, 0, 40));
                                        edgeGrad.setColorAt(1, QColor(0, 0, 0, 0));
                                        painter.fillRect(edgeRect, edgeGrad);
                                    }
                                }
                                break;
                            }

                            case AnimType::Random:
                                // Random is resolved to a concrete type when the
                                // animation starts; it never reaches paint.
                                break;
                        }

                        if(isHovered) {
                            painter.setPen(QPen(QColor(255, 255, 255, 100), 3));
                            painter.setBrush(Qt::NoBrush);
                            painter.drawRoundedRect(destRect, cornerRadius, cornerRadius);
                        }

                        painter.restore();
                    } else {
                        painter.save();
                        painter.setOpacity(opacity);
                        if(cornerRadius > 0) {
                            painter.setRenderHint(QPainter::Antialiasing, true);
                            clipRounded(destRect);
                        }
                        if(isHovered) {
                            painter.setPen(QPen(QColor(255, 255, 255, 100), 3));
                            painter.setBrush(Qt::NoBrush);
                            painter.drawRoundedRect(destRect, cornerRadius, cornerRadius);
                            painter.drawPixmap(destRect, scaledCover);
                        } else {
                            painter.drawPixmap(destRect, scaledCover);
                        }
                        painter.restore();
                    }

                    // Feature: Highlight currently playing item with green border
                    if(isPlaying) {
                        painter.setPen(QPen(QColor(0, 200, 0, 200), 4));
                        painter.setBrush(Qt::NoBrush);
                        painter.drawRoundedRect(cell, cornerRadius, cornerRadius);
                    }

                    if(isHovered) {
                        painter.setPen(QColor(255, 255, 255));
                        QFont font = painter.font();
                        font.setPixelSize(cell.height() / 10);
                        font.setBold(true);
                        painter.setFont(font);

                        QString shortName = album.album;
                        if(shortName.length() > 20) {
                            shortName = shortName.left(17) + "...";
                        }

                        QRect textRect = destRect;
                        textRect.setHeight(cell.height() / 5);
                        textRect.moveBottom(destRect.bottom() - 5);

                        painter.fillRect(textRect, QColor(0, 0, 0, 150));
                        painter.drawText(textRect, Qt::AlignCenter, shortName);
                    }
                } else {
                    // No cover — draw mode-specific placeholder
                    drawPlaceholder(painter, cell, album);

                    // Common overlays for placeholder cells
                    if(isHovered) {
                        painter.setPen(QPen(QColor(255, 255, 255, 100), 3));
                        painter.setBrush(Qt::NoBrush);
                        painter.drawRoundedRect(cell, cornerRadius, cornerRadius);
                    }

                    if(isPlaying) {
                        painter.setPen(QPen(QColor(0, 200, 0, 200), 4));
                        painter.setBrush(Qt::NoBrush);
                        painter.drawRoundedRect(cell, cornerRadius, cornerRadius);
                    }
                }
            }
        }
    }

    // A-Z jump bar — right-edge overlay, only under Alphabetical sort.
    // Letters with no matching item are dimmed.
    if(letterBarEnabled()) {
        const QRect bar = letterBarRect();
        painter.fillRect(bar, QColor(0, 0, 0, 90));

        constexpr int letterCount = 27; // A-Z + '#'
        const int rowH = std::max(1, bar.height() / letterCount);
        QFont font = painter.font();
        font.setPixelSize(std::max(9, rowH - 4));
        font.setBold(true);
        painter.setFont(font);

        const auto& index = letterIndex();
        for(int i = 0; i < letterCount; ++i) {
            const QChar letter = (i == 26) ? QLatin1Char('#') : QChar('A' + i);
            const QRect r{bar.x(), bar.y() + i * rowH, bar.width(), rowH};
            painter.setPen(index.contains(letter) ? QColor(255, 255, 255, 230)
                                                  : QColor(255, 255, 255, 60));
            painter.drawText(r, Qt::AlignCenter, QString(letter));
        }
    }

    // Cover loading is handled by CoverProvider's async scan + coverAdded signal.
    // No need to schedule repaints here.
}

void MosaicWidgetBase::resizeEvent(QResizeEvent* event)
{
    Q_UNUSED(event)
    // Position sort combo in top-right corner
    if(m_sortCombo) {
        m_sortCombo->move(width() - m_sortCombo->width() - 8, 8);
    }
    // Relayout immediately (cheap index math) so cells track the resize.
    // Covers are drawn stretched during the drag — see getCoverForPaint.
    updateMosaic();
    update();

    // Debounce the expensive work: invalidating the scaled cache triggers a
    // re-scale of every visible cover. During a drag-resize this fires dozens
    // of times per second — coalesce until the resize settles.
    if(!m_resizeTimer) {
        m_resizeTimer = new QTimer(this);
        m_resizeTimer->setSingleShot(true);
        m_resizeTimer->setInterval(80);
        connect(m_resizeTimer, &QTimer::timeout, this, [this]() {
            invalidateScaledCache();
            update();
            updateVisibleThumbnailKeys();
        });
    }
    m_resizeTimer->start();
}

void MosaicWidgetBase::invalidateScaledCache()
{
    m_scaledCache.clear();
    m_coverMissing.clear();
    m_coverStale.clear();
    m_coverStaleRetries.clear();
    m_scaledCacheCellSize = QSize(0, 0);
}

QPixmap MosaicWidgetBase::getCoverForPaint(int itemIndex, const QSize& cellSize, const Fooyin::ThumbnailSize& coverSize)
{
    // Return scaled cache if available — even at a stale size. During a resize
    // drag the cell size changes every frame; re-scaling every cover each frame
    // would stall the UI. The paint path stretches stale pixmaps instead, and
    // the debounced resize timer invalidates the cache once the drag settles.
    // coverAdded marks entries stale instead of dropping them: the previous
    // pixmap keeps displaying until a refetch resolves. During scroll the
    // provider emits coverAdded per reloaded thumbnail — dropping the pixmap
    // on every event made tiles flash back to the placeholder each time.
    if(m_scaledCache.contains(itemIndex) && !m_coverStale.contains(itemIndex)) {
        return m_scaledCache[itemIndex];
    }

    // Confirmed cover-less items are NOT re-probed every frame — fetchCover
    // does several stat calls plus a provider lookup per call, which is heavy
    // at ~100 visible tiles × 20fps. coverAdded / invalidateScaledCache clear
    // entries when a cover may have appeared.
    if(m_coverMissing.contains(itemIndex) && !m_coverStale.contains(itemIndex)) {
        return {};
    }

    if(!m_coverProvider || itemIndex < 0 || itemIndex >= m_albums.size()) {
        return {};
    }

    const AlbumInfo& album = m_albums[itemIndex];
    if(!album.track.isValid()) {
        return {};
    }

    // Mode-specific cover lookup (provider + fallbacks)
    QPixmap cover = fetchCover(album, coverSize);
    if(isNoCoverPixmap(cover)) {
        const bool wasStale = m_coverStale.remove(itemIndex);
        if(m_scaledCache.contains(itemIndex)) {
            // Refetch returned nothing (provider reload still in flight) —
            // keep serving the previous cover rather than dipping to the
            // placeholder. Bounded retries: a genuinely removed cover drops
            // once the provider confirms there is no new one coming.
            if(++m_coverStaleRetries[itemIndex] < 50) {
                m_coverStale.insert(itemIndex);
                return m_scaledCache[itemIndex];
            }
            qCDebug(lcAlbumMosaic) << "[MosaicDBG]" << name() << "item" << itemIndex
                     << "cover gone after 50 stale retries -> placeholder";
            m_coverStaleRetries.remove(itemIndex);
            m_scaledCache.remove(itemIndex);
        }
        m_coverMissing.insert(itemIndex);
        if(wasStale) {
            qCDebug(lcAlbumMosaic) << "[MosaicDBG]" << name() << "item" << itemIndex
                     << "stale refetch -> no cover -> missing";
        }
        return {}; // coverAdded will fire when the real cover is available
    }
    if(m_coverStale.remove(itemIndex)) {
        qCDebug(lcAlbumMosaic) << "[MosaicDBG]" << name() << "item" << itemIndex
                 << "stale refetch -> cover OK (key" << cover.cacheKey() << ")";
    }
    m_coverStaleRetries.remove(itemIndex);
    // Fade-in only on a genuine missing→covered transition. A tile whose
    // cover was merely evicted from the scaled cache by scrolling is NOT
    // missing — re-fading it on every scroll pass looks like flicker.
    const bool isNewCover = m_coverMissing.remove(itemIndex) && !m_scaledCache.contains(itemIndex);

    // Scale to cell size and cache
    // Adaptive cache limit: visible covers + 50% headroom for preloaded swap candidates
    const int visibleCount = m_currentGridIndices.size();
    const int adaptiveMax = std::max(MAX_CACHE_SIZE, visibleCount * 3 / 2);
    while(m_scaledCache.size() >= adaptiveMax) {
        // Build set of currently visible item indices
        QSet<int> visibleIndices;
        for(int idx : m_currentGridIndices) {
            visibleIndices.insert(idx);
        }
        // Find first non-visible entry to evict
        int toRemove = -1;
        for(auto it = m_scaledCache.begin(); it != m_scaledCache.end(); ++it) {
            if(!visibleIndices.contains(it.key())) {
                toRemove = it.key();
                break;
            }
        }
        // If all are visible, evict the oldest (begin)
        if(toRemove == -1) {
            toRemove = m_scaledCache.begin().key();
        }
        m_scaledCache.remove(toRemove);
    }

    // Scale at device pixels for HiDPI sharpness (CoverWidget does the same).
    // A dpr=2 pixmap drawn into a logical-size rect renders at full resolution.
    const double dpr = devicePixelRatioF();
    QPixmap scaled = cover.scaled(cellSize * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    scaled.setDevicePixelRatio(dpr);
    m_scaledCache[itemIndex] = scaled;
    m_scaledCacheCellSize = cellSize;

    // Fade-in only for genuinely new visible covers (previously nothing
    // cached). A stale entry being refreshed swaps instantly — no dip.
    if(isNewCover && m_currentGridIndices.contains(itemIndex)) {
        m_coverFadeProgress[itemIndex] = 0;
        if(m_fadeTimer && !m_fadeTimer->isActive()) {
            m_fadeTimer->start();
        }
    }
    return scaled;
}

void MosaicWidgetBase::updateVisibleThumbnailKeys()
{
    if(!m_coverProvider || m_coverPositions.isEmpty()) {
        return;
    }

    const auto coverSize = Fooyin::CoverProvider::findThumbnailSize(m_coverPositions[0].size());
    std::set<QString> keys;

    for(int albumIndex : m_currentGridIndices) {
        if(albumIndex < 0 || albumIndex >= m_albums.size()) continue;
        const AlbumInfo& album = m_albums[albumIndex];
        if(!album.track.isValid()) continue;
        keys.insert(m_coverProvider->thumbnailCacheKey(album.track, coverSize, coverType()));
    }

    m_coverProvider->setVisibleThumbnailKeys(this, keys);
}

void MosaicWidgetBase::advanceFade()
{
    bool anyFading = false;
    for(int albumIndex : m_currentGridIndices) {
        if(!m_coverFadeProgress.contains(albumIndex)) continue;
        int progress = m_coverFadeProgress[albumIndex];
        if(progress < 100) {
            progress = qMin(100, progress + 100 / FADE_STEPS);
            m_coverFadeProgress[albumIndex] = progress;
            anyFading = true;
        }
    }

    if(anyFading) {
        update();
    } else {
        m_fadeTimer->stop();
    }
}
