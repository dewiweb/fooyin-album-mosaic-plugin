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

#include "artistmosaicwidget.h"
#include "mosaiclogging.h"
#include "artistcoverdownloader.h"
#include "artistcoverpaths.h"

#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QRandomGenerator>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMenu>
#include <QDebug>
#include <optional>
#include <algorithm>
#include <core/library/musiclibrary.h>
#include <core/track.h>
#include <gui/coverprovider.h>
#include <gui/coverrepository.h>
#include <core/plugins/coreplugincontext.h>
#include <utils/settings/settingsmanager.h>

using ArtistCoverPaths::normArtistDirName;

ArtistMosaicWidget::ArtistMosaicWidget(Fooyin::GuiPluginContext* guiContext, Fooyin::CorePluginContext* coreContext, Fooyin::CoverProvider* coverProvider, ArtistCoverDownloader* artistCoverDownloader, QWidget* parent)
    : MosaicWidgetBase{guiContext, coreContext, coverProvider, parent}
    , m_artistCoverDownloader{artistCoverDownloader}
{
    // Connect to the shared artist cover downloader (plugin-level singleton)
    if(m_artistCoverDownloader) {
        connect(m_artistCoverDownloader, &ArtistCoverDownloader::coverDownloaded,
                this, &ArtistMosaicWidget::onArtistCoverDownloaded);
    }

    // Read global defaults now that the object is fully constructed
    // (settingsPrefix() resolves to "ArtistMosaic").
    loadSettings();
}

QString ArtistMosaicWidget::name() const
{
    return tr("Artist Mosaic");
}

QString ArtistMosaicWidget::layoutName() const
{
    return QStringLiteral("ArtistMosaic");
}

QString ArtistMosaicWidget::settingsPrefix() const
{
    return QStringLiteral("ArtistMosaic");
}

Fooyin::Track::Cover ArtistMosaicWidget::coverType() const
{
    return Fooyin::Track::Cover::Artist;
}

QString ArtistMosaicWidget::itemKeyForParts(const QString& album, const QString& albumArtist) const
{
    Q_UNUSED(album)
    // Normalized identity key — name variants ("The Beatles"/"Beatles, The")
    // share one tile. The raw first-seen name stays in info for display/API.
    return ArtistCoverPaths::normalizedArtistKey(albumArtist);
}

QList<MosaicWidgetBase::SortMode> ArtistMosaicWidget::availableSortModes() const
{
    // Year and Rating are album-centric — an artist has no release year or
    // rating. PlayCount and Recent still make sense (most-played / recently
    // played artist). Alphabetical is the natural order for artists.
    return {SortMode::Random, SortMode::Alphabetical, SortMode::PlayCount, SortMode::Recent};
}

void ArtistMosaicWidget::loadModeSettings(Fooyin::SettingsManager* settings)
{
    const QString key = settingsKey(QStringLiteral("AutoDownloadArtistCovers"));
    m_autoDownloadArtistCovers = settings->value(key).toBool();

    // Migration: the flag lived under AlbumMosaic/* before the widget split.
    // The new key is registered with default false, so value() cannot tell
    // "never saved" from "explicitly disabled" — use fileContains on the
    // settings file, and fileValue for the legacy (unregistered) key.
    if(!m_autoDownloadArtistCovers && !settings->fileContains(key)) {
        if(settings->fileValue(QStringLiteral("AlbumMosaic/AutoDownloadArtistCovers")).toBool()) {
            m_autoDownloadArtistCovers = true;
            settings->set(key, true); // registered key — persists on storeSettings
        }
    }
}

