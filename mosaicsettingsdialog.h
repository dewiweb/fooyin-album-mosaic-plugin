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

#include <QDialog>
#include <QCheckBox>
#include <QSpinBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>

class QVBoxLayout;

namespace Fooyin {
class SettingsManager;
class MusicLibrary;
}

// Settings dialog shared by the album and artist mosaic widgets.
// settingsPrefix selects the settings namespace ("AlbumMosaic"/"ArtistMosaic");
// artistMode enables the artist-only options (auto-download covers).
class MosaicSettingsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit MosaicSettingsDialog(Fooyin::SettingsManager* settingsManager, Fooyin::MusicLibrary* library,
                                  const QString& settingsPrefix, bool artistMode, QWidget* parent = nullptr);
    ~MosaicSettingsDialog() override;

private slots:
    void applySettings();
    void restoreDefaults();

private:
    void loadSettings();
    void saveSettings();
    void populateFiltersFromLibrary();
    void updateBgColorButton();
    QString key(const QString& name) const;

    Fooyin::SettingsManager* m_settingsManager;
    Fooyin::MusicLibrary* m_library;
    QString m_settingsPrefix;
    bool m_artistMode;
    QCheckBox* m_enableAnimCheckbox;
    QSpinBox* m_columnCountSpinBox;
    QComboBox* m_genreComboBox;
    QComboBox* m_artistComboBox;
    QComboBox* m_animTypeComboBox;
    QComboBox* m_animSpeedComboBox;
    QComboBox* m_animScopeComboBox;
    QComboBox* m_sortModeComboBox;
    QCheckBox* m_autoDownloadCheckbox;
    QPushButton* m_bgColorButton;
    QColor m_bgColor;
};
