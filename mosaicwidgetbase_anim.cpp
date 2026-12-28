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

// Cover-swap animation system — split from mosaicwidgetbase.cpp for
// readability. Same class, methods only (partial-class file).

#include "mosaicwidgetbase.h"
#include "mosaiclogging.h"

#include <QRandomGenerator>
#include <QTimer>
#include <QSet>
#include <QDebug>
#include <algorithm>
#include <cmath>
#include <gui/coverprovider.h>

MosaicWidgetBase::AnimType MosaicWidgetBase::effectiveAnimType() const
{
    if(m_animType != AnimType::Random) {
        return m_animType;
    }
    // Pick a random concrete type (excluding Random itself)
    const AnimType types[] = {AnimType::Flip3D, AnimType::Crossfade, AnimType::Slide, AnimType::Zoom, AnimType::PageCurl};
    return types[QRandomGenerator::global()->bounded(5)];
}

void MosaicWidgetBase::markAlbumSwapped(int albumIndex)
{
    // Bounded FIFO: evict the oldest entry once full. The previous code let
    // this set grow unbounded in Multiple/Wave scopes — after ~10 batches it
    // excluded most of the cache and the candidate pool collapsed to <2,
    // silently starving all future animation batches.
    if(m_recentSwappedAlbums.contains(albumIndex)) {
        return;
    }
    m_recentSwappedAlbums.insert(albumIndex);
    m_recentSwappedQueue.append(albumIndex);
    while(m_recentSwappedQueue.size() > MAX_RECENT_SWAPPED) {
        m_recentSwappedAlbums.remove(m_recentSwappedQueue.takeFirst());
    }
}

QList<int> MosaicWidgetBase::buildSwapCandidates(int maxCount, const QSet<int>& visibleAlbumIndices)
{
    // Random-sample order positions and keep those whose cover the provider
    // can already serve (scaledCache hit OR repository thumbnail ready).
    // Probing getCoverForPaint doubles as preloading: misses are tracked in
    // m_pendingPreload so coverAdded turns them into future candidates.
    QList<int> candidates;
    if(!m_coverProvider || m_coverPositions.isEmpty() || m_albumOrder.isEmpty()) {
        return candidates;
    }
    const QSize cellSize = m_coverPositions[0].size();
    const auto coverSize = Fooyin::CoverProvider::findThumbnailSize(cellSize);
    const int orderSize = static_cast<int>(m_albumOrder.size());
    const int samples = std::min(orderSize, std::max(96, maxCount * 4));
    QSet<int> seen;
    for(int s = 0; s < samples && candidates.size() < maxCount; ++s) {
        const int i = QRandomGenerator::global()->bounded(orderSize);
        if(seen.contains(i)) {
            continue;
        }
        seen.insert(i);
        const int albumIdx = m_albumOrder[i];
        if(albumIdx < 0 || albumIdx >= m_albums.size()
           || m_recentSwappedAlbums.contains(albumIdx)
           || m_coverMissing.contains(albumIdx) // confirmed no cover — never a candidate
           || visibleAlbumIndices.contains(albumIdx)) {
            continue;
        }
        const QPixmap px = getCoverForPaint(albumIdx, cellSize, coverSize);
        if(!px.isNull()) {
            candidates.append(i);
        } else {
            m_pendingPreload.insert(albumIdx);
            if(m_pendingPreload.size() > 60) {
                m_pendingPreload.clear();
            }
        }
    }
    return candidates;
}

void MosaicWidgetBase::preloadCovers(int count)
{
    // Request random non-visible covers so the swap-candidate pool grows
    // beyond the currently visible cells. Async loads are tracked in
    // m_pendingPreload — coverAdded inserts the finished cover into the cache.
    if(!m_coverProvider || m_coverPositions.isEmpty() || m_albumOrder.isEmpty()) {
        return;
    }
    const QSize cellSize = m_coverPositions[0].size();
    const auto preloadSize = Fooyin::CoverProvider::findThumbnailSize(cellSize);
    for(int i = 0; i < count; ++i) {
        const int randomAlbumIdx = QRandomGenerator::global()->bounded(m_albumOrder.size());
        const int albumIdx = m_albumOrder[randomAlbumIdx];
        if(albumIdx >= 0 && albumIdx < m_albums.size() && !m_scaledCache.contains(albumIdx)
           && !m_coverMissing.contains(albumIdx)
           && !m_pendingPreload.contains(albumIdx)) {
            const QPixmap px = getCoverForPaint(albumIdx, cellSize, preloadSize);
            if(px.isNull()) {
                m_pendingPreload.insert(albumIdx);
                if(m_pendingPreload.size() > 60) {
                    m_pendingPreload.clear(); // bound the set; stragglers get re-requested
                }
            }
        }
    }
}

