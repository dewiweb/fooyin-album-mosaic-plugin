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
 */

#include "artistcoverdownloader.h"
#include "mosaiclogging.h"

#include "artistcoverpaths.h"

#include <core/network/networkaccessmanager.h>
#include <core/track.h>
#include <gui/coverrepository.h>
#include <utils/settings/settingsmanager.h>

#include <QByteArray>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QDebug>

using namespace Qt::StringLiterals;

using ArtistCoverPaths::normArtistDirName;

ArtistCoverDownloader::ArtistCoverDownloader(Fooyin::CorePluginContext* coreContext,
                                             Fooyin::GuiPluginContext* guiContext,
                                             QObject* parent)
    : QObject{parent}
    , m_coreContext{coreContext}
    , m_guiContext{guiContext}
    , m_apiKey{QString::fromLatin1(QByteArray::fromBase64(AccessKeyB64))}
    , m_secret{QString::fromLatin1(QByteArray::fromBase64(SecretB64))}
{
}

ArtistCoverDownloader::~ArtistCoverDownloader()
{
    cancel();
}

void ArtistCoverDownloader::downloadMissing(const QList<QPair<QString, Fooyin::Track>>& artists)
{
    // Guard against multiple instances starting a download simultaneously
    if(m_running) {
        qCDebug(lcAlbumMosaic) << "[ArtistCoverDownloader] Download already in progress, skipping";
        return;
    }
    // Filter out artists that already have a cover in the plugin cache or
    // in the artist's parent directory — avoids re-downloading on every restart.

    // Detect representative-track directories shared by several artists: an
    // artist.jpg in such a dir is ambiguous and must not count as "has cover".
    QHash<QString, QString> dirFirstArtist;
    m_sharedRepDirs.clear();
    for(const auto& [artist, track] : artists) {
        if(!track.isValid()) {
            continue;
        }
        const QString dir = QFileInfo(track.filepath()).absolutePath();
        const QString key = ArtistCoverPaths::normalizedArtistKey(artist);
        auto it = dirFirstArtist.find(dir);
        if(it == dirFirstArtist.end()) {
            dirFirstArtist.insert(dir, key);
        }
        else if(it.value() != key) {
            m_sharedRepDirs.insert(dir);
        }
    }

    QList<QPair<QString, Fooyin::Track>> toDownload;
    QSet<QString> seenKeys; // name variants share one normalized identity

    for(const auto& [artist, track] : artists) {
        const QString key = ArtistCoverPaths::normalizedArtistKey(artist);
        // "Various Artists" is a grouping pseudo-artist for compilations, not
        // an imageable artist identity; don't burn API requests on it.
        if(key == QStringLiteral("variousartists")) {
            continue;
        }
        if(seenKeys.contains(key)) {
            continue;
        }
        seenKeys.insert(key);
        if(QFile::exists(ArtistCoverPaths::cachePathFor(artist))) {
            continue;
        }
        // Negative cache: every source already failed for this artist —
        // don't burn network requests on it ever again (Lollypop pattern).
        if(ArtistCoverPaths::hasFailed(artist)) {
            continue;
        }

        if(track.isValid()) {
            const QString trackDir = QFileInfo(track.filepath()).absolutePath();
            const QString parentDir = ArtistCoverPaths::parentPathFor(trackDir);
            const QDir parentQDir{parentDir};
            // A parent artist.jpg is unambiguous only when the parent itself is
            // named after the artist (the usual Artist/Album layout). A generic
            // parent such as /Music/Compilations must not make us skip the
            // download or receive an artist-specific file.
            QStringList checks;
            if(ArtistCoverPaths::normalizedArtistKey(artist) == normArtistDirName(parentQDir.dirName())) {
                checks << parentQDir.absoluteFilePath("artist.jpg")
                       << parentQDir.absoluteFilePath("artist.png");
            }
            // Track dir files only count when the dir is single-artist.
            if(!m_sharedRepDirs.contains(trackDir)) {
                checks << QDir(trackDir).absoluteFilePath("artist.jpg")
                       << QDir(trackDir).absoluteFilePath("artist.png");
            }
            bool found = false;
            for(const QString& path : checks) {
                if(QFile::exists(path)) {
                    found = true;
                    break;
                }
            }
            if(found) continue;
        }

        toDownload.append({artist, track});
    }

    m_queue = toDownload;
    m_queuedArtists.clear();
    for(const auto& [artist, track] : toDownload) {
        m_queuedArtists.insert(ArtistCoverPaths::normalizedArtistKey(artist));
    }
    m_totalCount = toDownload.size();
    m_doneCount = 0;
    m_cancelled = false;
    m_running = true;
    qCDebug(lcAlbumMosaic) << "[ArtistCoverDownloader] Starting download for" << m_totalCount << "artists"
             << "(" << artists.size() - m_totalCount << "already have covers)";
    processNext();
}

