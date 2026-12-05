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
#include "fontdawsettingscarryover.h"

#include <filesystem>
#include <system_error>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>

using namespace mu::app;

namespace {
const QString MARKER_NAME = QStringLiteral(".fontdaw-settings-carryover");
const QString LOCK_NAME = QStringLiteral(".fontdaw-settings-carryover.lock");
//! Name prefix of the carry-over's own temporary files (copied, then put in place)
const QString PARTIAL_PREFIX = QStringLiteral(".fontdaw-carryover-partial-");
int s_partialCounter = 0;

std::filesystem::path toFilesystemPath(const QString& path)
{
#ifdef Q_OS_WIN
    return std::filesystem::path(QDir::toNativeSeparators(path).toStdWString());
#else
    // The same bytes the other Qt file calls use (decomposed on macOS)
    return std::filesystem::path(QFile::encodeName(path).toStdString());
#endif
}

// Removes one of the carry-over's own temporary files. A copy keeps a read-only source's attribute
// (Windows: CopyFile), so if the plain remove fails, the file is made writable for the remove and
// the permissions are given back to `linkedTo`, the hard link that shares them, if any.
bool removeOwnTemporary(const QString& tmp, const QString& linkedTo = QString())
{
    if (QFile::remove(tmp)) {
        return true;
    }
    // Never touch permissions through a link: they would change the file it points to
    if (QFileInfo(tmp).isSymLink()) {
        return false;
    }
#ifdef Q_OS_WIN
    // Only Windows refuses to delete a read-only file; on POSIX, unlink doesn't depend on the file's
    // mode, and changing it would drop setuid, setgid and sticky bits.
    const QFileDevice::Permissions perms = QFile::permissions(tmp);
    if (!QFile::setPermissions(tmp, perms | QFileDevice::WriteOwner | QFileDevice::WriteUser)) {
        return false;
    }
    const bool removed = QFile::remove(tmp);
    if (!removed) {
        QFile::setPermissions(tmp, perms);
    } else if (!linkedTo.isEmpty()) {
        QFile::setPermissions(linkedTo, perms);
    }
    return removed;
#else
    Q_UNUSED(linkedTo);
    return false;
#endif
}

const QByteArray MARKER_STARTED = "started";
const QByteArray MARKER_DONE = "done";

// The user-files folder (GlobalConfiguration::userDataPath()): what is copied, and the folder
// settings that point at the Development folder instead (owner's option A, 3 December 2026).
const QStringList USER_DATA_FOLDERS = {
    QStringLiteral("Templates"),
    QStringLiteral("Styles"),
    QStringLiteral("Plugins"),
    QStringLiteral("Keyswitch Maps"),
};
const QString SCORES_FOLDER = QStringLiteral("Scores");
const QString SOUNDFONTS_FOLDER = QStringLiteral("SoundFonts");
// The keys and the list format of src/project/internal/projectconfiguration.cpp (USER_PROJECTS_PATH)
// and muse/framework/audio/main/internal/audioconfiguration.cpp (USER_SOUNDFONTS_PATHS, io::pathsToString)
const QString SCORES_KEY = QStringLiteral("application/paths/myScores");
const QString SOUNDFONTS_KEY = QStringLiteral("application/paths/mySoundfonts");
const QString PATHS_DELIMITER = QStringLiteral(";");

//! Deeper than anything the app writes; a guard, not a limit anyone should reach.
constexpr int MAX_DEPTH = 16;

QByteArray readMarkerState(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return QByteArray();
    }
    return f.readLine(64).trimmed();
}

bool writeMarker(const QString& path, const QByteArray& state, const QString& sourceDir, QStringList& warnings)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        warnings << QStringLiteral("cannot write the marker %1: %2").arg(path, f.errorString());
        return false;
    }
    f.write(state + "\n");
    f.write("from: " + sourceDir.toUtf8() + "\n");
    f.write("at: " + QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toUtf8() + "\n");
    if (!f.commit()) {
        warnings << QStringLiteral("cannot write the marker %1: %2").arg(path, f.errorString());
        return false;
    }
    return true;
}

