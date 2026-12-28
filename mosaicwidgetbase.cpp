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

#include "mosaicwidgetbase.h"
#include "mosaiclogging.h"
#include "mosaicsettingsdialog.h"

#include <QPainter>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QRandomGenerator>
#include <QTimer>
#include <QCollator>
#include <QSet>
#include <set>
#include <QDebug>
#include <algorithm>
#include <numeric>
#include <QLinearGradient>
#include <QFont>
#include <QPainterPath>
#include <QRegion>
#include <QMenu>
#include <QJsonObject>
#include <QFileInfo>
#include <cmath>
#include <core/library/musiclibrary.h>
#include <core/library/tracksort.h>
#include <core/player/playercontroller.h>
#include <core/playlist/playlisthandler.h>
#include <core/playlist/playlist.h>
#include <core/track.h>
#include <gui/coverprovider.h>
#include <gui/coverrepository.h>
#include <gui/coverartworktypes.h>
#include <gui/trackselectioncontroller.h>
#include <gui/widgets/tooltip.h>
#include <utils/actions/widgetcontext.h>
#include <core/plugins/coreplugincontext.h>
#include <utils/settings/settingsmanager.h>

QString MosaicWidgetBase::animTypeKey(AnimType t)
{
    switch(t) {
        case AnimType::Crossfade: return QStringLiteral("Crossfade");
        case AnimType::Slide:     return QStringLiteral("Slide");
        case AnimType::Zoom:      return QStringLiteral("Zoom");
        case AnimType::PageCurl:  return QStringLiteral("PageCurl");
        case AnimType::Random:    return QStringLiteral("Random");
        default:                  return QStringLiteral("Flip3D");
    }
}

MosaicWidgetBase::AnimType MosaicWidgetBase::animTypeFromKey(const QString& s)
{
    if(s == QLatin1String("Crossfade")) return AnimType::Crossfade;
    if(s == QLatin1String("Slide"))     return AnimType::Slide;
    if(s == QLatin1String("Zoom"))      return AnimType::Zoom;
    if(s == QLatin1String("PageCurl"))  return AnimType::PageCurl;
    if(s == QLatin1String("Random"))    return AnimType::Random;
    return AnimType::Flip3D;
}

QString MosaicWidgetBase::animSpeedKey(AnimSpeed s)
{
    switch(s) {
        case AnimSpeed::Fast: return QStringLiteral("Fast");
        case AnimSpeed::Slow: return QStringLiteral("Slow");
        default:              return QStringLiteral("Medium");
    }
}

MosaicWidgetBase::AnimSpeed MosaicWidgetBase::animSpeedFromKey(const QString& s)
{
    if(s == QLatin1String("Fast")) return AnimSpeed::Fast;
    if(s == QLatin1String("Slow")) return AnimSpeed::Slow;
    return AnimSpeed::Medium;
}

QString MosaicWidgetBase::animScopeKey(AnimScope s)
{
    switch(s) {
        case AnimScope::Multiple: return QStringLiteral("Multiple");
        case AnimScope::Wave:     return QStringLiteral("Wave");
        default:                  return QStringLiteral("Single");
    }
}

MosaicWidgetBase::AnimScope MosaicWidgetBase::animScopeFromKey(const QString& s)
{
    if(s == QLatin1String("Multiple")) return AnimScope::Multiple;
    if(s == QLatin1String("Wave"))     return AnimScope::Wave;
    return AnimScope::Single;
}

QString MosaicWidgetBase::sortModeKey(SortMode m)
{
    switch(m) {
        case SortMode::Year:      return QStringLiteral("Year");
        case SortMode::YearDesc:  return QStringLiteral("YearDesc");
        case SortMode::Rating:    return QStringLiteral("Rating");
        case SortMode::PlayCount: return QStringLiteral("PlayCount");
        case SortMode::Recent:    return QStringLiteral("Recent");
        case SortMode::Alphabetical: return QStringLiteral("Alphabetical");
        default:                  return QStringLiteral("Random");
    }
}

MosaicWidgetBase::SortMode MosaicWidgetBase::sortModeFromKey(const QString& s)
{
    if(s == QLatin1String("Year"))         return SortMode::Year;
    if(s == QLatin1String("YearDesc"))     return SortMode::YearDesc;
    if(s == QLatin1String("Rating"))       return SortMode::Rating;
    if(s == QLatin1String("PlayCount"))    return SortMode::PlayCount;
    if(s == QLatin1String("Recent"))       return SortMode::Recent;
    if(s == QLatin1String("Alphabetical")) return SortMode::Alphabetical;
    return SortMode::Random;
}

// Interval between animation batches: speed base × scope factor.
// More simultaneous animations = longer pause to reduce CPU.
int MosaicWidgetBase::animIntervalMs() const
{
    int base = 3000;
    switch(m_animSpeed) {
        case AnimSpeed::Fast: base = 1500; break;
        case AnimSpeed::Slow: base = 6000; break;
        default: break;
    }
    switch(m_animScope) {
        case AnimScope::Multiple: return static_cast<int>(base * 1.5);
        case AnimScope::Wave:     return base * 2;
        default:                  return base;
    }
}

QString MosaicWidgetBase::settingsKey(const QString& name) const
{
    return settingsPrefix() + QStringLiteral("/") + name;
}

namespace {
// First A-Z letter of a display name, accent-folded ("Émilie" -> 'E').
// Non-Latin/digit/empty names bucket under '#'.
QChar letterForName(const QString& name)
{
    const QString decomposed = name.normalized(QString::NormalizationForm_KD);
    for(const QChar c : decomposed) {
        if(c.isLetterOrNumber()) {
            const QChar u = c.toUpper();
            return (u >= 'A' && u <= 'Z') ? u : QLatin1Char('#');
        }
    }
    return QLatin1Char('#');
}
} // namespace