void ArtistCoverDownloader::downloadSingleArtist(const QString& artistName, const Fooyin::Track& track)
{
    m_cancelled = false;
    // Explicit user action — clear any stale negative-cache marker so the retry works
    QFile::remove(ArtistCoverPaths::failedPathFor(artistName));
    // Priority slot: front of the queue, goes through the full source chain
    // (Deezer first — much faster than the old direct-to-Discogs path).
    const QString key = ArtistCoverPaths::normalizedArtistKey(artistName);
    if(!m_queuedArtists.contains(key) && ArtistCoverPaths::normalizedArtistKey(m_currentArtist) != key) {
        m_queue.prepend({artistName, track});
        m_queuedArtists.insert(key);
        m_totalCount = m_doneCount + m_queue.size();
    }
    if(!m_running) {
        m_running = true;
        processNext();
    }
}

void ArtistCoverDownloader::enqueueArtist(const QString& artistName, const Fooyin::Track& track)
{
    // Lollypop-style on-demand download: called when a visible tile has no
    // cover. Front-inserts so browsing-visible artists win over the bulk queue.
    if(m_cancelled || artistName.isEmpty()) {
        return;
    }
    if(ArtistCoverPaths::hasFailed(artistName)
       || QFile::exists(ArtistCoverPaths::cachePathFor(artistName))) {
        return;
    }
    const QString key = ArtistCoverPaths::normalizedArtistKey(artistName);
    if(key == QStringLiteral("variousartists")) {
        return;
    }
    if(m_queuedArtists.contains(key) || ArtistCoverPaths::normalizedArtistKey(m_currentArtist) == key) {
        return;
    }
    m_queuedArtists.insert(key);
    m_queue.prepend({artistName, track});
    m_totalCount = m_doneCount + m_queue.size();
    if(!m_running) {
        m_running = true;
        m_cancelled = false;
        processNext();
    }
}

void ArtistCoverDownloader::cancel()
{
    m_cancelled = true;
    m_running = false;
    if(m_reply) {
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    m_queue.clear();
    m_queuedArtists.clear();
}

void ArtistCoverDownloader::processNext()
{
    if(m_cancelled) {
        return;
    }

    if(m_queue.isEmpty()) {
        m_running = false;
        qCDebug(lcAlbumMosaic) << "[ArtistCoverDownloader] Finished." << m_doneCount << "/" << m_totalCount << "covers downloaded";
        emit finished();
        return;
    }

    auto item = m_queue.takeFirst();
    m_queuedArtists.remove(ArtistCoverPaths::normalizedArtistKey(item.first));
    m_currentArtist = item.first;
    m_currentTrack = item.second;
    m_source = Source::Deezer;

    // Source chain: Deezer → AudioDB → Discogs (fast no-auth sources first,
    // throttled 3-request Discogs only as last resort — Lollypop pattern).
    searchDeezer();
}

void ArtistCoverDownloader::searchDeezer()
{
    if(m_cancelled || !m_coreContext || !m_coreContext->networkAccess) {
        finishCurrent(false);
        return;
    }

    m_source = Source::Deezer;

    QUrl url{QString::fromLatin1(DeezerSearchUrl)};
    QUrlQuery query;
    query.addQueryItem(u"q"_s, m_currentArtist);
    query.addQueryItem(u"output"_s, u"json"_s);
    url.setQuery(query);

    QNetworkRequest req{url};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "AlbumMosaicPlugin/1.0 (dewi)");

    m_reply = m_coreContext->networkAccess->get(req);
    connect(m_reply, &QNetworkReply::finished, this, &ArtistCoverDownloader::handleDeezerReply);
}