QFileInfoList listEntries(const QString& dirPath)
{
    QDir dir(dirPath);
    // System: list sockets and devices too, so they are reported as skipped rather than unseen.
    return dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
}

bool isLink(const QFileInfo& fi)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
    return fi.isSymLink() || fi.isJunction() || fi.isShortcut();
#else
    return fi.isSymLink();
#endif
}

bool targetDirInUse(const QString& targetDir)
{
    for (const QFileInfo& fi : listEntries(targetDir)) {
        if (fi.fileName() != MARKER_NAME && fi.fileName() != LOCK_NAME) {
            return true;
        }
    }
    return false;
}

// The application's own keys: on macOS the settings domain is the bundle ID, so Cocoa can store its
// own keys there (window frames, open/save panel state) before or without the app writing anything.
bool hasAppKeys(QSettings* s)
{
    if (!s) {
        return false;
    }
    for (const QString& key : s->allKeys()) {
        if (!isSystemSettingsKey(key)) {
            return true;
        }
    }
    return false;
}

std::unique_ptr<QSettings> open(const std::function<std::unique_ptr<QSettings>()>& f)
{
    std::unique_ptr<QSettings> s = f ? f() : nullptr;
    if (s) {
        // Only the application's own keys, never the system's global defaults (macOS).
        s->setFallbacksEnabled(false);
    }
    return s;
}

void copySettings(QSettings* source, QSettings* target, SettingsCarryOverReport& report)
{
    if (!source || !target) {
        return;
    }
    if (source->status() != QSettings::NoError) {
        report.warnings << QStringLiteral("cannot read the Development settings %1").arg(source->fileName());
        return;
    }

    const QStringList keys = source->allKeys();
    for (const QString& key : keys) {
        if (isSystemSettingsKey(key)) {
            continue; // Cocoa's own state belongs to the Development app
        }
        if (target->contains(key)) {
            ++report.settingsKeysKept;
            continue;
        }
        target->setValue(key, source->value(key));
        ++report.settingsKeysCopied;
    }

    target->sync();
    if (target->status() != QSettings::NoError) {
        report.warnings << QStringLiteral("cannot write the settings %1").arg(target->fileName());
    }
}

