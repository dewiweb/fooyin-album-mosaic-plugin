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

#include "albummosaicwidget.h"
#include "mosaiclogging.h"

#include <QPainter>
#include <QTimer>
#include <QRandomGenerator>
#include <algorithm>
#include <core/library/musiclibrary.h>
#include <core/track.h>
#include <gui/coverprovider.h>
#include <core/plugins/coreplugincontext.h>

AlbumMosaicWidget::AlbumMosaicWidget(Fooyin::GuiPluginContext* guiContext, Fooyin::CorePluginContext* coreContext, Fooyin::CoverProvider* coverProvider, QWidget* parent)
    : MosaicWidgetBase{guiContext, coreContext, coverProvider, parent}
{
    // Read global defaults now that the object is fully constructed
    // (settingsPrefix() resolves to "AlbumMosaic").
    loadSettings();
}

QString AlbumMosaicWidget::name() const
{
    return tr("Album Mosaic");
}

QString AlbumMosaicWidget::layoutName() const
{
    return QStringLiteral("AlbumMosaic");
}

QString AlbumMosaicWidget::settingsPrefix() const
{
    return QStringLiteral("AlbumMosaic");
}

Fooyin::Track::Cover AlbumMosaicWidget::coverType() const
{
    return Fooyin::Track::Cover::Front;
}

QString AlbumMosaicWidget::itemKeyForParts(const QString& album, const QString& albumArtist) const
{
    return album + QLatin1Char('|') + albumArtist;
}

QList<MosaicWidgetBase::SortMode> AlbumMosaicWidget::availableSortModes() const
{
    return {SortMode::Random, SortMode::Alphabetical, SortMode::YearDesc, SortMode::Year,
            SortMode::Rating, SortMode::PlayCount, SortMode::Recent};
}

void AlbumMosaicWidget::loadItems()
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

    // Track whether the album set actually changed — avoids regenerating
    // the grid order on redundant calls (startup, tracksLoaded, loadSettings).
    // Compare keys, not just the count: replacing one album with another must
    // still rebuild deterministic sort orders.
    m_albums.clear();
    m_albumTracksCache.clear();
    m_albumKeyToIndex.clear();
    m_pendingPreload.clear(); // Album indices are about to become invalid
    m_activeAnims.clear();    // Active anims hold order/cell indices into the old set
    QSet<QString> uniqueAlbums;

    for(const Fooyin::Track& track : tracks) {
        const QString album = track.album();
        const QString albumArtist = track.effectiveAlbumArtist(true);

        if(album.isEmpty() || albumArtist.isEmpty()) {
            continue;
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
            if(!album.contains(m_searchQuery, Qt::CaseInsensitive)
               && !albumArtist.contains(m_searchQuery, Qt::CaseInsensitive)) {
                continue;
            }
        }

        const QString albumKey = itemKeyForParts(album, albumArtist);
        if(!uniqueAlbums.contains(albumKey)) {
            uniqueAlbums.insert(albumKey);

            AlbumInfo info;
            info.album = album;
            info.albumArtist = albumArtist;
            info.filePath = track.filepath();
            info.track = track;
            m_albums.append(info);
        }

        // Bug 3: Cache tracks per album while scanning
        m_albumTracksCache[albumKey].push_back(track);
    }

    // Only reshuffle and regenerate the grid order if the album set changed.
    // This prevents the grid from flickering/replacing at startup when
    // loadItems() is called multiple times (constructor + tracksLoaded).
    // Compare item content, not just count or identity: replacing one album
    // with another, changing its year, or changing the representative file must
    // still rebuild deterministic sort orders and cover associations.
    QSet<QString> itemState;
    for(const AlbumInfo& info : m_albums) {
        itemState.insert(QStringList{
            itemKey(info), info.album, info.albumArtist, info.filePath,
            QString::number(info.track.year()),
        }.join(QChar(31)));
    }
    const bool albumSetChanged = itemState != m_itemState;
    m_itemState = itemState;

    if(albumSetChanged) {
        std::shuffle(m_albums.begin(), m_albums.end(), *QRandomGenerator::global());
        qCDebug(lcAlbumMosaic) << "[AlbumMosaic] Loaded" << m_albums.size() << "albums from Fooyin library";
        randomizeGrid();
    } else {
        updateMosaic();
    }

    rebuildItemIndex();
}

QPixmap AlbumMosaicWidget::fetchCover(const AlbumInfo& info, const Fooyin::ThumbnailSize& coverSize)
{
    return m_coverProvider->trackCoverThumbnail(info.track, coverSize, coverType());
}

void AlbumMosaicWidget::onCoverAdded(const Fooyin::Track& track, int itemIndex)
{
    Q_UNUSED(track)
    Q_UNUSED(itemIndex)
    // Shared invalidation is done by the base coverAdded handler — album
    // covers need no extra bookkeeping.
}

Fooyin::TrackList AlbumMosaicWidget::tracksForItem(const AlbumInfo& info) const
{
    // Bug 3: Use cache instead of scanning full library
    const QString key = itemKey(info);
    if(m_albumTracksCache.contains(key)) {
        Fooyin::TrackList tracks = m_albumTracksCache[key];
        std::sort(tracks.begin(), tracks.end(), &MosaicWidgetBase::compareTracksForPlayback);
        return tracks;
    }
    return {};
}

QString AlbumMosaicWidget::playlistNameFor(const AlbumInfo& info) const
{
    return info.album + QStringLiteral(" - ") + info.albumArtist;
}

QString AlbumMosaicWidget::playActionLabel() const
{
    return tr("Play Album");
}

QString AlbumMosaicWidget::itemMenuLabel() const
{
    return tr("Album");
}

void AlbumMosaicWidget::drawPlaceholder(QPainter& painter, const QRect& cell, const AlbumInfo& info)
{
    // Generic placeholder: ♪ + album name
    painter.setPen(QColor(200, 200, 200));
    QFont font = painter.font();
    font.setPixelSize(cell.height() / 3);
    painter.setFont(font);
    painter.drawText(cell, Qt::AlignCenter, QStringLiteral("♪"));

    font.setPixelSize(cell.height() / 8);
    painter.setFont(font);
    QString shortName = info.album;
    if(shortName.length() > 15) {
        shortName = shortName.left(12) + "...";
    }
    QRect textRect = cell;
    textRect.setTop(cell.top() + cell.height() / 2);
    painter.drawText(textRect, Qt::AlignCenter, shortName);
}