void ArtistCoverDownloader::handleDeezerReply()
{
    if(!m_reply || m_cancelled) {
        // cancel() already cleared the queue and nulled the reply. Do not turn
        // the aborted reply into another progress tick or restart the queue.
        return;
    }

    if(m_reply->error() != QNetworkReply::NoError) {
        qWarning() << "[ArtistCoverDownloader] Deezer search error for" << m_currentArtist << ":" << m_reply->errorString();
        m_reply->deleteLater();
        m_reply = nullptr;
        // Fall back to AudioDB on network error
        searchAudioDb();
        return;
    }

    const QByteArray data = m_reply->readAll();
    m_reply->deleteLater();
    m_reply = nullptr;

    const QJsonDocument doc = QJsonDocument::fromJson(data);
    const QJsonObject obj = doc.object();
    const QJsonArray results = obj.value("data"_L1).toArray();

    if(results.isEmpty()) {
        // No Deezer results — try AudioDB
        searchAudioDb();
        return;
    }

    // Find the first result with a usable image (picture_xl or picture_big)
    for(const auto& resultVal : results) {
        const QJsonObject result = resultVal.toObject();
        const QString name = result.value("name"_L1).toString();
        // Skip if the artist name doesn't match (case-insensitive)
        if(!name.contains(m_currentArtist, Qt::CaseInsensitive)
           && !m_currentArtist.contains(name, Qt::CaseInsensitive)) {
            continue;
        }

        // Prefer picture_xl (1000x1000), fall back to picture_big (500x500)
        QString imageUrl = result.value("picture_xl"_L1).toString();
        if(imageUrl.isEmpty()) {
            imageUrl = result.value("picture_big"_L1).toString();
        }
        if(imageUrl.isEmpty()) {
            continue;
        }

        downloadImage(imageUrl);
        return;
    }

    // Deezer had results but none matched or had images — try AudioDB
    searchAudioDb();
}

void ArtistCoverDownloader::searchAudioDb()
{
    if(m_cancelled || !m_coreContext || !m_coreContext->networkAccess) {
        finishCurrent(false);
        return;
    }

    m_source = Source::AudioDb;

    QUrl url{QString::fromLatin1(AudioDbSearchUrl)};
    QUrlQuery query;
    query.addQueryItem(u"s"_s, m_currentArtist);
    url.setQuery(query);

    QNetworkRequest req{url};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "AlbumMosaicPlugin/1.0 (dewi)");

    m_reply = m_coreContext->networkAccess->get(req);
    connect(m_reply, &QNetworkReply::finished, this, &ArtistCoverDownloader::handleAudioDbReply);
}

void ArtistCoverDownloader::handleAudioDbReply()
{
    if(!m_reply || m_cancelled) {
        // cancel() already cleared the queue and nulled the reply. Do not turn
        // the aborted reply into another progress tick or restart the queue.
        return;
    }

    if(m_reply->error() != QNetworkReply::NoError) {
        qWarning() << "[ArtistCoverDownloader] AudioDB search error for" << m_currentArtist << ":" << m_reply->errorString();
        m_reply->deleteLater();
        m_reply = nullptr;
        searchArtist();
        return;
    }

    const QByteArray data = m_reply->readAll();
    m_reply->deleteLater();
    m_reply = nullptr;

    const QJsonDocument doc = QJsonDocument::fromJson(data);
    const QJsonObject obj = doc.object();
    // AudioDB returns {"artists": null} when nothing matches
    const QJsonArray results = obj.value("artists"_L1).toArray();

    for(const auto& resultVal : results) {
        const QJsonObject result = resultVal.toObject();
        const QString name = result.value("strArtist"_L1).toString();
        if(!name.contains(m_currentArtist, Qt::CaseInsensitive)
           && !m_currentArtist.contains(name, Qt::CaseInsensitive)) {
            continue;
        }
        // strArtistThumb is a square-ish artist photo; prefer it over the
        // wide banner-style strArtistFanart for our circular tiles.
        QString imageUrl = result.value("strArtistThumb"_L1).toString();
        if(imageUrl.isEmpty()) {
            imageUrl = result.value("strArtistFanart"_L1).toString();
        }
        if(imageUrl.isEmpty()) {
            continue;
        }
        downloadImage(imageUrl);
        return;
    }

    // AudioDB found nothing usable — last resort: Discogs
    searchArtist();
}