// sourceDir and targetDir are built only from the two root folders and entry names from the
// directory listing. Links are never followed, so nothing outside the source folder is read.
void copyTree(const QString& sourceDir, const QString& targetDir, const QString& relDir, int depth,
              SettingsCarryOverReport& report)
{
    if (depth > MAX_DEPTH) {
        report.skipped << relDir + QStringLiteral(" (too deep)");
        return;
    }

    // Temporary files an interrupted earlier run left here (the name is reserved for the carry-over)
    for (const QFileInfo& left : listEntries(targetDir)) {
        if (left.fileName().startsWith(PARTIAL_PREFIX) && !left.isDir() && !removeOwnTemporary(left.filePath())) {
            report.warnings << QStringLiteral("cannot remove the temporary file %1").arg(left.filePath());
        }
    }

    for (const QFileInfo& fi : listEntries(sourceDir)) {
        const QString name = fi.fileName();
        const QString rel = relDir.isEmpty() ? name : relDir + u'/' + name;
        if (name.startsWith(PARTIAL_PREFIX)) {
            continue;
        }

        if (depth == 0 && isExcludedFromSettingsCarryOver(name)) {
            report.skipped << rel;
            continue;
        }
        if (isLink(fi)) {
            report.skipped << rel + QStringLiteral(" (link)");
            continue;
        }

        const QString src = sourceDir + u'/' + name;
        const QString dst = targetDir + u'/' + name;
        const QFileInfo dstInfo(dst);

        if (fi.isDir()) {
            bool readable = fi.isReadable();
#ifndef Q_OS_WIN
            readable = readable && fi.isExecutable(); // a folder must be searchable to be listed
#endif
            if (!readable) {
                report.warnings << QStringLiteral("cannot read the folder %1").arg(rel);
                continue;
            }
            if (dstInfo.exists() || dstInfo.isSymLink()) {
                if (!dstInfo.isDir() || isLink(dstInfo)) {
                    report.warnings << QStringLiteral("not a folder in the stable place, not copied: %1").arg(rel);
                    continue;
                }
            } else if (!QDir().mkdir(dst)) {
                report.warnings << QStringLiteral("cannot create the folder %1").arg(dst);
                continue;
            }
            copyTree(src, dst, rel, depth + 1, report);
            continue;
        }

        if (!fi.isFile()) {
            report.skipped << rel + QStringLiteral(" (not a regular file)");
            continue;
        }

        if (dstInfo.exists() || dstInfo.isSymLink()) {
            ++report.filesKept;
            continue;
        }

        // Copy under a name of our own in the same folder (no part of the original name, so long names
        // and extensions don't matter), then put it in place without replacing anything.
        const QString tmp = targetDir + u'/' + PARTIAL_PREFIX
                            + QString::number(QCoreApplication::applicationPid()) + u'-'
                            + QString::number(++s_partialCounter);
        if (QFileInfo::exists(tmp) || QFileInfo(tmp).isSymLink()) {
            removeOwnTemporary(tmp); // ours: the prefix is reserved for the carry-over
        }
        QFile in(src);
        if (!in.copy(tmp)) {
            report.warnings << QStringLiteral("cannot copy %1: %2").arg(rel, in.errorString());
            if (QFileInfo::exists(tmp) && !removeOwnTemporary(tmp)) {
                report.warnings << QStringLiteral("cannot remove the temporary file %1").arg(tmp);
            }
            continue;
        }
        bool temporaryLeft = false;
        const PlaceResult placed = placeWithoutReplacing(tmp, dst, &temporaryLeft);
        if (temporaryLeft) {
            report.warnings << QStringLiteral("cannot remove the temporary file %1").arg(tmp);
        }
        switch (placed) {
        case PlaceResult::Placed:
            break;
        case PlaceResult::TargetExists:
            ++report.filesKept; // appeared meanwhile (another instance); never replaced
            continue;
        case PlaceResult::Failed:
            report.warnings << QStringLiteral("cannot copy %1: the copy could not be put in place").arg(rel);
            continue;
        }
        ++report.filesCopied;
    }
}

bool isUsableDir(const QFileInfo& fi)
{
    return fi.isDir() && !isLink(fi);
}