bool MosaicWidgetBase::letterBarEnabled() const
{
    // Only meaningful (and shown) under Alphabetical sort, and only when the
    // grid actually scrolls — no point offering jumps that don't move.
    return m_sortMode == SortMode::Alphabetical && m_albumOrder.size() > m_coverPositions.size();
}

QRect MosaicWidgetBase::letterBarRect() const
{
    const int top = m_sortCombo ? m_sortCombo->geometry().bottom() + 6 : 0;
    return {width() - 24, top, 24, qMax(0, height() - top)};
}

const QHash<QChar, int>& MosaicWidgetBase::letterIndex()
{
    if(m_letterIndex.isEmpty()) {
        for(int i = 0; i < m_albumOrder.size(); ++i) {
            const int albumIdx = m_albumOrder[i];
            if(albumIdx < 0 || albumIdx >= m_albums.size()) {
                continue;
            }
            const QChar letter = letterForName(m_albums[albumIdx].album);
            if(!m_letterIndex.contains(letter)) {
                m_letterIndex.insert(letter, i); // first position in sorted order
            }
        }
    }
    return m_letterIndex;
}

void MosaicWidgetBase::jumpToLetter(QChar letter)
{
    if(!letterBarEnabled() || m_columnCount <= 0) {
        return;
    }
    const int pos = letterIndex().value(letter, -1);
    if(pos < 0) {
        return;
    }
    // scrollOffset is in rows — land the letter's first item on the top row
    m_scrollOffset = pos / m_columnCount;
    m_activeAnims.clear();
    updateMosaic();
    update();
    updateVisibleThumbnailKeys();
}

MosaicWidgetBase::MosaicWidgetBase(Fooyin::GuiPluginContext* guiContext, Fooyin::CorePluginContext* coreContext, Fooyin::CoverProvider* coverProvider, QWidget* parent)
    : FyWidget{parent}
    , m_guiContext{guiContext}
    , m_coreContext{coreContext}
    , m_coverProvider{coverProvider}
    , m_animTimer{new QTimer(this)}
{
    // Settings are loaded by the subclass constructor via loadSettings() —
    // settingsPrefix() is virtual and cannot be resolved from here.

    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus); // enables type-to-jump letter keys
    // Allow Fooyin's SearchBar to connect to this widget and send search events
    setFeature(FyWidget::Search);
    connect(m_animTimer, &QTimer::timeout, this, &MosaicWidgetBase::triggerAnimation);

    // Store placeholder cache key for cover comparison
    if(m_coverProvider) {
        m_placeholderCacheKey = m_coverProvider->placeholderCover().cacheKey();
    }

    // Fade-in timer — advances cover fade progress at ~20fps
    m_fadeTimer = new QTimer(this);
    m_fadeTimer->setInterval(50);
    connect(m_fadeTimer, &QTimer::timeout, this, &MosaicWidgetBase::advanceFade);

    // Coalesced repaint timer — a burst of cover arrivals (download pass,
    // initial scan) becomes one repaint instead of one per cover, so the grid
    // doesn't flash continuously while artist covers stream in.
    m_repaintTimer = new QTimer(this);
    m_repaintTimer->setSingleShot(true);
    m_repaintTimer->setInterval(60);
    connect(m_repaintTimer, &QTimer::timeout, this, qOverload<>(&QWidget::update));

    // Tooltip hide timer — delays hiding the tooltip for a smoother feel
    m_toolTipTimer = new QTimer(this);
    m_toolTipTimer->setSingleShot(true);
    m_toolTipTimer->setInterval(500);
    connect(m_toolTipTimer, &QTimer::timeout, this, [this]() {
        if(m_toolTip) m_toolTip->hide();
    });

    // Fooyin styled ToolTip — parented to this widget so it is destroyed with it
    m_toolTip = new Fooyin::ToolTip(this);
    m_toolTip->setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint);
    // Semi-transparent dark style: black bg at 50% opacity, white text, subtle border
    QPalette tipPalette = m_toolTip->palette();
    tipPalette.setColor(QPalette::Highlight, QColor(0, 0, 0, 128));
    tipPalette.setColor(QPalette::HighlightedText, QColor(255, 255, 255, 220));
    m_toolTip->setPalette(tipPalette);
    m_toolTip->hide();

    // TrackSorter for idiomatic Fooyin sorting
    m_trackSorter = std::make_unique<Fooyin::TrackSorter>();

    // WidgetContext for TrackSelectionController integration
    // This allows Fooyin's standard context menu actions (Play, Queue, Add to Playlist) to work
    m_widgetContext = new Fooyin::WidgetContext(this, Fooyin::Context{Fooyin::Constants::Context::Global}, this);

    // Inline sort bar — minimal combo in top-right corner.
    // Items are rebuilt per widget type via rebuildSortCombo().
    m_sortCombo = new QComboBox(this);
    m_sortCombo->setToolTip(tr("Sort"));
    m_sortCombo->setFixedSize(90, 24);
    m_sortCombo->setStyleSheet(QStringLiteral(
        "QComboBox { background-color: rgba(0,0,0,180); color: white; border: 1px solid #444; border-radius: 3px; font-size: 11px; }"
        "QComboBox::drop-down { border: none; width: 16px; }"
        "QComboBox QAbstractItemView { background-color: #222; color: white; selection-background-color: #444; }"));
    connect(m_sortCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MosaicWidgetBase::onSortChanged);

    // Library scans can emit several batches in quick succession. Coalesce
    // them into one reload instead of rebuilding the whole grid per batch.
    m_libraryReloadTimer = new QTimer(this);
    m_libraryReloadTimer->setSingleShot(true);
    m_libraryReloadTimer->setInterval(400);
    connect(m_libraryReloadTimer, &QTimer::timeout, this, [this]() { loadItems(); });

    // Bug 8: Connect to MusicLibrary signals for dynamic updates
    if(m_coreContext && m_coreContext->library) {
        connect(m_coreContext->library, &Fooyin::MusicLibrary::tracksLoaded, this,
                &MosaicWidgetBase::scheduleLibraryReload);
        connect(m_coreContext->library, &Fooyin::MusicLibrary::tracksAdded, this,
                &MosaicWidgetBase::scheduleLibraryReload);
        connect(m_coreContext->library, &Fooyin::MusicLibrary::tracksDeleted, this,
                &MosaicWidgetBase::scheduleLibraryReload);
        connect(m_coreContext->library, &Fooyin::MusicLibrary::tracksMetadataChanged, this,
                &MosaicWidgetBase::scheduleLibraryReload);
        connect(m_coreContext->library, &Fooyin::MusicLibrary::tracksUpdated, this,
                &MosaicWidgetBase::scheduleLibraryReload);
        connect(m_coreContext->library, &Fooyin::MusicLibrary::tracksSorted, this,
                &MosaicWidgetBase::scheduleLibraryReload);
    }

    // Feature: Highlight currently playing item
    if(m_coreContext && m_coreContext->playerController) {
        connect(m_coreContext->playerController, &Fooyin::PlayerController::currentTrackChanged, this, [this](const Fooyin::Track& track) {
            m_currentPlayingAlbum = track.album();
            m_currentPlayingArtist = track.effectiveAlbumArtist(true);
            // Pre-resolve the index once — avoids per-cell compares per repaint.
            m_playingAlbumIndex = m_albumKeyToIndex.value(itemKeyForTrack(track), -1);
            update();
        });
    }

    // Cover invalidation — shared lookup, mode-specific extra work goes to
    // the onCoverAdded() hook. coverAdded fires for any cover type on any
    // track; the itemKeyForTrack() mapping keeps lookups O(1).
    if(m_coverProvider) {
        connect(m_coverProvider, &Fooyin::CoverProvider::coverAdded, this, [this](const Fooyin::Track& track) {
            const int itemIndex = m_albumKeyToIndex.value(itemKeyForTrack(track), -1);
            if(itemIndex < 0) {
                return;
            }
            qCDebug(lcAlbumMosaic) << "[MosaicDBG]" << name() << "coverAdded:"
                     << track.effectiveAlbumArtist(true) << "|" << track.album()
                     << "-> item" << itemIndex
                     << "cached:" << m_scaledCache.contains(itemIndex)
                     << "missing:" << m_coverMissing.contains(itemIndex)
                     << "visible:" << m_currentGridIndices.contains(itemIndex);
            // Mark stale instead of dropping the pixmap: the tile keeps its
            // current cover while the refetch resolves. Dropping it made
            // every coverAdded flash the tile back to its placeholder — and
            // during scroll the provider emits coverAdded per reloaded
            // thumbnail, so tiles flickered continuously. m_coverMissing is
            // left for getCoverForPaint so it can tell a genuine
            // missing→covered transition (fade) from a mere cache reload.
            m_coverStale.insert(itemIndex);
            m_coverStaleRetries[itemIndex] = 0;
            // If this cover was requested by the animation preload, put it
            // into the scaled cache now. Otherwise the swap-candidate pool
            // stays empty until the user scrolls (preloaded items are
            // never painted, so getCoverForPaint is never re-called).
            if(m_pendingPreload.remove(itemIndex) && !m_coverPositions.isEmpty()) {
                const QSize cellSize = m_coverPositions[0].size();
                const auto coverSize = Fooyin::CoverProvider::findThumbnailSize(cellSize);
                getCoverForPaint(itemIndex, cellSize, coverSize);
            }
            requestRepaint(); // coalesce bursts — one repaint per ~60ms

            onCoverAdded(track, itemIndex);
        });
    }

    // loadItems() builds m_albums, then calls randomizeGrid()
    // which builds m_albumOrder and calls updateMosaic().
    // Delayed to avoid blocking the event loop during startup, and so the
    // object is fully constructed (loadItems is pure virtual).
    QTimer::singleShot(100, this, [this]() { loadItems(); });
}