void ArtistCoverDownloader::searchArtist()
{
    if(m_cancelled || !m_coreContext || !m_coreContext->networkAccess) {
        finishCurrent(false);
        return;
    }

    m_source = Source::Discogs;

    // Throttle Discogs requests (1 req/sec rate limit)
    QTimer::singleShot(1100, this, [this]() {
        if(m_cancelled) return;

        QUrl url{QString::fromLatin1(SearchUrl)};
        QUrlQuery query;
        query.addQueryItem(u"key"_s, m_apiKey);
        query.addQueryItem(u"secret"_s, m_secret);
        query.addQueryItem(u"type"_s, u"artist"_s);
        query.addQueryItem(u"q"_s, m_currentArtist);
        url.setQuery(query);

        QNetworkRequest req{url};
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setRawHeader("User-Agent", "AlbumMosaicPlugin/1.0 (dewi)");

        m_reply = m_coreContext->networkAccess->get(req);
        connect(m_reply, &QNetworkReply::finished, this, &ArtistCoverDownloader::handleSearchReply);
    });
}

void ArtistCoverDownloader::handleSearchReply()
{
    if(!m_reply || m_cancelled) {
        // cancel() already cleared the queue and nulled the reply. Do not turn
        // the aborted reply into another progress tick or restart the queue.
        return;
    }

    if(m_reply->error() != QNetworkReply::NoError) {
        qWarning() << "[ArtistCoverDownloader] Search error for" << m_currentArtist << ":" << m_reply->errorString();
        m_reply->deleteLater();
        m_reply = nullptr;
        finishCurrent(false);
        return;
    }

    const QByteArray data = m_reply->readAll();
    m_reply->deleteLater();
    m_reply = nullptr;

    const QJsonDocument doc = QJsonDocument::fromJson(data);
    const QJsonObject obj = doc.object();
    const QJsonArray results = obj.value("results"_L1).toArray();

    if(results.isEmpty()) {
        qCDebug(lcAlbumMosaic) << "[ArtistCoverDownloader] No results for" << m_currentArtist;
        ArtistCoverPaths::markFailed(m_currentArtist); // all sources exhausted — never retry
        finishCurrent(false);
        return;
    }

    // Take the first result (most relevant)
    const QJsonObject firstResult = results.at(0).toObject();
    const QString resourceUrl = firstResult.value("resource_url"_L1).toString();

    if(resourceUrl.isEmpty()) {
        ArtistCoverPaths::markFailed(m_currentArtist);
        finishCurrent(false);
        return;
    }

    fetchArtistProfile(resourceUrl);
}

void ArtistCoverDownloader::fetchArtistProfile(const QString& resourceUrl)
{
    // The search request already consumed one Discogs request. Keep every API
    // step below the documented 1 req/sec budget, not only the first one.
    QTimer::singleShot(1100, this, [this, resourceUrl]() {
        fetchArtistProfileNow(resourceUrl);
    });
}

void ArtistCoverDownloader::fetchArtistProfileNow(const QString& resourceUrl)
{
    if(m_cancelled || !m_coreContext || !m_coreContext->networkAccess) {
        finishCurrent(false);
        return;
    }

    QUrl url{resourceUrl};
    QUrlQuery query;
    query.addQueryItem(u"key"_s, m_apiKey);
    query.addQueryItem(u"secret"_s, m_secret);
    url.setQuery(query);

    QNetworkRequest req{url};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "AlbumMosaicPlugin/1.0 (dewi)");

    m_reply = m_coreContext->networkAccess->get(req);
    connect(m_reply, &QNetworkReply::finished, this, &ArtistCoverDownloader::handleProfileReply);
}

