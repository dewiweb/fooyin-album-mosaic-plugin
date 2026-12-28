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

#include "albummosaicplugin.h"

#include "albummosaicwidget.h"
#include "artistmosaicwidget.h"
#include "artistcoverdownloader.h"
#include "mosaiclogging.h"

#include <gui/widgetprovider.h>
#include <gui/coverprovider.h>
#include <utils/settings/settingsmanager.h>

// Debug output is opt-in: QT_LOGGING_RULES="fy.albummosaic.debug=true".
Q_LOGGING_CATEGORY(lcAlbumMosaic, "fy.albummosaic", QtInfoMsg)

void AlbumMosaicPlugin::initialise(const Fooyin::CorePluginContext& context)
{
    m_core = std::make_unique<Fooyin::CorePluginContext>(context);

    // Create settings for both widgets — each has its own namespace so their
    // sort/column/filter preferences stay independent.
    if(context.settingsManager) {
        for(const char* prefix : {"AlbumMosaic", "ArtistMosaic"}) {
            const QString p = QString::fromLatin1(prefix);
            context.settingsManager->createSetting(p + QStringLiteral("/EnableAnim"), true);
            context.settingsManager->createSetting(p + QStringLiteral("/ColumnCount"), 10);
            context.settingsManager->createSetting(p + QStringLiteral("/GenreFilter"), QString());
            context.settingsManager->createSetting(p + QStringLiteral("/ArtistFilter"), QString());
            context.settingsManager->createSetting(p + QStringLiteral("/AnimType"), QStringLiteral("Flip3D"));
            context.settingsManager->createSetting(p + QStringLiteral("/AnimSpeed"), QStringLiteral("Medium"));
            context.settingsManager->createSetting(p + QStringLiteral("/AnimScope"), QStringLiteral("Single"));
            context.settingsManager->createSetting(p + QStringLiteral("/BgColor"), QStringLiteral("#000000"));
            context.settingsManager->createSetting(p + QStringLiteral("/SortMode"), QStringLiteral("Random"));
        }
        context.settingsManager->createSetting(QStringLiteral("ArtistMosaic/AutoDownloadArtistCovers"), false);
    }
}

void AlbumMosaicPlugin::initialise(const Fooyin::GuiPluginContext& context)
{
    m_context = const_cast<Fooyin::GuiPluginContext*>(&context);

    // Use the shared CoverRepository from the GUI context (0.12.6+)
    // This shares the cover cache with all other fooyin widgets
    if(context.coverRepository) {
        m_coverProvider = new Fooyin::CoverProvider(context.coverRepository, this);
        m_coverProvider->setUsePlaceholder(false);
    }

    // Create the shared artist cover downloader (singleton at plugin level)
    m_artistCoverDownloader = new ArtistCoverDownloader(m_core.get(), m_context, this);

    context.widgetProvider->registerWidget("AlbumMosaic", [this]() { return new AlbumMosaicWidget(m_context, m_core.get(), m_coverProvider); }, "Album Mosaic");
    context.widgetProvider->registerWidget("ArtistMosaic", [this]() { return new ArtistMosaicWidget(m_context, m_core.get(), m_coverProvider, m_artistCoverDownloader); }, "Artist Mosaic");
}