void ArtistMosaicWidget::loadItems()
{
    if(!m_coreContext || !m_coreContext->library) {
        return;
    }

    invalidateScaledCache();

    Fooyin::TrackList tracks = m_coreContext->library->tracks();

    if(tracks.empty()) {
        // tracksLoaded is emitted even for an empty library, so no polling is
        // needed here. Clear any previously displayed items when the library
        // genuinely becomes empty.
        clearItems();
        return;
    }

    m_albums.clear();
    m_albumTracksCache.clear();
    m_albumKeyToIndex.clear();
    m_pendingPreload.clear();
    m_activeAnims.clear();
    QSet<QString> uniqueArtists;
    QHash<QString, int> artistIndex; // normalized key -> m_albums index
    QHash<QString, QString> dirFirstArtist;
    m_sharedArtistDirs.clear();

    for(const Fooyin::Track& track : tracks) {
        const QString albumArtist = track.effectiveAlbumArtist(true);

        if(albumArtist.isEmpty()) {
            continue;
        }

        // Normalized grouping key: name variants map to one artist identity
        const QString artistKey = ArtistCoverPaths::normalizedArtistKey(albumArtist);

        // Track which directories hold tracks from multiple artists — an
        // artist.jpg there is ambiguous (fooyin's %path%/artist.* would serve
        // it for every artist in that dir, e.g. compilation folders). Done on
        // ALL tracks, not just the ones passing the display filters: a dir
        // stays shared on disk even if an artist is filtered out.
        const QString trackDir = QFileInfo(track.filepath()).absolutePath();
        auto it = dirFirstArtist.find(trackDir);
        if(it == dirFirstArtist.end()) {
            dirFirstArtist.insert(trackDir, artistKey);
        }
        else if(it.value() != artistKey) {
            m_sharedArtistDirs.insert(trackDir);
        }

        // Skip if genre filter is set and track doesn't match
        if(!m_genreFilter.isEmpty() && track.hasGenres()) {
            bool genreMatch = false;
            for(const QString& genre : track.genres()) {
                if(genre.contains(m_genreFilter, Qt::CaseInsensitive) || m_genreFilter.contains(genre, Qt::CaseInsensitive)) {
                    genreMatch = true;
                    break;
                }
            }
            if(!genreMatch) {
                continue;
            }
        } else if(!m_genreFilter.isEmpty() && !track.hasGenres()) {
            continue;
        }

        // Skip if artist filter is set and track doesn't match
        if(!m_artistFilter.isEmpty()) {
            if(!albumArtist.contains(m_artistFilter, Qt::CaseInsensitive)
               && !track.artist().contains(m_artistFilter, Qt::CaseInsensitive)) {
                continue;
            }
        }

        // Skip if search query is set and track doesn't match
        if(!m_searchQuery.isEmpty()) {
            if(!albumArtist.contains(m_searchQuery, Qt::CaseInsensitive)) {
                continue;
            }
        }

        if(!uniqueArtists.contains(artistKey)) {
            uniqueArtists.insert(artistKey);
            artistIndex.insert(artistKey, m_albums.size());

            AlbumInfo info;
            info.album = albumArtist; // Display name = raw first-seen name
            info.albumArtist = albumArtist;
            info.filePath = track.filepath();
            info.track = track; // Representative track for CoverProvider
            m_albums.append(info);
        }
        else {
            // Merged name variant — prefer the shortest raw name for display
            // ("Danakil" over "Danakil feat The Mighty Diamonds"); it is also
            // the best search term for the cover APIs.
            AlbumInfo& existing = m_albums[artistIndex.value(artistKey)];
            if(albumArtist.size() < existing.albumArtist.size()) {
                existing.album = albumArtist;
                existing.albumArtist = albumArtist;
            }
        }

        // Cache ALL tracks for this artist identity (for click-to-play)
        m_albumTracksCache[artistKey].push_back(track);
    }

    // Compare item content, not just count or identity: replacing one artist
    // tile with another or changing the representative file must still rebuild
    // deterministic sort orders and cover associations.
    QSet<QString> itemState;
    for(const AlbumInfo& info : m_albums) {
        itemState.insert(QStringList{
            itemKey(info), info.album, info.albumArtist, info.filePath,
            QString::number(info.track.year()),
        }.join(QChar(31)));
    }
    const bool setChanged = itemState != m_itemState;
    m_itemState = itemState;

    if(setChanged) {
        std::shuffle(m_albums.begin(), m_albums.end(), *QRandomGenerator::global());
        qCDebug(lcAlbumMosaic) << "[ArtistMosaic] Loaded" << m_albums.size() << "artists from Fooyin library";
        randomizeGrid();
    } else {
        updateMosaic();
    }

    rebuildItemIndex();

    // Enable artwork sync after the initial library scan settles — coverAdded
    // fires for every track during the scan (discovery, not an artwork change)
    // and queueing thousands of repository checks is what pushed fooyin's
    // windowDpr() worker race over the edge.
    if(!m_coverSyncEnabled && !m_coverSyncArmed) {
        m_coverSyncArmed = true;
        QTimer::singleShot(5000, this, [this]() { m_coverSyncEnabled = true; });
    }

    // Auto-download missing artist covers if enabled
    if(m_autoDownloadArtistCovers && setChanged && !m_downloadPending) {
        m_downloadPending = true;
        QTimer::singleShot(3000, this, [this]() {
            m_downloadPending = false;
            downloadMissingArtistCovers();
        });
    }
}