void ArtistCoverDownloader::handleProfileReply()
{
    if(!m_reply || m_cancelled) {
        // cancel() already cleared the queue and nulled the reply. Do not turn
        // the aborted reply into another progress tick or restart the queue.
        return;
    }

    if(m_reply->error() != QNetworkReply::NoError) {
        qWarning() << "[ArtistCoverDownloader] Profile error for" << m_currentArtist << ":" << m_reply->errorString();
        m_reply->deleteLater();
        m_reply = nullptr;
        finishCurrent(false);
        return;
    }

    const QByteArray data = m_reply->readAll();
    m_reply->deleteLater();
    m_reply = nullptr;

    const QJsonDocument doc = QJsonDocument::fromJson(data);
    const QJsonObject obj = doc.object();
    const QJsonArray images = obj.value("images"_L1).toArray();

    if(images.isEmpty()) {
        qCDebug(lcAlbumMosaic) << "[ArtistCoverDownloader] No images for" << m_currentArtist;
        ArtistCoverPaths::markFailed(m_currentArtist);
        finishCurrent(false);
        return;
    }

    // Find the first image >=300x300 with aspect ratio >=0.75 (same criteria as fooyin's DiscogsArtwork)
    for(const auto& imageVal : images) {
        const QJsonObject imageObj = imageVal.toObject();
        const QString imageUrl = imageObj.value("resource_url"_L1).toString();
        const auto width = imageObj.value("width"_L1).toVariant().toFloat();
        const auto height = imageObj.value("height"_L1).toVariant().toFloat();

        if(imageUrl.isEmpty() || width < 300 || height < 300) {
            continue;
        }

        const float aspectRatio = std::min(width, height) / std::max(width, height);
        if(aspectRatio < 0.75F) {
            continue;
        }

        downloadImage(imageUrl);
        return;
    }

    qCDebug(lcAlbumMosaic) << "[ArtistCoverDownloader] No suitable image for" << m_currentArtist;
    ArtistCoverPaths::markFailed(m_currentArtist);
    finishCurrent(false);
}

void ArtistCoverDownloader::downloadImage(const QString& imageUrl)
{
    if(m_source == Source::Discogs) {
        QTimer::singleShot(1100, this, [this, imageUrl]() {
            downloadImageNow(imageUrl);
        });
        return;
    }
    downloadImageNow(imageUrl);
}

void ArtistCoverDownloader::downloadImageNow(const QString& imageUrl)
{
    if(m_cancelled || !m_coreContext || !m_coreContext->networkAccess) {
        finishCurrent(false);
        return;
    }

    QNetworkRequest req{QUrl{imageUrl}};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "AlbumMosaicPlugin/1.0 (dewi)");

    m_reply = m_coreContext->networkAccess->get(req);
    connect(m_reply, &QNetworkReply::finished, this, &ArtistCoverDownloader::handleImageReply);
}

void ArtistCoverDownloader::handleImageReply()
{
    if(!m_reply || m_cancelled) {
        // cancel() already cleared the queue and nulled the reply. Do not turn
        // the aborted reply into another progress tick or restart the queue.
        return;
    }

    if(m_reply->error() != QNetworkReply::NoError) {
        qWarning() << "[ArtistCoverDownloader] Image download error for" << m_currentArtist << ":" << m_reply->errorString();
        m_reply->deleteLater();
        m_reply = nullptr;
        finishCurrent(false);
        return;
    }

    const QByteArray data = m_reply->readAll();
    m_reply->deleteLater();
    m_reply = nullptr;

    if(data.isEmpty()) {
        finishCurrent(false);
        return;
    }

    saveCover(data);
}