// Copies the user's own folders from the Development user-files folder (no overwrite, no links),
// and points the Scores and SoundFonts settings at the Development folders when the user has not set
// them, so that scores and SoundFonts stay where they are and nothing large is duplicated.
void carryOverUserData(const QString& sourceDir, const QString& targetDir, QSettings* target,
                       SettingsCarryOverReport& report)
{
    if (sourceDir.isEmpty() || targetDir.isEmpty() || sourceDir == targetDir) {
        return;
    }
    const QFileInfo sourceInfo(sourceDir);
    if (!sourceInfo.exists()) {
        return;
    }
    if (!isUsableDir(sourceInfo)) {
        report.skipped << sourceDir + QStringLiteral(" (link or not a folder, not followed)");
        return;
    }

    for (const QString& name : USER_DATA_FOLDERS) {
        const QString src = sourceDir + u'/' + name;
        const QFileInfo srcInfo(src);
        if (!srcInfo.exists()) {
            continue;
        }
        const QString rel = QStringLiteral("Documents/") + name;
        if (!isUsableDir(srcInfo)) {
            report.skipped << rel + QStringLiteral(" (link or not a folder)");
            continue;
        }
        const QString dst = targetDir + u'/' + name;
        const QFileInfo dstInfo(dst);
        if (dstInfo.exists() || dstInfo.isSymLink()) {
            if (!isUsableDir(dstInfo)) {
                report.warnings << QStringLiteral("not a folder in the stable place, not copied: %1").arg(rel);
                continue;
            }
        } else if (!QDir().mkpath(dst)) {
            report.warnings << QStringLiteral("cannot create the folder %1").arg(dst);
            continue;
        }
        const int before = report.filesCopied;
        // depth 1: the app-data exclusions apply to the app-data folder's top level only
        copyTree(src, dst, rel, 1, report);
        report.userFilesCopied += report.filesCopied - before;
        report.filesCopied = before;
    }

    if (!target) {
        return;
    }

    const QString scores = sourceDir + u'/' + SCORES_FOLDER;
    if (!target->contains(SCORES_KEY) && isUsableDir(QFileInfo(scores))) {
        target->setValue(SCORES_KEY, scores);
        report.pointedToDevelopment << SCORES_FOLDER;
    }

    const QString soundFonts = sourceDir + u'/' + SOUNDFONTS_FOLDER;
    if (!target->contains(SOUNDFONTS_KEY) && isUsableDir(QFileInfo(soundFonts))) {
        // The stable default first (new SoundFonts go there), then the Development folder
        target->setValue(SOUNDFONTS_KEY, targetDir + u'/' + SOUNDFONTS_FOLDER + PATHS_DELIMITER + soundFonts);
        report.pointedToDevelopment << SOUNDFONTS_FOLDER;
    }

    target->sync();
    if (target->status() != QSettings::NoError) {
        report.warnings << QStringLiteral("cannot write the settings %1").arg(target->fileName());
    }
}
}

QString SettingsCarryOverReport::outcomeName() const
{
    switch (outcome) {
    case Outcome::NotApplicable: return QStringLiteral("not applicable");
    case Outcome::AlreadyDone: return QStringLiteral("already done");
    case Outcome::TargetInUse: return QStringLiteral("stable folders already in use, nothing copied");
    case Outcome::NothingToCopy: return QStringLiteral("no Development settings found");
    case Outcome::Busy: return QStringLiteral("another instance is copying");
    case Outcome::Copied: return QStringLiteral("copied");
    }
    return QString();
}

QStringList mu::app::userDataFoldersCarriedOver()
{
    return USER_DATA_FOLDERS;
}

QString mu::app::scoresFolderSettingsKey()
{
    return SCORES_KEY;
}

QString mu::app::soundFontsFoldersSettingsKey()
{
    return SOUNDFONTS_KEY;
}

bool mu::app::isSystemSettingsKey(const QString& key)
{
    // QSettings' native format on macOS reports "com.apple.foo" as "com/apple/foo"
    return key.startsWith(QStringLiteral("NS")) || key.startsWith(QStringLiteral("Apple"))
           || key.startsWith(QStringLiteral("com.apple")) || key.startsWith(QStringLiteral("com/apple"));
}

PlaceResult mu::app::placeWithoutReplacing(const QString& tmp, const QString& dst, bool* temporaryLeft)
{
    const auto dropTemporary = [&tmp, temporaryLeft](const QString& linkedTo) {
        const bool removed = removeOwnTemporary(tmp, linkedTo);
        if (temporaryLeft) {
            *temporaryLeft = !removed;
        }
    };

    // A hard link is created only if the target does not exist (atomic, every platform), then the
    // temporary name is removed: strictly no replacing, also if the target appears at the last moment.
    std::error_code ec;
    std::filesystem::create_hard_link(toFilesystemPath(tmp), toFilesystemPath(dst), ec);
    if (!ec) {
        dropTemporary(dst);
        return PlaceResult::Placed;
    }

    const auto targetThere = [&dst]() {
        const QFileInfo fi(dst);
        return fi.exists() || fi.isSymLink();
    };
    if (ec == std::errc::file_exists || targetThere()) {
        dropTemporary(QString());
        return PlaceResult::TargetExists;
    }

    // No hard links here (e.g. FAT or exFAT, some network shares; on Windows also paths longer than
    // MAX_PATH, which std::filesystem gets without the \\?\ prefix): QFile::rename refuses an existing
    // target; only if the target appears between its own check and the rename can it be replaced.
    if (QFile::rename(tmp, dst)) {
        return PlaceResult::Placed;
    }
    dropTemporary(QString());
    return targetThere() ? PlaceResult::TargetExists : PlaceResult::Failed;
}