QPixmap ArtistMosaicWidget::fetchCover(const AlbumInfo& info, const Fooyin::ThumbnailSize& coverSize)
{
    const QString trackDir = QFileInfo(info.track.filepath()).absolutePath();
    // In a directory shared by multiple artists (compilations), fooyin's
    // %path%/artist.* lookup is ambiguous — the same artist.jpg would be
    // served for every artist with tracks there. Skip directory sources and
    // only trust embedded artist art (per-track, unambiguous).
    const bool sharedDir = m_sharedArtistDirs.contains(trackDir);

    // Our own files FIRST — a plain QPixmap::load on the GUI thread. Fooyin's
    // cover repository spawns QtConcurrent workers that call windowDpr(),
    // which traverses the top-level widget list unsafely (fooyin bug: segfault
    // when the widget tree mutates concurrently). Artists whose cover is
    // already on disk never reach the repository at all.
    const QString md5 = ArtistCoverPaths::md5Key(info.albumArtist);
    const QString parentDir = ArtistCoverPaths::parentPathFor(trackDir);
    const QDir artistDir{parentDir};

    // Search order: plugin cache > artist parent dir > track dir.
    // Track dir files count only when unambiguous — never in shared dirs.
    // Parent dir files count only when that parent is named after the artist;
    // otherwise e.g. /Music/Compilations/artist.jpg would leak to every artist
    // with tracks below it.
    QStringList candidates = {
        ArtistCoverPaths::cachePathFor(info.albumArtist),
        ArtistCoverPaths::cacheDir() + "/" + md5 + ".png",
    };
    QDir parentQDir{trackDir};
    parentQDir.cdUp();
    const QString artistKey = ArtistCoverPaths::normalizedArtistKey(info.albumArtist);
    if(!artistKey.isEmpty() && normArtistDirName(parentQDir.dirName()) == artistKey) {
        candidates << artistDir.absoluteFilePath("artist.jpg")
                   << artistDir.absoluteFilePath("artist.png");
    }
    if(!sharedDir) {
        candidates << QDir(trackDir).absoluteFilePath("artist.jpg")
                   << QDir(trackDir).absoluteFilePath("artist.png")
                   << QDir(trackDir).absoluteFilePath("artist.jpeg");
    }
    QPixmap cover;
    for(const QString& path : candidates) {
        if(QFile::exists(path) && cover.load(path)) {
            qCDebug(lcAlbumMosaic) << "[MosaicDBG] fetchCover" << info.albumArtist << "-> file" << path;
            return cover;
        }
    }

    // No file on disk — ask fooyin's repository (embedded art + its own
    // path conventions). This spawns workers but only for artists without
    // a file cover, and each track is only probed once per cache miss.
    if(sharedDir) {
        if(auto* repo = m_coverProvider->repository()) {
            cover = repo->trackCoverThumbnail(info.track, coverSize, Fooyin::Track::Cover::Artist,
                                              Fooyin::ArtworkSourcePreference::PreferEmbedded);
        }
    }
    else {
        cover = m_coverProvider->trackCoverThumbnail(info.track, coverSize, coverType());
    }
    if(isNoCoverPixmap(cover)) {
        qCDebug(lcAlbumMosaic) << "[MosaicDBG] fetchCover" << info.albumArtist
                 << "-> provider placeholder/miss (sharedDir:" << sharedDir << ")"
                 << (m_autoDownloadArtistCovers ? "enqueuing download" : "auto-download off");
        // Lollypop-style on-demand download: a visible tile with no cover
        // gets a priority queue slot (deduped + negative-cached inside).
        // Gated by the auto-download setting so an opt-out stays network-free.
        if(m_autoDownloadArtistCovers && m_artistCoverDownloader) {
            m_artistCoverDownloader->enqueueArtist(info.albumArtist, info.track);
        }
        return {};
    }

    qCDebug(lcAlbumMosaic) << "[MosaicDBG] fetchCover" << info.albumArtist << "-> provider cover"
             << cover.cacheKey();
    return cover;
}