void ArtistCoverDownloader::saveCover(const QByteArray& data)
{
    if(!m_currentTrack.isValid() || m_currentTrack.filepath().isEmpty()) {
        qCDebug(lcAlbumMosaic) << "[ArtistCoverDownloader] No track path for" << m_currentArtist << ", skipping save";
        finishCurrent(false);
        return;
    }

    // Validate before caching: a 200 response can still be an HTML error page
    // or another non-image payload. Without this, the positive cache would pin
    // a corrupt file and prevent future retries.
    QImage image;
    if(!image.loadFromData(data)) {
        qWarning() << "[ArtistCoverDownloader] Downloaded payload is not a valid image for" << m_currentArtist;
        finishCurrent(false);
        return;
    }

    // Keep JPEG bytes bit-for-bit. Transcode other valid formats to JPEG so the
    // stable .jpg cache filename does not lie to other players.
    QByteArray imageData{data};
    const bool isJpeg = data.size() >= 2
        && static_cast<unsigned char>(data.at(0)) == 0xFF
        && static_cast<unsigned char>(data.at(1)) == 0xD8;
    if(!isJpeg) {
        QByteArray encoded;
        QBuffer buffer{&encoded};
        buffer.open(QIODevice::WriteOnly);
        if(!image.save(&buffer, "JPG", 90)) {
            qWarning() << "[ArtistCoverDownloader] Failed to convert downloaded image for" << m_currentArtist;
            finishCurrent(false);
            return;
        }
        imageData = encoded;
    }

    // Save to the plugin cache, plus one directory copy for interoperability —
    // but only into a directory that unambiguously belongs to this artist:
    //   - track dir itself when it is named after the artist (flat layout)
    //   - its parent when that is named after the artist (Artist/Album layout)
    // A parent with any other name may contain many artists (for example
    // /Music/Compilations), so writing artist.jpg there would leak the image to
    // unrelated artists. In that case the md5 plugin cache is sufficient.
    const QString trackDir = QFileInfo(m_currentTrack.filepath()).absolutePath();
    const QDir trackQDir{trackDir};
    QDir parentQDir = trackQDir;
    parentQDir.cdUp();
    const QString artistKey = ArtistCoverPaths::normalizedArtistKey(m_currentArtist);

    QString artistDirPath;
    if(!artistKey.isEmpty() && normArtistDirName(trackQDir.dirName()) == artistKey) {
        artistDirPath = trackDir;
    }
    else if(!artistKey.isEmpty() && normArtistDirName(parentQDir.dirName()) == artistKey) {
        artistDirPath = parentQDir.absolutePath();
    }

    // Plugin cache path
    const QString cacheDir = ArtistCoverPaths::cacheDir();
    QDir().mkpath(cacheDir);
    const QString cachePath = ArtistCoverPaths::cachePathFor(m_currentArtist);

    bool saved = false;

    // Save to plugin cache
    QFile cacheFile{cachePath};
    if(cacheFile.open(QIODevice::WriteOnly) && cacheFile.write(imageData) == imageData.size()) {
        cacheFile.close();
        qCDebug(lcAlbumMosaic) << "[ArtistCoverDownloader] Cached cover for" << m_currentArtist << "to" << cachePath;
        saved = true;
    }

    // Save to the artist directory copy (if we found a safe location)
    if(!artistDirPath.isEmpty() && artistDirPath != cacheDir) {
        const QString artistPath = QDir(artistDirPath).absoluteFilePath("artist.jpg");
        QFile artistFile{artistPath};
        if(artistFile.open(QIODevice::WriteOnly) && artistFile.write(imageData) == imageData.size()) {
            artistFile.close();
            qCDebug(lcAlbumMosaic) << "[ArtistCoverDownloader] Saved cover for" << m_currentArtist << "to" << artistPath << "(artist dir)";
            saved = true;
        }
    }

    if(!saved) {
        qWarning() << "[ArtistCoverDownloader] Failed to save cover for" << m_currentArtist;
        finishCurrent(false);
        return;
    }

    // Success — clear any negative-cache marker (cover exists after all)
    QFile::remove(ArtistCoverPaths::failedPathFor(m_currentArtist));

    // Invalidate the CoverRepository cache for this track so fooyin picks up the new file
    if(m_guiContext && m_guiContext->coverRepository) {
        m_guiContext->coverRepository->removeFromCache(m_currentTrack);
    }

    emit coverDownloaded(m_currentArtist);
    finishCurrent(true);
}

void ArtistCoverDownloader::finishCurrent(bool success)
{
    m_doneCount++;
    emit progress(m_doneCount, m_totalCount);

    if(!success) {
        qCDebug(lcAlbumMosaic) << "[ArtistCoverDownloader] Failed to download cover for" << m_currentArtist;
    }

    processNext();
}