MosaicWidgetBase::~MosaicWidgetBase()
{
    delete m_animTimer;
}

void MosaicWidgetBase::clearItems()
{
    invalidateScaledCache();
    m_albums.clear();
    m_albumTracksCache.clear();
    m_albumKeyToIndex.clear();
    m_itemState.clear();
    m_pendingPreload.clear();
    m_activeAnims.clear();
    m_recentSwappedAlbums.clear();
    m_recentSwappedQueue.clear();
    m_coverFadeProgress.clear();
    m_albumOrder.clear();
    m_coverPositions.clear();
    m_currentGridIndices.clear();
    m_letterIndex.clear();
    m_playingAlbumIndex = -1;
    update();
}

void MosaicWidgetBase::scheduleLibraryReload()
{
    if(m_libraryReloadTimer) {
        m_libraryReloadTimer->start();
    }
}

bool MosaicWidgetBase::compareTracksForPlayback(const Fooyin::Track& a, const Fooyin::Track& b)
{
    static const QCollator collator = [] {
        QCollator c;
        c.setNumericMode(true);
        c.setCaseSensitivity(Qt::CaseInsensitive);
        return c;
    }();

    // Track and disc numbers are strings in fooyin ("2", "10", "3/12", "A1").
    // Numeric collation keeps 2 before 10 while remaining safe for vinyl-style
    // alphanumeric sides.
    if(const int cmp = collator.compare(a.album(), b.album()); cmp != 0) {
        return cmp < 0;
    }
    if(const int cmp = collator.compare(a.discNumber(), b.discNumber()); cmp != 0) {
        return cmp < 0;
    }
    if(const int cmp = collator.compare(a.trackNumber(), b.trackNumber()); cmp != 0) {
        return cmp < 0;
    }
    return collator.compare(a.filepath(), b.filepath()) < 0;
}

void MosaicWidgetBase::requestRepaint()
{
    if(m_repaintTimer && !m_repaintTimer->isActive()) {
        m_repaintTimer->start();
    }
}

