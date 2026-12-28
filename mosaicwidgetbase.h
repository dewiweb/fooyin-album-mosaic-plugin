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

#pragma once

#include <gui/fywidget.h>

#include <QPixmap>
#include <QVector>
#include <QHash>
#include <QSet>
#include <QRect>
#include <QElapsedTimer>
#include <QComboBox>
#include <core/plugins/coreplugincontext.h>
#include <gui/plugins/guiplugin.h>
#include <gui/coverartworktypes.h>
#include <core/track.h>
#include <memory>

struct AlbumInfo {
    QString album;       // Display title — album name (album mode) or artist name (artist mode)
    QString albumArtist;
    QString filePath;
    Fooyin::Track track; // Representative track for CoverProvider
};

class QMenu;
class QPainter;

namespace Fooyin {
class GuiPluginContext;
class CorePluginContext;
class CoverProvider;
class PlaylistHandler;
class PlayerController;
class TrackSorter;
class ToolTip;
class WidgetContext;
class SettingsManager;
}

// Shared infrastructure for the cover-mosaic widgets: infinite-scroll grid,
// cover-swap animations, scaled pixmap cache, hover tooltip, context menu,
// search integration and settings persistence.
//
// Mode-specific behaviour is provided through the pure virtual hooks below:
// AlbumMosaicWidget groups tracks by album (square front covers), while
// ArtistMosaicWidget groups by artist (avatar tiles + cover downloader).
class MosaicWidgetBase : public Fooyin::FyWidget
{
    Q_OBJECT

public:
    explicit MosaicWidgetBase(Fooyin::GuiPluginContext* guiContext, Fooyin::CorePluginContext* coreContext, Fooyin::CoverProvider* coverProvider, QWidget* parent = nullptr);
    ~MosaicWidgetBase() override;

protected:
    // Enums (declared first — methods and members below reference them)
    enum class AnimType { Flip3D, Crossfade, Slide, Zoom, PageCurl, Random };
    enum class AnimSpeed { Fast, Medium, Slow };
    enum class AnimScope { Single, Multiple, Wave };
    enum class SortMode { Random, Year, YearDesc, Rating, PlayCount, Recent, Alphabetical };

    // ---- Mode-specific hooks ------------------------------------------------

    // Populate m_albums / m_albumTracksCache from the library, then call
    // rebuildItemIndex() and either randomizeGrid() or updateMosaic().
    virtual void loadItems() = 0;

    // Cover type requested from CoverProvider (Front vs Artist).
    virtual Fooyin::Track::Cover coverType() const = 0;

    // Map key identifying one tile ("album|artist" vs "albumArtist").
    // itemKey()/itemKeyForTrack() below derive from this single hook.
    virtual QString itemKeyForParts(const QString& album, const QString& albumArtist) const = 0;

    // Fetch the unscaled cover pixmap for an item (provider + mode fallbacks).
    // Return a null pixmap when no cover is available yet.
    virtual QPixmap fetchCover(const AlbumInfo& info, const Fooyin::ThumbnailSize& coverSize) = 0;

    // True when a fetchCover result is null or one of the provider's
    // placeholders (the Artist placeholder has its own cacheKey).
    bool isNoCoverPixmap(const QPixmap& pix) const;

    // React to CoverProvider::coverAdded for a track belonging to an item.
    virtual void onCoverAdded(const Fooyin::Track& track, int itemIndex) = 0;

    // Tracks played/queued when the item is activated.
    virtual Fooyin::TrackList tracksForItem(const AlbumInfo& info) const = 0;
    virtual QString playlistNameFor(const AlbumInfo& info) const = 0;
    virtual QString playActionLabel() const = 0;  // "Play Album" / "Play Artist"
    virtual QString itemMenuLabel() const = 0;    // "Album" / "Artist"

    // Sort modes offered by this mode (Year/Rating are album-centric).
    virtual QList<SortMode> availableSortModes() const = 0;

    // Default sort when no setting was saved (artist browsing defaults to A-Z
    // so the letter bar is immediately usable).
    virtual SortMode defaultSortMode() const { return SortMode::Random; }