QString mu::app::settingsCarryOverMarkerName()
{
    return MARKER_NAME;
}

bool mu::app::isExcludedFromSettingsCarryOver(const QString& name)
{
    static const QStringList EXACT = {
        MARKER_NAME,
        LOCK_NAME,
        QStringLiteral("logs"),                             // log files and crash dumps
        QStringLiteral("update"),                           // downloaded updates
        QStringLiteral("update_request_history.json"),
        QStringLiteral("audio_plugins_loading"),            // crash guard of a plug-in scan in progress
        QStringLiteral("audio_sessions"),                   // working folders of open projects (FD-029)
        QStringLiteral("session"),                          // which projects were open at the last quit
        QStringLiteral("cloud_scores"),                     // online service, not used by FontDaw
    };
    if (EXACT.contains(name)) {
        return true;
    }
    return name.startsWith(QStringLiteral("new_project"))   // temporary new-score file
           || name.startsWith(QStringLiteral("audioFile_")) // temporary audio export
           || name.endsWith(QStringLiteral("_cred.dat"));   // online-service credentials
}

SettingsCarryOverReport mu::app::carryOverSettings(const SettingsCarryOverLocations& loc)
{
    SettingsCarryOverReport report;

    if (loc.sourceAppDataDir.isEmpty() || loc.targetAppDataDir.isEmpty()
        || QDir::cleanPath(loc.sourceAppDataDir) == QDir::cleanPath(loc.targetAppDataDir)) {
        return report;
    }

    const QString sourceDir = QDir::cleanPath(loc.sourceAppDataDir);
    const QString targetDir = QDir::cleanPath(loc.targetAppDataDir);
    const QString markerPath = targetDir + u'/' + MARKER_NAME;

    // Cheap path for every later start: read the marker, touch nothing else.
    if (readMarkerState(markerPath) == MARKER_DONE) {
        report.outcome = SettingsCarryOverReport::Outcome::AlreadyDone;
        return report;
    }

    const bool targetExisted = QFileInfo(targetDir).isDir();
    if (!QDir().mkpath(targetDir)) {
        report.outcome = SettingsCarryOverReport::Outcome::NotApplicable;
        report.warnings << QStringLiteral("cannot create %1").arg(targetDir);
        return report;
    }

    // Two instances started at once: one copies, the other starts without waiting long.
    QLockFile lock(targetDir + u'/' + LOCK_NAME);
    lock.setStaleLockTime(60 * 1000);
    if (!lock.tryLock(3000)) {
        report.outcome = SettingsCarryOverReport::Outcome::Busy;
        return report;
    }

    const QByteArray state = readMarkerState(markerPath);
    if (state == MARKER_DONE) {
        report.outcome = SettingsCarryOverReport::Outcome::AlreadyDone;
        return report;
    }
    const bool resuming = state == MARKER_STARTED; // an earlier start was interrupted mid-copy

    std::unique_ptr<QSettings> source = open(loc.openSourceSettings);
    std::unique_ptr<QSettings> target = open(loc.openTargetSettings);

    if (!resuming && ((targetExisted && targetDirInUse(targetDir)) || hasAppKeys(target.get()))) {
        // The stable build has been used already (e.g. it ran before this carry-over existed):
        // copying now would mix in settings the user may have moved away from.
        writeMarker(markerPath, MARKER_DONE, sourceDir, report.warnings);
        report.outcome = SettingsCarryOverReport::Outcome::TargetInUse;
        return report;
    }

    const QFileInfo sourceInfo(sourceDir);
    const bool sourceDirUsable = sourceInfo.isDir() && !isLink(sourceInfo);
    const bool sourceSettingsExist = source && (source->status() != QSettings::NoError || hasAppKeys(source.get()));
    const bool sourceUserDataExists = !loc.sourceUserDataDir.isEmpty() && QFileInfo::exists(loc.sourceUserDataDir);
    if (!sourceDirUsable && !sourceSettingsExist && !sourceUserDataExists) {
        // Also recorded, so that a Development build installed later is not copied over a stable
        // setup that is in use by then.
        writeMarker(markerPath, MARKER_DONE, sourceDir, report.warnings);
        report.outcome = SettingsCarryOverReport::Outcome::NothingToCopy;
        return report;
    }

    writeMarker(markerPath, MARKER_STARTED, sourceDir, report.warnings);
    report.outcome = SettingsCarryOverReport::Outcome::Copied;

    copySettings(source.get(), target.get(), report);

    if (sourceDirUsable) {
        if (!QFileInfo(sourceDir).isReadable()) {
            report.warnings << QStringLiteral("cannot read %1").arg(sourceDir);
        } else {
            copyTree(sourceDir, targetDir, QString(), 0, report);
        }
    } else if (sourceInfo.exists()) {
        report.skipped << sourceDir + QStringLiteral(" (link, not followed)");
    }

    // After the settings: a folder setting the user chose in the Development build is kept
    carryOverUserData(QDir::cleanPath(loc.sourceUserDataDir), QDir::cleanPath(loc.targetUserDataDir),
                      target.get(), report);

    // Done even when something failed: a retry on every start could bring back files the user
    // has deleted from the stable folder since. The failures are in the log.
    writeMarker(markerPath, MARKER_DONE, sourceDir, report.warnings);
    return report;
}