void MosaicWidgetBase::skipAnimationBatch(const char* reason)
{
    // A skipped batch is invisible to the user — log why and retry sooner than
    // the full animation interval so animations start as soon as covers land
    // in the cache (previously, a cold cache meant silent skips forever).
    m_consecutiveSkips++;
    if(m_consecutiveSkips <= 3 || m_consecutiveSkips % 10 == 0) {
        qCDebug(lcAlbumMosaic) << "[Mosaic] animation batch skipped (x" << m_consecutiveSkips << "):" << reason
                 << "| cache:" << m_scaledCache.size()
                 << "visible:" << m_currentGridIndices.size()
                 << "pending:" << m_pendingPreload.size()
                 << "recent:" << m_recentSwappedAlbums.size();
    }
    // Starving: burst-preload now instead of waiting for the next batch —
    // resizes can shrink adaptiveMax and evict the non-visible pool, so we
    // must actively rebuild it or the retry loop starves forever.
    preloadCovers(8);
    if(!m_animRetryPending) {
        m_animRetryPending = true;
        QTimer::singleShot(1000, this, [this]() {
            m_animRetryPending = false;
            if(m_enableAnim && m_activeAnims.isEmpty()) {
                triggerAnimation();
            }
        });
    }
}

void MosaicWidgetBase::triggerAnimation()
{
    // Hard gate: the 50ms self-reschedule and retry singleShots can outlive a
    // user disable — without this check the last queued shot would start a
    // fresh batch even after m_animTimer->stop(). Clearing active anims snaps
    // their covers to the final state on the next repaint.
    if(!m_enableAnim) {
        if(!m_activeAnims.isEmpty()) {
            m_activeAnims.clear();
            update();
        }
        return;
    }

    if(m_coverPositions.isEmpty() || m_albumOrder.isEmpty() || !m_coverProvider) {
        return;
    }

    // Duration based on speed setting
    const int durationMs = [this]() {
        switch(m_animSpeed) {
            case AnimSpeed::Fast: return 250;
            case AnimSpeed::Slow: return 2000;
            default: return 800;
        }
    }();

    const int cols = m_columnCount;

    // Start new animations if none are active (timer-triggered)
    if(m_activeAnims.isEmpty()) {
        // Do NOT clear recent swaps here — we want to prevent the previous
        // batch's items from being swapped back (which would undo the animation)
        const int numCells = m_coverPositions.size();

        // Pre-load random covers into scaledCache to expand the pool of
        // swappable items beyond just the currently visible ones.
        // Adaptive: more preload when few visible covers (zoomed in),
        // less when many visible (zoomed out) to limit memory.
        {
            const int visibleCount = m_currentGridIndices.size();
            const int adaptiveMax = std::max(MAX_CACHE_SIZE, visibleCount * 3 / 2);
            const int headroom = adaptiveMax - m_scaledCache.size();
            preloadCovers(std::min(10, std::max(3, headroom / 3)));
        }

        // Safety net: verify m_albumOrder is still a valid permutation.
        // Past corruption (from duplicate swap targets) persists until regenerated.
        {
            QSet<int> seen;
            bool corrupted = false;
            for(int idx : m_albumOrder) {
                if(idx < 0 || idx >= m_albums.size() || seen.contains(idx)) {
                    corrupted = true;
                    break;
                }
                seen.insert(idx);
            }
            if(corrupted) {
                qWarning() << "[Mosaic] m_albumOrder corrupted, regenerating";
                randomizeGrid();
                return;
            }
        }

        // Build set of currently visible item indices to avoid duplicates
        QSet<int> visibleAlbumIndices;
        for(int idx : m_currentGridIndices) {
            visibleAlbumIndices.insert(idx);
        }

        if(m_animScope == AnimScope::Single) {
            // Single cell animation — only swap with items whose cover is ready
            ActiveAnim anim;
            anim.cellIndex = QRandomGenerator::global()->bounded(numCells);
            const int row = anim.cellIndex / cols;
            const int col = anim.cellIndex % cols;
            const int globalIndex = (row + m_scrollOffset) * cols + col;
            anim.orderIndex = ((globalIndex % m_albumOrder.size()) + m_albumOrder.size()) % m_albumOrder.size();
            anim.oldAlbumIndex = m_albumOrder[anim.orderIndex];

            QList<int> cachedAlbums = buildSwapCandidates(32, visibleAlbumIndices);
            if(cachedAlbums.isEmpty()) {
                skipAnimationBatch("single: no ready candidates");
                return;
            }

            // Pick a swap target from cached items only
            int swapWith = cachedAlbums[QRandomGenerator::global()->bounded(cachedAlbums.size())];
            anim.newAlbumIndex = m_albumOrder[swapWith];
            anim.swapWithOrderIndex = swapWith;
            markAlbumSwapped(anim.oldAlbumIndex);
            markAlbumSwapped(anim.newAlbumIndex);

            anim.animType = effectiveAnimType();
            anim.elapsed.start();
            m_activeAnims.append(anim);
        } else if(m_animScope == AnimScope::Multiple) {
            // Multiple random cells animate simultaneously (max 5 to limit CPU/GPU)
            // Only swap with items whose cover is ready and not visible
            QList<int> cachedAlbums = buildSwapCandidates(32, visibleAlbumIndices);
            if(cachedAlbums.size() < 2) {
                skipAnimationBatch("multiple: <2 ready candidates");
                return;
            }

            const int numToAnimate = std::min({5, numCells, static_cast<int>(cachedAlbums.size())});
            QSet<int> usedCells;
            QSet<int> usedOrders;
            for(int i = 0; i < numToAnimate; ++i) {
                ActiveAnim anim;
                int cell;
                int attempts = 0;
                do {
                    cell = QRandomGenerator::global()->bounded(numCells);
                    attempts++;
                } while(usedCells.contains(cell) && attempts < 20);
                if(usedCells.contains(cell)) continue;
                usedCells.insert(cell);

                anim.cellIndex = cell;
                anim.delayMs = i * 100; // Staggered start

                const int row = cell / cols;
                const int col = cell % cols;
                const int globalIndex = (row + m_scrollOffset) * cols + col;
                anim.orderIndex = ((globalIndex % m_albumOrder.size()) + m_albumOrder.size()) % m_albumOrder.size();
                anim.oldAlbumIndex = m_albumOrder[anim.orderIndex];

                // Pick from cached items only
                int swapWith = cachedAlbums[QRandomGenerator::global()->bounded(cachedAlbums.size())];
                int swapAttempts = 0;
                while((swapWith == anim.orderIndex || usedOrders.contains(swapWith)) && swapAttempts < 20) {
                    swapWith = cachedAlbums[QRandomGenerator::global()->bounded(cachedAlbums.size())];
                    swapAttempts++;
                }
                if(swapWith == anim.orderIndex || usedOrders.contains(swapWith)) continue;
                usedOrders.insert(swapWith);
                anim.newAlbumIndex = m_albumOrder[swapWith];
                anim.swapWithOrderIndex = swapWith;
                markAlbumSwapped(anim.oldAlbumIndex);
                markAlbumSwapped(anim.newAlbumIndex);

                anim.animType = effectiveAnimType();
                anim.elapsed.start();
                m_activeAnims.append(anim);
            }
        } else if(m_animScope == AnimScope::Wave) {
            // Wave: animate a few cells per column with a diagonal delay
            // Only swap with items whose cover is ready and not visible
            QList<int> cachedAlbums = buildSwapCandidates(64, visibleAlbumIndices);
            if(cachedAlbums.size() < 2) {
                skipAnimationBatch("wave: <2 ready candidates");
                return;
            }

            const int numCols = cols;
            const int visibleRows = m_coverPositions.size() / cols;
            if(visibleRows > 0 && numCols > 0) {
                const int waveTotalDelayMs = 1500;
                const int perColDelay = numCols > 1 ? waveTotalDelayMs / (numCols - 1) : 0;
                const int cellsPerCol = std::min(2, visibleRows);
                // Prevent duplicate cells and duplicate swap targets within the batch.
                // Without these, two anims can target the same m_albumOrder position
                // and permanently corrupt the permutation (duplicates + lost items).
                QSet<int> usedCells;
                QSet<int> usedOrders;
                for(int col = 0; col < numCols; ++col) {
                    for(int i = 0; i < cellsPerCol; ++i) {
                        const int row = QRandomGenerator::global()->bounded(visibleRows);
                        const int cell = row * cols + col;
                        if(cell >= m_coverPositions.size() || usedCells.contains(cell)) continue;
                        usedCells.insert(cell);

                        ActiveAnim anim;
                        anim.cellIndex = cell;
                        anim.delayMs = col * perColDelay + (row % 3) * 50;

                        const int globalIndex = (row + m_scrollOffset) * cols + col;
                        anim.orderIndex = ((globalIndex % m_albumOrder.size()) + m_albumOrder.size()) % m_albumOrder.size();
                        anim.oldAlbumIndex = m_albumOrder[anim.orderIndex];

                        // Pick from cached items only, no duplicate swap targets
                        int swapWith = cachedAlbums[QRandomGenerator::global()->bounded(cachedAlbums.size())];
                        int swapAttempts = 0;
                        while((swapWith == anim.orderIndex || usedOrders.contains(swapWith)) && swapAttempts < 20) {
                            swapWith = cachedAlbums[QRandomGenerator::global()->bounded(cachedAlbums.size())];
                            swapAttempts++;
                        }
                        if(swapWith == anim.orderIndex || usedOrders.contains(swapWith)) continue;
                        usedOrders.insert(swapWith);
                        anim.newAlbumIndex = m_albumOrder[swapWith];
                        anim.swapWithOrderIndex = swapWith;
                        markAlbumSwapped(anim.oldAlbumIndex);
                        markAlbumSwapped(anim.newAlbumIndex);

                        anim.animType = effectiveAnimType();
                        anim.elapsed.start();
                        m_activeAnims.append(anim);
                    }
                }
            }
        }
    }

    // A batch produced animations — reset the skip counter for the log throttle
    if(!m_activeAnims.isEmpty()) {
        m_consecutiveSkips = 0;
    }

    // Update all active animations
    for(int i = m_activeAnims.size() - 1; i >= 0; --i) {
        ActiveAnim& anim = m_activeAnims[i];
        const int elapsed = anim.elapsed.elapsed() - anim.delayMs;
        if(elapsed < 0) {
            continue; // Not started yet (staggered delay)
        }

        float t = std::min(1.0f, static_cast<float>(elapsed) / static_cast<float>(durationMs));
        float progress = t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) / 2.0f;

        // At 50%: swap m_albumOrder. Cover is guaranteed to be in scaledCache
        // because we only pick swap targets from cached items.
        if(progress >= 0.5f && !anim.newCoverReady && anim.newAlbumIndex >= 0 && anim.newAlbumIndex < m_albums.size()) {
            // Defensive check: only swap if m_albumOrder still holds the expected
            // values. If another anim touched these positions, cancel this anim
            // entirely to avoid corrupting the permutation (permanent duplicates).
            const bool orderValid = anim.orderIndex >= 0 && anim.orderIndex < m_albumOrder.size()
                                    && anim.swapWithOrderIndex >= 0 && anim.swapWithOrderIndex < m_albumOrder.size();
            const bool dataIntact = orderValid
                                    && m_albumOrder[anim.orderIndex] == anim.oldAlbumIndex
                                    && m_albumOrder[anim.swapWithOrderIndex] == anim.newAlbumIndex;
            if(!dataIntact) {
                qCDebug(lcAlbumMosaic) << "[Mosaic] anim cancelled: m_albumOrder changed mid-flight"
                         << "cell:" << anim.cellIndex << "order:" << anim.orderIndex;
                m_activeAnims.removeAt(i);
                continue;
            }
            anim.newCoverReady = true;
            m_albumOrder[anim.orderIndex] = anim.newAlbumIndex;
            m_albumOrder[anim.swapWithOrderIndex] = anim.oldAlbumIndex;
            // Rebuild m_currentGridIndices from m_albumOrder to keep all visible
            // cells in sync — otherwise the swap target cell keeps its old item
            // and creates a duplicate.
            const int numVisible = m_coverPositions.size();
            for(int cell = 0; cell < numVisible && cell < m_currentGridIndices.size(); ++cell) {
                const int row = cell / cols;
                const int col = cell % cols;
                const int globalIndex = (row + m_scrollOffset) * cols + col;
                const int orderIdx = ((globalIndex % m_albumOrder.size()) + m_albumOrder.size()) % m_albumOrder.size();
                m_currentGridIndices[cell] = m_albumOrder[orderIdx];
            }
        }

        // Remove completed animations
        if(progress >= 1.0f) {
            m_activeAnims.removeAt(i);
        }
    }

    update();

    if(!m_activeAnims.isEmpty()) {
        QTimer::singleShot(50, this, &MosaicWidgetBase::triggerAnimation); // ~20fps (smoother with multiple instances)
    }
}