    // Corner radius (px) applied to covers, placeholders and highlight borders
    // — 0 = square tiles (album), rounded = avatar look (artist).
    virtual int tileRadius(const QSize& cellSize) const { Q_UNUSED(cellSize) return 0; }

    // Draw the no-cover placeholder for one cell.
    virtual void drawPlaceholder(QPainter& painter, const QRect& cell, const AlbumInfo& info) = 0;

    // Extra item-specific context-menu actions (e.g. "Download Artist Cover...").
    virtual void addItemContextActions(QMenu* /*menu*/, const AlbumInfo& /*info*/) {}

    // Settings namespace — "AlbumMosaic" vs "ArtistMosaic".
    virtual QString settingsPrefix() const = 0;

    // Read mode-specific settings inside loadSettings() (e.g. auto-download).
    virtual void loadModeSettings(Fooyin::SettingsManager* /*settings*/) {}

    // ---- Shared implementation ---------------------------------------------

    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void searchEvent(const Fooyin::SearchRequest& request) override;
    void saveLayoutData(QJsonObject& layout) override;
    void loadLayoutData(const QJsonObject& layout) override;
    void finalise() override;
    void openConfigDialog() override;
    void layoutEditingMenu(QMenu* menu) override;

    // Enum <-> settings key helpers (single source of truth for string mapping)
    static QString animTypeKey(AnimType t);
    static AnimType animTypeFromKey(const QString& s);
    static QString animSpeedKey(AnimSpeed s);
    static AnimSpeed animSpeedFromKey(const QString& s);
    static QString animScopeKey(AnimScope s);
    static AnimScope animScopeFromKey(const QString& s);
    static QString sortModeKey(SortMode m);
    static SortMode sortModeFromKey(const QString& s);
    int animIntervalMs() const;

    void updateMosaic();
    void clearItems();
    void scheduleLibraryReload();
    static bool compareTracksForPlayback(const Fooyin::Track& a, const Fooyin::Track& b);
    void triggerAnimation();
    void preloadCovers(int count);
    QList<int> buildSwapCandidates(int maxCount, const QSet<int>& visibleAlbumIndices);
    void skipAnimationBatch(const char* reason);
    void randomizeGrid();
    AnimType effectiveAnimType() const;
    void playItem(const AlbumInfo& info);
    void showInLibrary(const AlbumInfo& info);
    void showSettingsDialog();
    void addQuickSettings(QMenu* menu);
    void loadSettings();
    void rebuildSortCombo();
    void rebuildItemIndex();
    QString itemKey(const AlbumInfo& info) const;
    QString itemKeyForTrack(const Fooyin::Track& track) const;

    QString settingsKey(const QString& name) const;

    Fooyin::GuiPluginContext* m_guiContext;
    Fooyin::CorePluginContext* m_coreContext;
    Fooyin::CoverProvider* m_coverProvider;
    QTimer* m_animTimer;
    QVector<AlbumInfo> m_albums;
    QHash<QString, Fooyin::TrackList> m_albumTracksCache; // Cache: itemKey -> tracks
    QHash<QString, int> m_albumKeyToIndex; // itemKey -> index in m_albums (O(1) lookups)
    QVector<QRect> m_coverPositions;
    QVector<int> m_currentGridIndices;
    QVector<int> m_albumOrder; // Permutation of item indices (sort order)
    QSet<QString> m_itemState; // Identity/display/cover-relevant fingerprint of the loaded item set