SettingsCarryOverLocations mu::app::developmentToStableLocations(const QString& developmentAppName)
{
    SettingsCarryOverLocations loc;

    const QString appName = QCoreApplication::applicationName();
    if (appName.isEmpty() || developmentAppName.isEmpty() || appName == developmentAppName
        || developmentAppName.contains(u'/') || developmentAppName.contains(u'\\')) {
        return loc;
    }

    // <base>/<organisation>/<application> on Linux, macOS and Windows
    const QString target = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
    const QFileInfo targetInfo(target);
    if (target.isEmpty() || targetInfo.fileName() != appName) {
        return loc;
    }

    loc.targetAppDataDir = target;
    loc.sourceAppDataDir = targetInfo.path() + u'/' + developmentAppName;

    // As GlobalConfiguration::userDataPath(): <Documents>/<application name>
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (!documents.isEmpty()) {
        loc.targetUserDataDir = QDir::cleanPath(documents + u'/' + appName);
        loc.sourceUserDataDir = QDir::cleanPath(documents + u'/' + developmentAppName);
    }

    // The same QSettings the framework opens (muse/framework/global/settings.cpp): INI files
    // except on macOS, where the native preferences use the organisation domain.
#ifdef Q_OS_MAC
    const QSettings::Format format = QSettings::NativeFormat;
    const QString organisation = QCoreApplication::organizationDomain();
#else
    const QSettings::Format format = QSettings::IniFormat;
    const QString organisation = QCoreApplication::organizationName();
#endif

    loc.openSourceSettings = [format, organisation, developmentAppName]() {
        return std::make_unique<QSettings>(format, QSettings::UserScope, organisation, developmentAppName);
    };
    loc.openTargetSettings = [format, organisation, appName]() {
        return std::make_unique<QSettings>(format, QSettings::UserScope, organisation, appName);
    };

    return loc;
}