bool MosaicWidgetBase::isNoCoverPixmap(const QPixmap& pix) const
{
    if(pix.isNull()) {
        return true;
    }
    if(pix.cacheKey() == m_placeholderCacheKey) {
        return true;
    }
    // The Artist placeholder is a different image than the Front one —
    // compare against the mode-specific placeholder too, otherwise it
    // would be cached and painted as if it were a real cover.
    return m_coverProvider
        && pix.cacheKey() == m_coverProvider->placeholderCover(coverType()).cacheKey();
}

QString MosaicWidgetBase::itemKey(const AlbumInfo& info) const
{
    return itemKeyForParts(info.album, info.albumArtist);
}

QString MosaicWidgetBase::itemKeyForTrack(const Fooyin::Track& track) const
{
    return itemKeyForParts(track.album(), track.effectiveAlbumArtist(true));
}

void MosaicWidgetBase::rebuildItemIndex()
{
    // Rebuild itemKey->index map AFTER the item list is finalised.
    m_albumKeyToIndex.clear();
    m_albumKeyToIndex.reserve(m_albums.size());
    for(int i = 0; i < m_albums.size(); ++i) {
        m_albumKeyToIndex.insert(itemKey(m_albums[i]), i);
    }
    // Re-resolve the playing item index against the rebuilt map
    m_playingAlbumIndex = m_albumKeyToIndex.value(
        itemKeyForParts(m_currentPlayingAlbum, m_currentPlayingArtist), -1);
}

void MosaicWidgetBase::updateMosaic()
{
    m_coverPositions.clear();
    m_currentGridIndices.clear();

    if(m_albums.isEmpty() || m_albumOrder.isEmpty()) {
        return;
    }

    const int cols = m_columnCount;
    const int cellWidth = width() / cols;
    if(cellWidth <= 0) {
        return; // Widget not yet sized
    }
    const int cellHeight = cellWidth;
    if(cellHeight <= 0) {
        return;
    }
    const int visibleRows = (height() + cellHeight - 1) / cellHeight;

    // Compute grid indices deterministically from scroll offset + pre-shuffled order.
    // This way scrolling shifts the visible window by one row and covers already
    // loaded stay loaded — only the newly visible row needs fresh cover loading.
    for(int row = 0; row < visibleRows; ++row) {
        for(int col = 0; col < cols; ++col) {
            const int x = col * cellWidth;
            const int y = row * cellHeight;
            m_coverPositions.append(QRect(x, y, cellWidth, cellHeight));

            const int globalIndex = (row + m_scrollOffset) * cols + col;
            const int orderIndex = ((globalIndex % m_albumOrder.size()) + m_albumOrder.size()) % m_albumOrder.size();
            m_currentGridIndices.append(m_albumOrder[orderIndex]);
        }
    }
}

void MosaicWidgetBase::randomizeGrid()
{
    if(m_albums.isEmpty()) {
        return;
    }

    // Build a permutation of item indices based on sort mode.
    // This stays fixed until items change — scrolling uses updateMosaic()
    // to slide a window through this permutation.
    m_albumOrder.resize(m_albums.size());
    std::iota(m_albumOrder.begin(), m_albumOrder.end(), 0);

    switch(m_sortMode) {
        case SortMode::Random:
            std::shuffle(m_albumOrder.begin(), m_albumOrder.end(), *QRandomGenerator::global());
            break;
        case SortMode::Year:
        case SortMode::YearDesc: {
            // Use Fooyin's TrackSorter with scripting for idiomatic sorting
            if(m_trackSorter) {
                const QString sortScript = QStringLiteral("%year%");
                const auto order = (m_sortMode == SortMode::Year) ? Qt::AscendingOrder : Qt::DescendingOrder;
                m_albumOrder = m_trackSorter->calcSortTracks(
                    sortScript, m_albumOrder,
                    [this](int albumIndex) { return m_albums[albumIndex].track; }, order);
            }
            break;
        }
        case SortMode::Rating: {
            if(m_trackSorter) {
                m_albumOrder = m_trackSorter->calcSortTracks(
                    QStringLiteral("%rating%"), m_albumOrder,
                    [this](int albumIndex) { return m_albums[albumIndex].track; },
                    Qt::DescendingOrder);
            }
            break;
        }
        case SortMode::PlayCount: {
            if(m_trackSorter) {
                m_albumOrder = m_trackSorter->calcSortTracks(
                    QStringLiteral("%playcount%"), m_albumOrder,
                    [this](int albumIndex) { return m_albums[albumIndex].track; },
                    Qt::DescendingOrder);
            }
            break;
        }
        case SortMode::Recent: {
            if(m_trackSorter) {
                m_albumOrder = m_trackSorter->calcSortTracks(
                    QStringLiteral("%lastplayed%"), m_albumOrder,
                    [this](int albumIndex) { return m_albums[albumIndex].track; },
                    Qt::DescendingOrder);
            }
            break;
        }
        case SortMode::Alphabetical: {
            // info.album holds the display title (album name / artist name) in
            // both modes — a direct string compare is mode-agnostic.
            std::sort(m_albumOrder.begin(), m_albumOrder.end(), [this](int a, int b) {
                return m_albums[a].album.compare(m_albums[b].album, Qt::CaseInsensitive) < 0;
            });
            break;
        }
    }

    m_letterIndex.clear(); // order changed — rebuild lazily on next bar paint
    updateMosaic();
}

void MosaicWidgetBase::wheelEvent(QWheelEvent* event)
{
    const int delta = event->angleDelta().y();

    // Ctrl+wheel: zoom (change column count)
    if(event->modifiers() & Qt::ControlModifier) {
        if(delta > 0 && m_columnCount > 1) {
            m_columnCount--;
        }
        else if(delta < 0 && m_columnCount < 30) {
            m_columnCount++;
        }
        // Persist the new column count
        if(m_coreContext && m_coreContext->settingsManager) {
            m_coreContext->settingsManager->set(settingsKey(QStringLiteral("ColumnCount")), m_columnCount);
        }
        // Cancel any active animations — their cell indices are stale after zoom
        m_activeAnims.clear();
        m_recentSwappedAlbums.clear();
        m_recentSwappedQueue.clear();
        invalidateScaledCache();
        updateMosaic();
        update();
        updateVisibleThumbnailKeys();
        event->accept();
        return;
    }

    const int scrollAmount = delta > 0 ? -1 : 1;

    m_scrollOffset += scrollAmount;

    // Cancel active animations — their orderIndex/cellIndex were computed with
    // the old scrollOffset and no longer match the visible grid.
    m_activeAnims.clear();

    updateMosaic();
    update();

    // Pin newly visible covers in CoverProvider's cache
    updateVisibleThumbnailKeys();

    event->accept();
}