void ArtistMosaicWidget::onCoverAdded(const Fooyin::Track& track, int itemIndex)
{
    // Queue the artist for an artwork add/remove sync. coverAdded fires once
    // per selected track and for every cover type — dedup per artist, then
    // process the queue strictly serially (one repository call at a time):
    // each trackHasCover/trackCoverThumbnailAsync spawns a QtConcurrent
    // worker that calls windowDpr(), which traverses the widget tree
    // unsafely — a burst of them makes the fooyin race much likelier.
    const QString artistKey = ArtistCoverPaths::normalizedArtistKey(track.effectiveAlbumArtist(true));
    Q_UNUSED(itemIndex)
    if(!m_coverSyncEnabled || artistKey.isEmpty() || m_coverSyncPending.contains(artistKey)) {
        return;
    }
    m_coverSyncPending.insert(artistKey);
    m_coverSyncQueue.append({artistKey, track});
    qCDebug(lcAlbumMosaic) << "[MosaicDBG] coverSync queued:" << artistKey
             << "(queue:" << m_coverSyncQueue.size() << ")";
    if(!m_coverSyncTimer) {
        m_coverSyncTimer = new QTimer(this);
        m_coverSyncTimer->setInterval(40);
        connect(m_coverSyncTimer, &QTimer::timeout, this, &ArtistMosaicWidget::processCoverSync);
    }
    if(!m_coverSyncTimer->isActive() && !m_coverSyncBusy) {
        m_coverSyncTimer->start();
    }
}

