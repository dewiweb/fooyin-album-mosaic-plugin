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

// Shared artist-cover path helpers — single source of truth for the md5-keyed
// plugin cache used by ArtistMosaicWidget and ArtistCoverDownloader.

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QString>

namespace ArtistCoverPaths {

// Plugin-owned artist cover store, independent of track paths.
inline QString cacheDir()
{
    return QDir::homePath() + QStringLiteral("/.local/share/fooyin/artistcovers");
}

// Normalize a directory or artist name for fuzzy comparison — ignores case,
// accents (KD decomposition drops diacritic marks: "Beyoncé" == "Beyonce",
// "Bjørn" == "Bjorn"), punctuation/spacing and a leading "the". CJK and other
// non-Latin letters are preserved.
inline QString normArtistDirName(const QString& name)
{
    QString out;
    out.reserve(name.size());
    const QString decomposed = name.normalized(QString::NormalizationForm_KD).toLower();
    for(const QChar c : decomposed) {
        if(c.isLetterOrNumber()) {
            out.append(c);
        }
    }
    if(out.startsWith(QLatin1String("the"))) {
        out = out.mid(3);
    }
    return out;
}


// Normalized parent directory path. Do not use QDir(path).absoluteFilePath("..")
// for this: it keeps a literal ".." component and dirName() then returns ".."
// instead of the real parent directory name.
inline QString parentPathFor(const QString& path)
{
    QDir dir{path};
    dir.cdUp();
    return dir.absolutePath();
}

// Stable artist identity — Lollypop pattern: names are normalized BEFORE
// hashing so "The Beatles", "Beatles, The" and "BEATLES" resolve to the same
// tile, cache entry and download. Guest-artist suffixes collapse into the
// primary artist ("Danakil feat X" -> "Danakil"), but ONLY on unambiguous
// feat/ft markers — "&"/","/"with"/"vs" are never split since they are part
// of real names ("Simon & Garfunkel", "Tyler, The Creator"). Falls back to
// the raw name when normalization strips everything (e.g. "!!!").
inline QString normalizedArtistKey(const QString& artist)
{
    static const QRegularExpression featRe{
        QStringLiteral("\\s+[(]?(?:feat\\.?|ft\\.?|featuring)\\s+.*$"),
        QRegularExpression::CaseInsensitiveOption};
    QString primary = artist;
    primary.remove(featRe);
    QString key = normArtistDirName(primary);
    if(key.isEmpty()) {
        key = normArtistDirName(artist); // e.g. name starts with the feat tag
    }
    return key.isEmpty() ? artist.trimmed() : key;
}

inline QString md5Key(const QString& artist)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(normalizedArtistKey(artist).toUtf8(), QCryptographicHash::Md5).toHex());
}

inline QString cachePathFor(const QString& artist)
{
    return cacheDir() + QLatin1Char('/') + md5Key(artist) + QStringLiteral(".jpg");
}

// Negative-cache marker: written when all sources failed for an artist so it
// is never re-queued (Lollypop does the same by storing an empty artwork).
inline QString failedPathFor(const QString& artist)
{
    return cacheDir() + QLatin1Char('/') + md5Key(artist) + QStringLiteral(".none");
}

inline bool hasFailed(const QString& artist)
{
    return QFile::exists(failedPathFor(artist));
}

inline void markFailed(const QString& artist)
{
    QDir().mkpath(cacheDir());
    QFile f{failedPathFor(artist)};
    if(!f.open(QIODevice::WriteOnly)) {
        return;
    }
}

} // namespace ArtistCoverPaths
