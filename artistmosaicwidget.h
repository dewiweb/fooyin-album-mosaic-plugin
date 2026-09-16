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

#include "mosaicwidgetbase.h"

#include <QList>
#include <QPair>

class ArtistCoverDownloader;

// Artist cover mosaic: one avatar tile per album artist. Shared
// grid/animation infrastructure lives in MosaicWidgetBase — this class adds
// artist grouping, the md5-keyed cover cache, shared-directory ambiguity
// handling, sync with fooyin's native artwork actions and the shared
// ArtistCoverDownloader (Deezer → Discogs fallback).
class ArtistMosaicWidget : public MosaicWidgetBase
{
    Q_OBJECT

public:
    explicit ArtistMosaicWidget(Fooyin::GuiPluginContext* guiContext, Fooyin::CorePluginContext* coreContext, Fooyin::CoverProvider* coverProvider, ArtistCoverDownloader* artistCoverDownloader, QWidget* parent = nullptr);

    QString name() const override;
    QString layoutName() const override;

protected:
    void loadItems() override;
    Fooyin::Track::Cover coverType() const override;
    QString itemKeyForParts(const QString& album, const QString& albumArtist) const override;
    QPixmap fetchCover(const AlbumInfo& info, const Fooyin::ThumbnailSize& coverSize) override;
    void onCoverAdded(const Fooyin::Track& track, int itemIndex) override;
    Fooyin::TrackList tracksForItem(const AlbumInfo& info) const override;
    QString playlistNameFor(const AlbumInfo& info) const override;
    QString playActionLabel() const override;
    QString itemMenuLabel() const override;
    QList<SortMode> availableSortModes() const override;
    // Browsing a flat artist list is A-Z by nature — and it makes the
    // letter-jump bar usable out of the box.
    SortMode defaultSortMode() const override { return SortMode::Alphabetical; }
    int tileRadius(const QSize& cellSize) const override { return cellSize.width() / 8; }
    void drawPlaceholder(QPainter& painter, const QRect& cell, const AlbumInfo& info) override;
    void addItemContextActions(QMenu* menu, const AlbumInfo& info) override;
    QString settingsPrefix() const override;
    void loadModeSettings(Fooyin::SettingsManager* settings) override;

private:
    void downloadMissingArtistCovers();
    void onArtistCoverDownloaded(const QString& artist);
    void processCoverSync(); // Drain m_coverSyncQueue one artist at a time

    ArtistCoverDownloader* m_artistCoverDownloader{nullptr};
    QSet<QString> m_coverSyncPending; // Artist keys queued or in-flight (dedup)
    QList<QPair<QString, Fooyin::Track>> m_coverSyncQueue; // FIFO of artists awaiting sync
    QTimer* m_coverSyncTimer{nullptr}; // Serializes repository calls (~25/s max)
    bool m_coverSyncBusy{false};       // One async trackHasCover in flight
    bool m_coverSyncEnabled{false};    // Grace period during the initial library scan
    bool m_coverSyncArmed{false};      // Grace-period singleShot already scheduled
    QSet<QString> m_sharedArtistDirs; // Track dirs holding >1 artist — artist.jpg there is ambiguous
    // Artists whose cache file was written by processCoverSync (fooyin-attached
    // artwork). Only those may be deleted on hasCover=false — covers our
    // downloader wrote are invisible to fooyin's trackHasCover, so that check
    // must not be allowed to delete them (it caused a download→delete loop).
    QSet<QString> m_syncedArtistKeys;
    bool m_autoDownloadArtistCovers{false};
    bool m_downloadPending{false};
};
