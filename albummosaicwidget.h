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

// Album cover mosaic: one square tile per album (front cover), grouped by
// "album|albumArtist". Shared grid/animation infrastructure lives in
// MosaicWidgetBase — this class only supplies the album-specific bits.
class AlbumMosaicWidget : public MosaicWidgetBase
{
    Q_OBJECT

public:
    explicit AlbumMosaicWidget(Fooyin::GuiPluginContext* guiContext, Fooyin::CorePluginContext* coreContext, Fooyin::CoverProvider* coverProvider, QWidget* parent = nullptr);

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
    void drawPlaceholder(QPainter& painter, const QRect& cell, const AlbumInfo& info) override;
    QString settingsPrefix() const override;
};