void MosaicWidgetBase::mouseMoveEvent(QMouseEvent* event)
{
    if(m_coverPositions.isEmpty() || m_currentGridIndices.isEmpty()) {
        return;
    }

    // Over the A-Z bar: no cell hover, no tooltip
    if(letterBarEnabled() && letterBarRect().contains(event->pos())) {
        if(m_hoveredCellIndex != -1) {
            m_hoveredCellIndex = -1;
            update();
        }
        if(m_toolTip) {
            m_toolTipTimer->start();
        }
        return;
    }

    int oldHoveredIndex = m_hoveredCellIndex;
    m_hoveredCellIndex = -1;

    for(int i = 0; i < m_coverPositions.size(); ++i) {
        const QRect& cell = m_coverPositions[i];
        if(cell.contains(event->pos())) {
            m_hoveredCellIndex = i;

            if(i < m_currentGridIndices.size()) {
                int albumIndex = m_currentGridIndices[i];
                if(albumIndex < m_albums.size()) {
                    const AlbumInfo& album = m_albums[albumIndex];
                    // Use Fooyin's styled ToolTip: title = item name, subtext = artist
                    if(m_toolTip) {
                        m_toolTipTimer->stop(); // Cancel any pending hide
                        m_toolTip->setContent(album.album, album.albumArtist);
                        // AlignLeft positions the tooltip above the cursor (y - height)
                        m_toolTip->setPosition(event->globalPosition().toPoint(), Qt::AlignLeft);
                        m_toolTip->show();
                    }
                }
            }
            break;
        }
    }

    if(oldHoveredIndex != m_hoveredCellIndex) {
        update();
    }

    if(m_hoveredCellIndex == -1 && m_toolTip) {
        m_toolTipTimer->start(); // Delay hiding the tooltip
    }
}

void MosaicWidgetBase::leaveEvent(QEvent* event)
{
    Q_UNUSED(event)
    m_hoveredCellIndex = -1;
    if(m_toolTip) {
        m_toolTipTimer->start(); // Delay hiding the tooltip
    }
    update();
}

void MosaicWidgetBase::keyPressEvent(QKeyEvent* event)
{
    // Type-to-jump: a letter/digit scrolls to its first item (A-Z bar twin)
    if(letterBarEnabled() && event->modifiers() == Qt::NoModifier && !event->text().isEmpty()) {
        const QChar letter = letterForName(event->text());
        if(m_letterIndex.contains(letter)) {
            jumpToLetter(letter);
            event->accept();
            return;
        }
    }
    FyWidget::keyPressEvent(event);
}

void MosaicWidgetBase::mousePressEvent(QMouseEvent* event)
{
    // A-Z bar hit-test — clicking a letter jumps the grid to it
    if(letterBarEnabled() && event->button() == Qt::LeftButton) {
        const QRect bar = letterBarRect();
        if(bar.contains(event->pos())) {
            constexpr int letterCount = 27; // A-Z + '#' bucket
            const int i = std::clamp((event->pos().y() - bar.y()) * letterCount / std::max(1, bar.height()),
                                     0, letterCount - 1);
            jumpToLetter(i == 26 ? QLatin1Char('#') : QChar('A' + i));
            event->accept();
            return;
        }
    }
}

void MosaicWidgetBase::mouseDoubleClickEvent(QMouseEvent* event)
{
    if(event->button() == Qt::LeftButton) {
        for(int i = 0; i < m_coverPositions.size(); ++i) {
            if(m_coverPositions[i].contains(event->pos())) {
                if(i < m_currentGridIndices.size()) {
                    int albumIndex = m_currentGridIndices[i];
                    if(albumIndex < m_albums.size()) {
                        playItem(m_albums[albumIndex]);
                    }
                }
                break;
            }
        }
    }
}