void ArtistMosaicWidget::processCoverSync()
{
    if(m_coverSyncBusy) {
        return;
    }
    if(m_coverSyncQueue.isEmpty()) {
        m_coverSyncTimer->stop();
        return;
    }

    const auto entry = m_coverSyncQueue.takeFirst();
    const QString artistKey = entry.first;
    const Fooyin::Track track = entry.second;
    m_coverSyncBusy = true;

    const QString cachePath = ArtistCoverPaths::cachePathFor(artistKey);
    m_coverProvider->trackHasCover(track, Fooyin::Track::Cover::Artist)
        .then(this, [this, artistKey, cachePath, track](bool hasCover) {
            m_coverSyncPending.remove(artistKey);
            m_coverSyncBusy = false;
            const int idx = m_albumKeyToIndex.value(artistKey, -1);
            if(idx < 0 || idx >= m_albums.size()) {
                return;
            }
            qCDebug(lcAlbumMosaic) << "[ArtistMosaic] coverSync" << artistKey << "hasCover:" << hasCover
                     << "cacheExists:" << QFile::exists(cachePath)
                     << "synced:" << m_syncedArtistKeys.contains(artistKey);
            if(!hasCover) {
                // Only drop files THIS sync wrote (fooyin-attached artwork that
                // was later removed). A false here also covers artists whose
                // cover lives solely in our plugin cache or was downloaded —
                // fooyin's trackHasCover can't see those, and deleting them
                // caused a download→coverAdded→delete→re-download flicker loop.
                if(!m_syncedArtistKeys.contains(artistKey)) {
                    qCDebug(lcAlbumMosaic) << "[ArtistMosaic] coverSync: no artist art in fooyin for"
                             << artistKey << "— keeping plugin-cached cover (not synced art)";
                    return;
                }
                m_syncedArtistKeys.remove(artistKey);
                QByteArray cached;
                if(QFile cf{cachePath}; cf.open(QIODevice::ReadOnly)) {
                    cached = cf.readAll();
                }
                if(!cached.isEmpty()) {
                    const QString trackDir = QFileInfo(m_albums[idx].track.filepath()).absolutePath();
                    const QString parentDir = ArtistCoverPaths::parentPathFor(trackDir);
                    for(const QString& dirPath : {trackDir, parentDir}) {
                        const QString artistJpg = QDir(dirPath).absoluteFilePath("artist.jpg");
                        if(QFile af{artistJpg}; af.open(QIODevice::ReadOnly) && af.readAll() == cached) {
                            af.close();
                            QFile::remove(artistJpg);
                            qCDebug(lcAlbumMosaic) << "[ArtistMosaic] coverSync: removed synced artist.jpg" << artistJpg;
                        }
                    }
                }
                QFile::remove(cachePath);
                qCDebug(lcAlbumMosaic) << "[ArtistMosaic] coverSync: removed synced cache" << cachePath;
                m_scaledCache.remove(idx);
                m_coverMissing.insert(idx);
                requestRepaint();
            }
            else {
                // Artwork attached via fooyin's dialog — pull it from the
                // changed track (which may live in a different dir than our
                // representative track) into our stable md5 cache. Pixel-
                // compare against the existing cache so we only write when
                // the user actually attached a different image.
                // In a shared (multi-artist) dir, an artist.jpg there is
                // ambiguous — only trust embedded art from such tracks.
                const QString changedDir = QFileInfo(track.filepath()).absolutePath();
                const auto* repo = m_coverProvider->repository();
                if(!repo) {
                    return;
                }
                const auto source = m_sharedArtistDirs.contains(changedDir)
                    ? std::optional{Fooyin::ArtworkSourcePreference::PreferEmbedded}
                    : std::optional<Fooyin::ArtworkSourcePreference>{};
                repo->trackCoverThumbnailAsync(track, QSize{512, 512},
                                               Fooyin::Track::Cover::Artist, source)
                    .then(this, [this, cachePath, artistKey](const QPixmap& pix) {
                        const int idx2 = m_albumKeyToIndex.value(artistKey, -1);
                        const auto artistPlaceholderKey
                            = m_coverProvider->placeholderCover(Fooyin::Track::Cover::Artist).cacheKey();
                        if(idx2 < 0 || pix.isNull() || pix.cacheKey() == m_placeholderCacheKey
                           || pix.cacheKey() == artistPlaceholderKey) {
                            return;
                        }
                        const QPixmap existing{cachePath};
                        if(!existing.isNull() && existing.toImage() == pix.toImage()) {
                            return;
                        }
                        QDir().mkpath(QFileInfo(cachePath).absolutePath());
                        if(pix.save(cachePath, "JPG", 90)) {
                            // Cover now exists — clear any negative-cache marker
                            QFile::remove(ArtistCoverPaths::failedPathFor(artistKey));
                            m_syncedArtistKeys.insert(artistKey); // sync-written → removable on later hasCover=false
                            m_scaledCache.remove(idx2);
                            m_coverMissing.remove(idx2);
                            qCDebug(lcAlbumMosaic) << "[ArtistMosaic] coverSync: saved attached artist art for" << artistKey;
                            requestRepaint();
                        }
                    });
            }
        });
}

Fooyin::TrackList ArtistMosaicWidget::tracksForItem(const AlbumInfo& info) const
{
    const QString artistKey = ArtistCoverPaths::normalizedArtistKey(info.albumArtist);
    if(m_albumTracksCache.contains(artistKey)) {
        Fooyin::TrackList tracks = m_albumTracksCache[artistKey];
        // Sort by album then track number so playback follows disc order
        std::sort(tracks.begin(), tracks.end(), &MosaicWidgetBase::compareTracksForPlayback);
        return tracks;
    }
    return {};
}

QString ArtistMosaicWidget::playlistNameFor(const AlbumInfo& info) const
{
    return info.albumArtist;
}

