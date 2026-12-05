/*
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * FontDaw
 * The notation-first DAW
 *
 * Copyright (C) 2026 FontDaw contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#pragma once

// FontDaw (FD-241): the one-time carry-over of the user's settings from the Development build's
// folders to a stable build's folders.
//
// The Qt application name decides where settings and app data live. Development builds
// (MUSE_APP_UNSTABLE ON) are "FontDawDevelopment", stable builds "FontDaw" (src/app/main.cpp), so
// the first start of a stable build would otherwise begin with factory settings. On that first
// start the settings and the app-data folder are copied over once:
// - never overwriting: a settings key or a file that already exists in the stable place is kept;
// - never touching the Development folders (read only);
// - symbolic links and other special files are skipped, nothing is followed out of the source
//   folder, and every path is built from the two folders and names from the directory listing,
//   never from file contents;
// - failures are collected in the report, never thrown: the app starts whatever happens.
// A marker file in the stable app-data folder records that the carry-over was done.
//
// Qt Core only, so that the unit tests can build it without the app.

#include <functional>
#include <memory>

#include <QSettings>
#include <QString>
#include <QStringList>

namespace mu::app {
struct SettingsCarryOverLocations {
    //! The Development build's app-data folder (read only).
    QString sourceAppDataDir;
    //! The stable build's app-data folder; created if needed. Holds the marker and lock files.
    QString targetAppDataDir;
    //! The Development build's and the stable build's user-files folder (<Documents>/<app name>):
    //! Templates, Styles, Plugins and Keyswitch Maps are copied; Scores and SoundFonts stay where
    //! they are and the stable settings point at them (owner, 3 December 2026). Either may be empty.
    QString sourceUserDataDir;
    QString targetUserDataDir;
    //! Open the Development build's and the stable build's settings. Either may be empty; then
    //! no settings are copied.
    std::function<std::unique_ptr<QSettings>()> openSourceSettings;
    std::function<std::unique_ptr<QSettings>()> openTargetSettings;
};

struct SettingsCarryOverReport {
    enum class Outcome {
        NotApplicable,  //!< no usable locations (e.g. a portable or --user-data-dir build)
        AlreadyDone,    //!< the marker says the carry-over was done on an earlier start
        TargetInUse,    //!< the stable folders were already in use without a marker: nothing copied
        NothingToCopy,  //!< no Development settings or app data exist
        Busy,           //!< another FontDaw instance is doing it right now
        Copied,         //!< the carry-over ran (see the counts and warnings)
    };

    Outcome outcome = Outcome::NotApplicable;
    int settingsKeysCopied = 0;
    int settingsKeysKept = 0;      //!< already set in the stable settings, left as they are
    int filesCopied = 0;
    int filesKept = 0;             //!< already present in the stable folder, left as they are
    int userFilesCopied = 0;       //!< files copied from the Development user-files folder
    QStringList pointedToDevelopment; //!< folder settings set to the Development user-files folder
    QStringList skipped;           //!< entries not copied on purpose (links, excluded names)
    QStringList warnings;          //!< what failed; the app goes on

    QString outcomeName() const;
};

//! Keys the operating system keeps in the application's settings domain (macOS: NS…, Apple…,
//! com.apple…). They neither mean that the stable settings are in use nor are they copied.
bool isSystemSettingsKey(const QString& key);

//! Puts the finished temporary copy `tmp` at `dst` without replacing anything at `dst`, and removes
//! `tmp` in every case except a successful fallback rename (which moves it). `temporaryLeft` is set
//! when `tmp` could not be removed.
enum class PlaceResult {
    Placed,
    TargetExists,  //!< dst existed (or appeared); left as it is
    Failed,
};
PlaceResult placeWithoutReplacing(const QString& tmp, const QString& dst, bool* temporaryLeft = nullptr);

//! The marker's file name in the target app-data folder.
QString settingsCarryOverMarkerName();

//! The folders of the user-files folder that are copied, and the settings keys of the two that are
//! pointed at the Development folder instead.
QStringList userDataFoldersCarriedOver();
QString scoresFolderSettingsKey();
QString soundFontsFoldersSettingsKey();

//! Top-level entries of the app-data folder that are not carried over: logs, crash dumps, update
//! state, temporary and per-session working files, online-service credentials.
bool isExcludedFromSettingsCarryOver(const QString& topLevelName);

//! Run the carry-over. Safe to call on every start: once the marker says "done" it only reads
//! the marker.
SettingsCarryOverReport carryOverSettings(const SettingsCarryOverLocations& locations);

//! The real locations for this build, from QCoreApplication's names (set them first). The source
//! is the folder of the same kind for the application name `developmentAppName`. Returns empty
//! locations when they cannot be derived safely.
SettingsCarryOverLocations developmentToStableLocations(const QString& developmentAppName);
}