void MosaicWidgetBase::contextMenuEvent(QContextMenuEvent* event)
{
    int rightClickedCellIndex = -1;
    for(int i = 0; i < m_coverPositions.size(); ++i) {
        if(m_coverPositions[i].contains(event->pos())) {
            rightClickedCellIndex = i;
            break;
        }
    }

    QMenu menu(this);

    if(rightClickedCellIndex != -1 && rightClickedCellIndex < m_currentGridIndices.size()) {
        int albumIndex = m_currentGridIndices[rightClickedCellIndex];
        if(albumIndex < m_albums.size()) {
            const AlbumInfo& album = m_albums[albumIndex];
            Fooyin::TrackList itemTracks = tracksForItem(album);

            // Explicit "Play" action — label depends on widget type
            QAction* playAction = menu.addAction(playActionLabel());
            connect(playAction, &QAction::triggered, this, [this, album]() {
                playItem(album);
            });

            // "Play Next" — inserts item at the front of the queue
            // Playback continues in the active playlist (e.g. Default shuffle) after the queue is empty
            QAction* playNextAction = menu.addAction(tr("Play Next"));
            connect(playNextAction, &QAction::triggered, this, [this, itemTracks]() {
                if(m_coreContext && m_coreContext->playerController) {
                    m_coreContext->playerController->queueTracksNext(itemTracks);
                }
            });

            // "Replace Queue" — clears the queue, then queues the item without
            // forcing playback (same semantics as Fooyin's Send to Queue action)
            QAction* replaceQueueAction = menu.addAction(tr("Replace Queue"));
            connect(replaceQueueAction, &QAction::triggered, this, [this, itemTracks]() {
                if(m_coreContext && m_coreContext->playerController) {
                    m_coreContext->playerController->clearQueue();
                    m_coreContext->playerController->queueTracksNext(itemTracks);
                }
            });

            // Use Fooyin's standard track context menu (Queue, Add to Playlist, Properties, etc.)
            if(m_guiContext && m_guiContext->trackSelection && !itemTracks.empty()) {
                // Register the selection with our WidgetContext so Fooyin's actions work
                Fooyin::TrackSelection selection;
                selection.tracks = itemTracks;
                m_guiContext->trackSelection->changeSelectedTracks(m_widgetContext, selection);

                // Add Fooyin actions at top level (Queue, Add to Playlist, Properties, etc.)
                m_guiContext->trackSelection->addTrackContextMenu(&menu, m_widgetContext);
                m_guiContext->trackSelection->addTrackPlaylistContextMenu(&menu);
                m_guiContext->trackSelection->addTrackQueueContextMenu(&menu);
            }

            // Our custom actions in submenus, clearly separated from Fooyin's
            menu.addSeparator();
            QMenu* itemMenu = menu.addMenu(itemMenuLabel());
            QAction* showInLibAction = itemMenu->addAction(tr("Show in Library"));
            connect(showInLibAction, &QAction::triggered, this, [this, album]() {
                showInLibrary(album);
            });
            if(m_guiContext && m_guiContext->trackSelection && !itemTracks.empty()) {
                QAction* searchCoverAction = itemMenu->addAction(tr("Search for Cover..."));
                connect(searchCoverAction, &QAction::triggered, this, [this, itemTracks]() {
                    emit m_guiContext->trackSelection->requestArtworkSearch(itemTracks, false);
                });
            }
            // Mode-specific extra actions (e.g. "Download Artist Cover...")
            addItemContextActions(itemMenu, album);

            QMenu* viewMenu = menu.addMenu(tr("View"));
            addQuickSettings(viewMenu);

            menu.addSeparator();
            QAction* settingsAction = menu.addAction(tr("More Settings..."));
            connect(settingsAction, &QAction::triggered, this, [this]() {
                showSettingsDialog();
            });

            menu.exec(event->globalPos());
            return;
        }
    }

    // Background right-click: view settings only
    QMenu* viewMenu = menu.addMenu(tr("View"));
    addQuickSettings(viewMenu);
    menu.addSeparator();
    QAction* settingsAction = menu.addAction(tr("More Settings..."));
    connect(settingsAction, &QAction::triggered, this, [this]() {
        showSettingsDialog();
    });
    menu.exec(event->globalPos());
}

void MosaicWidgetBase::showInLibrary(const AlbumInfo& info)
{
    // Feature: Show in library — select the item's tracks in the library view
    if(!m_guiContext || !m_guiContext->trackSelection) {
        return;
    }

    Fooyin::TrackList itemTracks = tracksForItem(info);
    if(itemTracks.empty()) {
        return;
    }

    // Change the track selection so other widgets (library, playlist) can react
    Fooyin::TrackSelection selection;
    selection.tracks = itemTracks;
    m_guiContext->trackSelection->changeSelectedTracks(m_widgetContext, selection);
}

void MosaicWidgetBase::showSettingsDialog()
{
    // Fooyin pattern: singleton non-modal config dialog per widget instance
    openConfigDialog();
}

void MosaicWidgetBase::addQuickSettings(QMenu* menu)
{
    if(!m_coreContext || !m_coreContext->settingsManager) {
        return;
    }

    auto* settings = m_coreContext->settingsManager;

    // Animation toggle
    QAction* animToggle = menu->addAction(tr("Animation"));
    animToggle->setCheckable(true);
    animToggle->setChecked(m_enableAnim);
    connect(animToggle, &QAction::triggered, this, [this, settings](bool checked) {
        m_enableAnim = checked;
        settings->set(settingsKey(QStringLiteral("EnableAnim")), checked);
        if(checked) {
            m_animTimer->start(animIntervalMs());
        } else {
            m_animTimer->stop();
            m_activeAnims.clear();
            update();
        }
    });

    // Animation type submenu
    QMenu* animTypeMenu = menu->addMenu(tr("Animation Type"));
    auto addAnimTypeAction = [this, settings, animTypeMenu](const QString& label, AnimType type) {
        QAction* action = animTypeMenu->addAction(label);
        action->setCheckable(true);
        action->setChecked(m_animType == type);
        connect(action, &QAction::triggered, this, [this, settings, type]() {
            m_animType = type;
            settings->set(settingsKey(QStringLiteral("AnimType")), animTypeKey(type));
        });
    };
    addAnimTypeAction(tr("3D Flip"), AnimType::Flip3D);
    addAnimTypeAction(tr("Crossfade"), AnimType::Crossfade);
    addAnimTypeAction(tr("Slide"), AnimType::Slide);
    addAnimTypeAction(tr("Zoom"), AnimType::Zoom);
    addAnimTypeAction(tr("Page Curl"), AnimType::PageCurl);
    addAnimTypeAction(tr("Random"), AnimType::Random);

    // Animation speed submenu
    QMenu* speedMenu = menu->addMenu(tr("Animation Speed"));
    auto addSpeedAction = [this, settings, speedMenu](const QString& label, AnimSpeed speed) {
        QAction* action = speedMenu->addAction(label);
        action->setCheckable(true);
        action->setChecked(m_animSpeed == speed);
        connect(action, &QAction::triggered, this, [this, settings, speed]() {
            m_animSpeed = speed;
            settings->set(settingsKey(QStringLiteral("AnimSpeed")), animSpeedKey(speed));
            // Restart timer with new interval (speed + scope)
            if(m_animTimer->isActive()) {
                m_animTimer->start(animIntervalMs());
            }
        });
    };
    addSpeedAction(tr("Fast"), AnimSpeed::Fast);
    addSpeedAction(tr("Medium"), AnimSpeed::Medium);
    addSpeedAction(tr("Slow"), AnimSpeed::Slow);

    // Animation scope submenu
    QMenu* scopeMenu = menu->addMenu(tr("Animation Scope"));
    auto addScopeAction = [this, settings, scopeMenu](const QString& label, AnimScope scope) {
        QAction* action = scopeMenu->addAction(label);
        action->setCheckable(true);
        action->setChecked(m_animScope == scope);
        connect(action, &QAction::triggered, this, [this, settings, scope]() {
            m_animScope = scope;
            settings->set(settingsKey(QStringLiteral("AnimScope")), animScopeKey(scope));
            // Restart timer with new interval (speed + scope)
            if(m_animTimer->isActive()) {
                m_animTimer->start(animIntervalMs());
            }
        });
    };
    addScopeAction(tr("Single"), AnimScope::Single);
    addScopeAction(tr("Multiple"), AnimScope::Multiple);
    addScopeAction(tr("Wave"), AnimScope::Wave);

    // Sort mode submenu — only show modes relevant to this widget type
    QMenu* sortMenu = menu->addMenu(tr("Sort By"));
    static const QHash<SortMode, QString> sortLabels = {
        {SortMode::Random,       tr("Random")},
        {SortMode::Alphabetical, tr("Alphabetical")},
        {SortMode::YearDesc,     tr("Year (newest first)")},
        {SortMode::Year,         tr("Year (oldest first)")},
        {SortMode::Rating,       tr("Rating (highest first)")},
        {SortMode::PlayCount,    tr("Play Count")},
        {SortMode::Recent,       tr("Recently Played")},
    };
    auto addSortAction = [this, settings, sortMenu](const QString& label, SortMode mode) {
        QAction* action = sortMenu->addAction(label);
        action->setCheckable(true);
        action->setChecked(m_sortMode == mode);
        connect(action, &QAction::triggered, this, [this, settings, mode]() {
            m_sortMode = mode;
            settings->set(settingsKey(QStringLiteral("SortMode")), sortModeKey(mode));
            randomizeGrid();
            invalidateScaledCache();
            update();
        });
    };
    for(SortMode mode : availableSortModes()) {
        addSortAction(sortLabels.value(mode, sortModeKey(mode)), mode);
    }
}