    // Cover cache: maps item index -> scaled pixmap (avoids re-scaling every frame)
    // CoverProvider handles the expensive MP3 decode + thumbnail cache; we only cache the scaling step.
    static constexpr int MAX_CACHE_SIZE = 150; // Base, multiplied by visible count at runtime
    QHash<int, QPixmap> m_scaledCache; // itemIndex -> scaled-to-cell-size pixmap
    QSet<int> m_coverMissing; // items confirmed cover-less — skips per-frame re-probing
    QSet<int> m_coverStale; // coverAdded fired: revalidate at next paint, old pixmap kept meanwhile
    QHash<int, int> m_coverStaleRetries; // bounded re-probes before a stale cover is dropped
    QHash<int, int> m_coverFadeProgress; // Fade-in progress per item (0-100)
    QSize m_scaledCacheCellSize{0, 0}; // Cell size when scaled cache was built
    qint64 m_placeholderCacheKey{0}; // For detecting placeholder returns
    QSet<int> m_recentSwappedAlbums; // Avoid swapping back recent items (anti-flicker)
    QList<int> m_recentSwappedQueue; // FIFO order for bounded eviction of m_recentSwappedAlbums
    static constexpr int MAX_RECENT_SWAPPED = 64; // ~1 full wave batch stays protected
    void markAlbumSwapped(int albumIndex);
    QSet<int> m_pendingPreload; // Items with an async cover load in flight from the preload loop
    bool m_animRetryPending{false}; // A short retry singleShot is already scheduled after a skipped batch
    int m_consecutiveSkips{0}; // For throttling the skipped-batch diagnostic log
    static constexpr int FADE_STEPS = 8; // Fade-in over 8 frames (~160ms at 20fps)
    QTimer* m_fadeTimer{nullptr}; // Fade-in animation timer
    QTimer* m_repaintTimer{nullptr}; // Coalesced repaints for cover-arrival bursts
    void requestRepaint(); // batch cover-triggered repaints (~60ms coalescing)
    QTimer* m_toolTipTimer{nullptr}; // Delay before hiding tooltip
    QTimer* m_resizeTimer{nullptr}; // Debounce for resize-triggered cache invalidation
    QTimer* m_searchTimer{nullptr}; // Debounce for search-triggered metadata reload
    QTimer* m_libraryReloadTimer{nullptr}; // Debounce for library-change reloads
    void invalidateScaledCache();
    QPixmap getCoverForPaint(int itemIndex, const QSize& cellSize, const Fooyin::ThumbnailSize& coverSize);
    void updateVisibleThumbnailKeys();
    void advanceFade();

    // Multi-cell animation support
    struct ActiveAnim {
        int cellIndex{-1};
        int orderIndex{-1};
        int oldAlbumIndex{-1};
        int newAlbumIndex{-1};
        int swapWithOrderIndex{-1};
        bool newCoverReady{false};
        QElapsedTimer elapsed;
        int delayMs{0}; // Staggered start delay
        AnimType animType{AnimType::Flip3D}; // Resolved type (for Random mode)
    };
    QVector<ActiveAnim> m_activeAnims;

    int m_scrollOffset{0}; // Scroll offset for grid

    // Currently playing item highlight
    QString m_currentPlayingAlbum;
    QString m_currentPlayingArtist;
    int m_playingAlbumIndex{-1}; // Pre-resolved index into m_albums (-1 = not playing/unknown)

    // Search filter
    QString m_searchQuery;

    AnimType m_animType{AnimType::Flip3D};
    AnimSpeed m_animSpeed{AnimSpeed::Medium};
    AnimScope m_animScope{AnimScope::Single};
    SortMode m_sortMode{SortMode::Random};

    // Configurable options
    bool m_enableAnim{true};
    int m_columnCount{10};
    int m_hoveredCellIndex{-1}; // Currently hovered cell
    QString m_genreFilter; // Genre filter (empty = all genres)
    QString m_artistFilter; // Artist filter (empty = all artists)
    QColor m_bgColor{Qt::black}; // Grid background color

    // Inline sort bar
    QComboBox* m_sortCombo{nullptr};
    void onSortChanged();

    // A-Z jump bar (right-edge overlay + keyboard), active only under
    // Alphabetical sort — other sort orders have no meaningful letter index.
    bool letterBarEnabled() const;
    QRect letterBarRect() const;
    const QHash<QChar, int>& letterIndex(); // letter -> first m_albumOrder pos (lazy)
    void jumpToLetter(QChar letter);
    QHash<QChar, int> m_letterIndex;

    // Fooyin styled ToolTip for cover hover (top-level)
    Fooyin::ToolTip* m_toolTip{nullptr};

    // WidgetContext for TrackSelectionController integration
    Fooyin::WidgetContext* m_widgetContext{nullptr};

    // TrackSorter for idiomatic Fooyin sorting
    std::unique_ptr<Fooyin::TrackSorter> m_trackSorter;
};