QString ArtistMosaicWidget::playActionLabel() const
{
    return tr("Play Artist");
}

QString ArtistMosaicWidget::itemMenuLabel() const
{
    return tr("Artist");
}

void ArtistMosaicWidget::addItemContextActions(QMenu* menu, const AlbumInfo& info)
{
    QAction* downloadCoverAction = menu->addAction(tr("Download Artist Cover..."));
    connect(downloadCoverAction, &QAction::triggered, this, [this, artist = info.albumArtist, track = info.track]() {
        if(m_artistCoverDownloader) {
            m_artistCoverDownloader->downloadSingleArtist(artist, track);
        }
    });
}

void ArtistMosaicWidget::drawPlaceholder(QPainter& painter, const QRect& cell, const AlbumInfo& info)
{
    // Colored circle with artist initial (distinct per artist)
    const QString name = info.albumArtist;
    const QString initial = name.isEmpty() ? QStringLiteral("?") : QString(name.at(0)).toUpper();

    // Generate a consistent color from the artist name hash
    const uint hash = qHash(name);
    const int hue = hash % 360;
    const QColor bgColor = QColor::fromHsl(hue, 140, 80); // medium saturation, dark
    const QColor fgColor = QColor::fromHsl(hue, 60, 200); // light text

    painter.save();
    // Rounded corners matching the cover tiles
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath clip;
    clip.addRoundedRect(cell, cell.width() / 8.0, cell.height() / 8.0);
    painter.setClipPath(clip);
    painter.fillRect(cell, bgColor);

    // Draw large initial letter
    painter.setPen(fgColor);
    QFont font = painter.font();
    font.setPixelSize(cell.height() / 2);
    font.setBold(true);
    painter.setFont(font);
    painter.drawText(cell, Qt::AlignCenter, initial);

    // Artist name at bottom
    font.setPixelSize(cell.height() / 10);
    font.setBold(false);
    painter.setFont(font);
    painter.setPen(QColor(255, 255, 255, 180));
    QString shortName = name;
    if(shortName.length() > 20) {
        shortName = shortName.left(17) + "...";
    }
    QRect textRect = cell;
    textRect.setTop(cell.top() + cell.height() * 3 / 4);
    painter.drawText(textRect, Qt::AlignCenter, shortName);
    painter.restore();
}

void ArtistMosaicWidget::downloadMissingArtistCovers()
{
    if(m_albums.isEmpty() || !m_artistCoverDownloader) {
        return;
    }

    // Build list of artists with their representative tracks
    QList<QPair<QString, Fooyin::Track>> artists;
    for(const AlbumInfo& info : m_albums) {
        if(info.track.isValid()) {
            artists.append({info.albumArtist, info.track});
        }
    }

    m_artistCoverDownloader->downloadMissing(artists);
}

void ArtistMosaicWidget::onArtistCoverDownloaded(const QString& artist)
{
    // Invalidate the scaled cache for this artist so the new cover loads.
    // The downloader signals the raw name; the index is keyed on the
    // normalized identity — normalize before lookup.
    const int artistIndex = m_albumKeyToIndex.value(
        ArtistCoverPaths::normalizedArtistKey(artist), -1);
    qCDebug(lcAlbumMosaic) << "[MosaicDBG] coverDownloaded:" << artist << "-> item" << artistIndex
             << "visible:" << m_currentGridIndices.contains(artistIndex);
    if(artistIndex >= 0) {
        m_scaledCache.remove(artistIndex);
        m_coverMissing.remove(artistIndex);
        // Also invalidate the CoverProvider cache for the representative track
        if(m_coverProvider && m_albums[artistIndex].track.isValid()) {
            m_coverProvider->removeFromCache(m_albums[artistIndex].track);
        }
        // Trigger a repaint to show the new cover — coalesced so a download
        // burst repaints once per ~60ms instead of once per cover
        if(m_currentGridIndices.contains(artistIndex)) {
            m_coverFadeProgress[artistIndex] = 0;
            if(m_fadeTimer && !m_fadeTimer->isActive()) {
                m_fadeTimer->start();
            }
        }
        requestRepaint();
    }
}