void MosaicWidgetBase::loadSettings()
{
    if(m_coreContext && m_coreContext->settingsManager) {
        auto* settings = m_coreContext->settingsManager;
        m_enableAnim = settings->value(settingsKey(QStringLiteral("EnableAnim"))).toBool();
        m_columnCount = std::clamp(settings->value(settingsKey(QStringLiteral("ColumnCount"))).toInt(), 1, 30);
        m_genreFilter = settings->value(settingsKey(QStringLiteral("GenreFilter"))).toString();
        m_artistFilter = settings->value(settingsKey(QStringLiteral("ArtistFilter"))).toString();
        m_animType = animTypeFromKey(settings->value(settingsKey(QStringLiteral("AnimType"))).toString());
        m_animSpeed = animSpeedFromKey(settings->value(settingsKey(QStringLiteral("AnimSpeed"))).toString());
        m_animScope = animScopeFromKey(settings->value(settingsKey(QStringLiteral("AnimScope"))).toString());
        const QString sortKey = settings->value(settingsKey(QStringLiteral("SortMode"))).toString();
        m_sortMode = sortKey.isEmpty() ? defaultSortMode() : sortModeFromKey(sortKey);
        m_bgColor = QColor(settings->value(settingsKey(QStringLiteral("BgColor"))).toString());
        if(!m_bgColor.isValid()) m_bgColor = Qt::black;

        // Mode-specific extras (e.g. auto-download for the artist widget)
        loadModeSettings(settings);

        // Sync inline sort combo
        rebuildSortCombo();

        if(m_enableAnim) {
            m_animTimer->start(animIntervalMs());
        } else {
            m_animTimer->stop();
        }

        // loadItems() will call randomizeGrid() and updateMosaic()
        loadItems();
        update();
    }
}

void MosaicWidgetBase::onSortChanged()
{
    if(!m_sortCombo || !m_coreContext || !m_coreContext->settingsManager) {
        return;
    }

    const QString sortStr = m_sortCombo->currentData().toString();
    m_coreContext->settingsManager->set(settingsKey(QStringLiteral("SortMode")), sortStr);

    // Update sort mode and re-sort
    m_sortMode = sortModeFromKey(sortStr);

    randomizeGrid();
    update();
}

void MosaicWidgetBase::playItem(const AlbumInfo& info)
{
    Fooyin::TrackList itemTracks = tracksForItem(info);

    if(itemTracks.empty()) {
        return;
    }

    // Bug 1: Use PlaylistHandler to create/replace a playlist and start playback properly
    if(m_coreContext && m_coreContext->playlistHandler && m_coreContext->playerController) {
        Fooyin::Playlist* playlist = m_coreContext->playlistHandler->createPlaylist(playlistNameFor(info), itemTracks);
        if(playlist) {
            m_coreContext->playlistHandler->changeActivePlaylist(playlist);
            m_coreContext->playerController->startPlayback(playlist);
        }
    }
}

void MosaicWidgetBase::searchEvent(const Fooyin::SearchRequest& request)
{
    // Feature: Search integration — debounce so each keystroke doesn't rescan
    // the entire library; reload once the user pauses typing.
    m_searchQuery = request.text;
    if(!m_searchTimer) {
        m_searchTimer = new QTimer(this);
        m_searchTimer->setSingleShot(true);
        m_searchTimer->setInterval(300);
        connect(m_searchTimer, &QTimer::timeout, this, [this]() {
            loadItems();
            update();
        });
    }
    m_searchTimer->start();
}

void MosaicWidgetBase::saveLayoutData(QJsonObject& layout)
{
    // Per-instance config — each widget instance keeps its own settings in the
    // layout (Fooyin's per-instance config model, like CoverWidget::ConfigData).
    // Global SettingsManager values remain the defaults for new instances.
    layout[QStringLiteral("scrollOffset")] = m_scrollOffset;
    layout[QStringLiteral("columnCount")] = m_columnCount;
    layout[QStringLiteral("enableAnim")] = m_enableAnim;
    layout[QStringLiteral("animType")] = animTypeKey(m_animType);
    layout[QStringLiteral("animSpeed")] = animSpeedKey(m_animSpeed);
    layout[QStringLiteral("animScope")] = animScopeKey(m_animScope);
    layout[QStringLiteral("sortMode")] = sortModeKey(m_sortMode);
    layout[QStringLiteral("bgColor")] = m_bgColor.name();
    layout[QStringLiteral("genreFilter")] = m_genreFilter;
    layout[QStringLiteral("artistFilter")] = m_artistFilter;
}

void MosaicWidgetBase::loadLayoutData(const QJsonObject& layout)
{
    // Restore per-instance config — overrides the global defaults loaded in the
    // constructor so two instances can run different settings.
    const QString oldGenreFilter = m_genreFilter;
    const QString oldArtistFilter = m_artistFilter;
    const SortMode oldSortMode = m_sortMode;

    if(layout.contains(QStringLiteral("scrollOffset"))) {
        m_scrollOffset = layout.value(QStringLiteral("scrollOffset")).toInt();
    }
    if(layout.contains(QStringLiteral("columnCount"))) {
        m_columnCount = std::clamp(layout.value(QStringLiteral("columnCount")).toInt(), 1, 30);
    }
    if(layout.contains(QStringLiteral("enableAnim"))) {
        m_enableAnim = layout.value(QStringLiteral("enableAnim")).toBool();
    }
    if(layout.contains(QStringLiteral("animType"))) {
        m_animType = animTypeFromKey(layout.value(QStringLiteral("animType")).toString());
    }
    if(layout.contains(QStringLiteral("animSpeed"))) {
        m_animSpeed = animSpeedFromKey(layout.value(QStringLiteral("animSpeed")).toString());
    }
    if(layout.contains(QStringLiteral("animScope"))) {
        m_animScope = animScopeFromKey(layout.value(QStringLiteral("animScope")).toString());
    }
    if(layout.contains(QStringLiteral("sortMode"))) {
        m_sortMode = sortModeFromKey(layout.value(QStringLiteral("sortMode")).toString());
    }
    if(layout.contains(QStringLiteral("bgColor"))) {
        const QColor c(layout.value(QStringLiteral("bgColor")).toString());
        if(c.isValid()) m_bgColor = c;
    }
    if(layout.contains(QStringLiteral("genreFilter"))) {
        m_genreFilter = layout.value(QStringLiteral("genreFilter")).toString();
    }
    if(layout.contains(QStringLiteral("artistFilter"))) {
        m_artistFilter = layout.value(QStringLiteral("artistFilter")).toString();
    }

    // Applying persisted values to member variables is not enough: filters
    // change the item set, the sort changes m_albumOrder, and the inline combo
    // must reflect the restored mode. This is what makes a saved layout reopen
    // with the same effective view, not merely the same serialized fields.
    if(m_genreFilter != oldGenreFilter || m_artistFilter != oldArtistFilter) {
        loadItems();
    }
    if(m_sortMode != oldSortMode) {
        randomizeGrid();
    }
    rebuildSortCombo();
    updateMosaic();
    update();
}

void MosaicWidgetBase::finalise()
{
    // Called after layout data is restored — restart the animation timer with
    // the restored per-instance config (the constructor may have used defaults).
    if(m_enableAnim) {
        m_animTimer->start(animIntervalMs());
    } else {
        m_animTimer->stop();
    }
}

void MosaicWidgetBase::openConfigDialog()
{
    if(!m_coreContext || !m_coreContext->settingsManager) {
        return;
    }
    const bool artistMode = (coverType() == Fooyin::Track::Cover::Artist);
    auto* dialog = new MosaicSettingsDialog(m_coreContext->settingsManager, m_coreContext->library,
                                            settingsPrefix(), artistMode, this);
    connect(dialog, &QDialog::accepted, this, &MosaicWidgetBase::loadSettings);
    // Fooyin keeps the dialog singleton per widget instance
    showConfigDialog(dialog);
}

void MosaicWidgetBase::layoutEditingMenu(QMenu* menu)
{
    // Expose a "Configure…" action in Fooyin's layout-editing context menu
    addConfigureAction(menu);
}

void MosaicWidgetBase::rebuildSortCombo()
{
    if(!m_sortCombo) {
        return;
    }
    QSignalBlocker blocker(m_sortCombo);
    m_sortCombo->clear();

    // Short labels for the inline combo; full labels appear in the context menu.
    static const QHash<SortMode, QString> shortLabels = {
        {SortMode::Random,       tr("Random")},
        {SortMode::Alphabetical, tr("A-Z")},
        {SortMode::YearDesc,     tr("Year \xe2\x86\x93")},
        {SortMode::Year,         tr("Year \xe2\x86\x91")},
        {SortMode::Rating,       tr("Rating")},
        {SortMode::PlayCount,    tr("Plays")},
        {SortMode::Recent,       tr("Recent")},
    };

    for(SortMode mode : availableSortModes()) {
        m_sortCombo->addItem(shortLabels.value(mode, sortModeKey(mode)), sortModeKey(mode));
    }

    // Restore current selection if still valid for this widget, else default.
    const QString currentKey = sortModeKey(m_sortMode);
    int idx = m_sortCombo->findData(currentKey);
    if(idx < 0) {
        // Current sort not available for this widget type — fall back to its default.
        m_sortMode = defaultSortMode();
        if(m_coreContext && m_coreContext->settingsManager) {
            m_coreContext->settingsManager->set(settingsKey(QStringLiteral("SortMode")), sortModeKey(m_sortMode));
        }
        idx = m_sortCombo->findData(sortModeKey(m_sortMode));
    }
    m_sortCombo->setCurrentIndex(idx);
}
