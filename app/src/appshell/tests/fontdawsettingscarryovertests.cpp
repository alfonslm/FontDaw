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

#include <gtest/gtest.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

#include "app/internal/fontdawsettingscarryover.h"

// FD-241: the one-time carry-over of the Development build's settings and app data to a stable
// build. Every test works in its own temporary folder; nothing touches the real home folder.
namespace mu::app {
using Outcome = SettingsCarryOverReport::Outcome;

namespace {
//! Gives a path its permissions back when the test ends, so that QTemporaryDir can clean up.
struct PermissionGuard {
    QString path;
    ~PermissionGuard()
    {
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }
};
}

class FontDaw_SettingsCarryOverTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_TRUE(m_tmp.isValid());
    }

    QString sourceDir() const { return m_tmp.path() + QStringLiteral("/source"); }
    QString targetDir() const { return m_tmp.path() + QStringLiteral("/target"); }
    QString sourceIni() const { return m_tmp.path() + QStringLiteral("/source.ini"); }
    QString targetIni() const { return m_tmp.path() + QStringLiteral("/target.ini"); }
    QString outsideDir() const { return m_tmp.path() + QStringLiteral("/outside"); }
    QString markerPath() const { return targetDir() + u'/' + settingsCarryOverMarkerName(); }
    QString docsSource() const { return m_tmp.path() + QStringLiteral("/Documents/FontDawDevelopment"); }
    QString docsTarget() const { return m_tmp.path() + QStringLiteral("/Documents/FontDaw"); }

    SettingsCarryOverLocations locations() const
    {
        SettingsCarryOverLocations loc;
        loc.sourceAppDataDir = sourceDir();
        loc.targetAppDataDir = targetDir();
        loc.sourceUserDataDir = docsSource();
        loc.targetUserDataDir = docsTarget();
        const QString src = sourceIni();
        const QString dst = targetIni();
        loc.openSourceSettings = [src]() {
            return std::make_unique<QSettings>(src, QSettings::IniFormat);
        };
        loc.openTargetSettings = [dst]() {
            return std::make_unique<QSettings>(dst, QSettings::IniFormat);
        };
        return loc;
    }

    static void writeFile(const QString& path, const QByteArray& content)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write(content);
    }

    static QByteArray readFile(const QString& path)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            return QByteArray();
        }
        return f.readAll();
    }

    static void setKey(const QString& iniPath, const QString& key, const QString& value)
    {
        QSettings s(iniPath, QSettings::IniFormat);
        s.setValue(key, value);
        s.sync();
    }

    static QString key(const QString& iniPath, const QString& key)
    {
        QSettings s(iniPath, QSettings::IniFormat);
        return s.value(key).toString();
    }

    //! The first line of the marker: "started" or "done"; empty when there is no marker.
    QByteArray markerState() const
    {
        return readFile(markerPath()).split('\n').value(0).trimmed();
    }

    QTemporaryDir m_tmp;
};

TEST_F(FontDaw_SettingsCarryOverTests, Fresh_CopiesSettingsAndFiles)
{
    setKey(sourceIni(), QStringLiteral("ui/theme"), QStringLiteral("dark"));
    setKey(sourceIni(), QStringLiteral("application/paths/myScores"), QStringLiteral("/x"));
    writeFile(sourceDir() + "/shortcuts.xml", "<shortcuts/>");
    writeFile(sourceDir() + "/workspaces/Mine.workspace", "workspace data");
    writeFile(sourceDir() + "/known_audio_plugins.json", "{\"a\":1}");
    writeFile(sourceDir() + "/recent_files.json", "[\"x.mscz\"]");

    ASSERT_FALSE(QFileInfo::exists(targetDir()));
    ASSERT_FALSE(QFileInfo::exists(targetIni()));

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(report.settingsKeysCopied, 2);
    EXPECT_EQ(report.filesCopied, 4);
    EXPECT_TRUE(report.warnings.isEmpty());

    EXPECT_EQ(key(targetIni(), QStringLiteral("ui/theme")), QStringLiteral("dark"));
    EXPECT_EQ(key(targetIni(), QStringLiteral("application/paths/myScores")), QStringLiteral("/x"));

    EXPECT_EQ(readFile(targetDir() + "/shortcuts.xml"), QByteArray("<shortcuts/>"));
    EXPECT_EQ(readFile(targetDir() + "/workspaces/Mine.workspace"), QByteArray("workspace data"));
    EXPECT_EQ(readFile(targetDir() + "/known_audio_plugins.json"), QByteArray("{\"a\":1}"));
    EXPECT_EQ(readFile(targetDir() + "/recent_files.json"), QByteArray("[\"x.mscz\"]"));

    EXPECT_TRUE(QFileInfo::exists(markerPath()));
    EXPECT_EQ(markerState(), QByteArray("done"));

    // the source is only read
    EXPECT_EQ(readFile(sourceDir() + "/shortcuts.xml"), QByteArray("<shortcuts/>"));
    EXPECT_EQ(readFile(sourceDir() + "/workspaces/Mine.workspace"), QByteArray("workspace data"));
    EXPECT_EQ(readFile(sourceDir() + "/known_audio_plugins.json"), QByteArray("{\"a\":1}"));
    EXPECT_EQ(readFile(sourceDir() + "/recent_files.json"), QByteArray("[\"x.mscz\"]"));
    EXPECT_EQ(key(sourceIni(), QStringLiteral("ui/theme")), QStringLiteral("dark"));
}

TEST_F(FontDaw_SettingsCarryOverTests, ExcludedEntries_AreNotCopied)
{
    const QStringList excludedFiles = {
        "logs/a.log", "update/x", "session/session.json", "audio_sessions/s1/a.wav",
        "audio_plugins_loading/x.loading", "cloud_scores/a", "musescorecom_cred.dat",
        "new_project.mscz", "audioFile_ab12.mp3",
    };
    const QStringList excludedTopLevel = {
        "logs", "update", "session", "audio_sessions", "audio_plugins_loading", "cloud_scores",
        "musescorecom_cred.dat", "new_project.mscz", "audioFile_ab12.mp3",
    };
    for (const QString& f : excludedFiles) {
        writeFile(sourceDir() + u'/' + f, "x");
    }
    writeFile(sourceDir() + "/shortcuts.xml", "<shortcuts/>");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(report.filesCopied, 1);
    EXPECT_EQ(readFile(targetDir() + "/shortcuts.xml"), QByteArray("<shortcuts/>"));

    for (const QString& name : excludedTopLevel) {
        EXPECT_FALSE(QFileInfo::exists(targetDir() + u'/' + name)) << qPrintable(name);
        EXPECT_TRUE(report.skipped.contains(name)) << qPrintable(name);
    }
}

TEST_F(FontDaw_SettingsCarryOverTests, IsExcluded_Names)
{
    const QStringList excluded = {
        "logs", "update", "session", "audio_sessions", "audio_plugins_loading", "cloud_scores",
        "musescorecom_cred.dat", "new_project.mscz", "audioFile_ab12.mp3",
    };
    for (const QString& name : excluded) {
        EXPECT_TRUE(isExcludedFromSettingsCarryOver(name)) << qPrintable(name);
    }

    EXPECT_FALSE(isExcludedFromSettingsCarryOver(QStringLiteral("workspaces")));
    EXPECT_FALSE(isExcludedFromSettingsCarryOver(QStringLiteral("shortcuts.xml")));
    EXPECT_FALSE(isExcludedFromSettingsCarryOver(QStringLiteral("keysigs")));
}

TEST_F(FontDaw_SettingsCarryOverTests, AlreadyMigrated_SecondRunChangesNothing)
{
    setKey(sourceIni(), QStringLiteral("ui/theme"), QStringLiteral("dark"));
    writeFile(sourceDir() + "/shortcuts.xml", "original");
    writeFile(sourceDir() + "/workspaces/Mine.workspace", "workspace data");

    EXPECT_EQ(carryOverSettings(locations()).outcome, Outcome::Copied);

    // the user changes things in the stable build afterwards
    writeFile(targetDir() + "/shortcuts.xml", "changed by the user");
    setKey(targetIni(), QStringLiteral("ui/theme"), QStringLiteral("light"));
    ASSERT_TRUE(QFile::remove(targetDir() + "/workspaces/Mine.workspace"));

    const SettingsCarryOverReport second = carryOverSettings(locations());

    EXPECT_EQ(second.outcome, Outcome::AlreadyDone);
    EXPECT_EQ(second.filesCopied, 0);
    EXPECT_EQ(second.settingsKeysCopied, 0);
    EXPECT_EQ(readFile(targetDir() + "/shortcuts.xml"), QByteArray("changed by the user"));
    EXPECT_EQ(key(targetIni(), QStringLiteral("ui/theme")), QStringLiteral("light"));
    EXPECT_FALSE(QFileInfo::exists(targetDir() + "/workspaces/Mine.workspace"));
}

TEST_F(FontDaw_SettingsCarryOverTests, TargetInUse_FilesInTargetFolder)
{
    setKey(sourceIni(), QStringLiteral("ui/theme"), QStringLiteral("dark"));
    writeFile(sourceDir() + "/shortcuts.xml", "from source");
    writeFile(sourceDir() + "/recent_files.json", "[]");
    writeFile(targetDir() + "/shortcuts.xml", "stable content");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::TargetInUse);
    EXPECT_EQ(report.filesCopied, 0);
    EXPECT_EQ(report.settingsKeysCopied, 0);
    EXPECT_EQ(readFile(targetDir() + "/shortcuts.xml"), QByteArray("stable content"));
    EXPECT_FALSE(QFileInfo::exists(targetDir() + "/recent_files.json"));
    EXPECT_FALSE(QFileInfo::exists(targetIni()));
    EXPECT_EQ(markerState(), QByteArray("done"));
}

TEST_F(FontDaw_SettingsCarryOverTests, TargetInUse_KeysInTargetSettings)
{
    setKey(sourceIni(), QStringLiteral("ui/theme"), QStringLiteral("dark"));
    writeFile(sourceDir() + "/shortcuts.xml", "from source");
    ASSERT_TRUE(QDir().mkpath(targetDir())); // exists, but empty
    setKey(targetIni(), QStringLiteral("ui/font"), QStringLiteral("big"));

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::TargetInUse);
    EXPECT_EQ(report.filesCopied, 0);
    EXPECT_FALSE(QFileInfo::exists(targetDir() + "/shortcuts.xml"));
    EXPECT_EQ(key(targetIni(), QStringLiteral("ui/font")), QStringLiteral("big"));
    EXPECT_TRUE(key(targetIni(), QStringLiteral("ui/theme")).isEmpty());
    EXPECT_EQ(markerState(), QByteArray("done"));
}

TEST_F(FontDaw_SettingsCarryOverTests, Partial_ResumesAndKeepsExisting)
{
    setKey(sourceIni(), QStringLiteral("ui/theme"), QStringLiteral("dark"));
    setKey(sourceIni(), QStringLiteral("ui/font"), QStringLiteral("big"));
    writeFile(sourceDir() + "/shortcuts.xml", "from source");
    writeFile(sourceDir() + "/recent_files.json", "[\"x\"]");
    writeFile(sourceDir() + "/workspaces/Mine.workspace", "workspace data");

    // an earlier start was interrupted
    writeFile(markerPath(), "started\nfrom: x\n");
    writeFile(targetDir() + "/shortcuts.xml", "different, already there");
    writeFile(targetDir() + "/recent_files.json", "[\"x\"]");
    setKey(targetIni(), QStringLiteral("ui/theme"), QStringLiteral("light"));

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_GE(report.filesKept, 1);
    EXPECT_GE(report.settingsKeysKept, 1);
    EXPECT_EQ(report.filesCopied, 1);
    EXPECT_EQ(report.settingsKeysCopied, 1);

    EXPECT_EQ(readFile(targetDir() + "/shortcuts.xml"), QByteArray("different, already there"));
    EXPECT_EQ(readFile(targetDir() + "/workspaces/Mine.workspace"), QByteArray("workspace data"));
    EXPECT_EQ(key(targetIni(), QStringLiteral("ui/theme")), QStringLiteral("light"));
    EXPECT_EQ(key(targetIni(), QStringLiteral("ui/font")), QStringLiteral("big"));
    EXPECT_EQ(markerState(), QByteArray("done"));
}

TEST_F(FontDaw_SettingsCarryOverTests, NothingToCopy_ThenSourceAppearsLater)
{
    ASSERT_FALSE(QFileInfo::exists(sourceDir()));
    ASSERT_FALSE(QFileInfo::exists(sourceIni()));

    const SettingsCarryOverReport first = carryOverSettings(locations());

    EXPECT_EQ(first.outcome, Outcome::NothingToCopy);
    EXPECT_EQ(markerState(), QByteArray("done"));

    // a Development build installed later is not copied over a stable setup in use by then
    writeFile(sourceDir() + "/shortcuts.xml", "from source");
    setKey(sourceIni(), QStringLiteral("ui/theme"), QStringLiteral("dark"));

    const SettingsCarryOverReport second = carryOverSettings(locations());

    EXPECT_EQ(second.outcome, Outcome::AlreadyDone);
    EXPECT_EQ(second.filesCopied, 0);
    EXPECT_EQ(second.settingsKeysCopied, 0);
    EXPECT_FALSE(QFileInfo::exists(targetDir() + "/shortcuts.xml"));
    EXPECT_FALSE(QFileInfo::exists(targetIni()));
}

TEST_F(FontDaw_SettingsCarryOverTests, UnreadableSource_WarnsAndCopiesTheRest)
{
#ifdef Q_OS_WIN
    GTEST_SKIP() << "file permissions work differently on Windows";
#else
    if (geteuid() == 0) {
        GTEST_SKIP() << "root can read everything";
    }

    writeFile(sourceDir() + "/a.xml", "readable");
    writeFile(sourceDir() + "/b.xml", "not readable");
    writeFile(sourceDir() + "/workspaces/Mine.workspace", "hidden");

    PermissionGuard guardB { sourceDir() + "/b.xml" };
    PermissionGuard guardWorkspaces { sourceDir() + "/workspaces" };
    ASSERT_TRUE(QFile::setPermissions(sourceDir() + "/b.xml", QFileDevice::Permissions()));
    ASSERT_TRUE(QFile::setPermissions(sourceDir() + "/workspaces", QFileDevice::Permissions()));

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(readFile(targetDir() + "/a.xml"), QByteArray("readable"));
    EXPECT_FALSE(report.warnings.isEmpty());
    EXPECT_FALSE(QFileInfo::exists(targetDir() + "/b.xml"));
    EXPECT_FALSE(QFileInfo::exists(targetDir() + "/workspaces"));
    EXPECT_EQ(markerState(), QByteArray("done"));
#endif
}

TEST_F(FontDaw_SettingsCarryOverTests, SettingsFileIsAFolder_DoesNotCrash)
{
    // source.ini is a folder instead of a file
    ASSERT_TRUE(QDir().mkpath(sourceIni()));
    writeFile(sourceDir() + "/shortcuts.xml", "from source");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_NE(report.outcome, Outcome::NotApplicable);
    EXPECT_EQ(report.settingsKeysCopied, 0);
    EXPECT_TRUE(QFileInfo::exists(markerPath()));
    EXPECT_EQ(markerState(), QByteArray("done"));
}

TEST_F(FontDaw_SettingsCarryOverTests, SymbolicLinksInSource_AreNotFollowed)
{
#ifdef Q_OS_WIN
    GTEST_SKIP() << "symbolic links need special rights on Windows";
#else
    writeFile(outsideDir() + "/secret.txt", "outside");
    writeFile(m_tmp.path() + "/outside_file.xml", "outside file");
    writeFile(sourceDir() + "/ok.xml", "inside");
    ASSERT_TRUE(QFile::link(outsideDir(), sourceDir() + "/linked"));
    ASSERT_TRUE(QFile::link(m_tmp.path() + "/outside_file.xml", sourceDir() + "/link.xml"));

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(readFile(targetDir() + "/ok.xml"), QByteArray("inside"));
    EXPECT_FALSE(QFileInfo(targetDir() + "/linked").exists());
    EXPECT_FALSE(QFileInfo(targetDir() + "/link.xml").exists());
    EXPECT_TRUE(report.skipped.contains(QStringLiteral("linked (link)")));
    EXPECT_TRUE(report.skipped.contains(QStringLiteral("link.xml (link)")));
#endif
}

TEST_F(FontDaw_SettingsCarryOverTests, SymbolicLinkInTarget_NothingIsWrittenThroughIt)
{
#ifdef Q_OS_WIN
    GTEST_SKIP() << "symbolic links need special rights on Windows";
#else
    ASSERT_TRUE(QDir().mkpath(outsideDir()));
    writeFile(sourceDir() + "/workspaces/Mine.workspace", "workspace data");
    writeFile(markerPath(), "started\n");
    ASSERT_TRUE(QFile::link(outsideDir(), targetDir() + "/workspaces"));

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_TRUE(QDir(outsideDir()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
    EXPECT_FALSE(report.warnings.isEmpty());
    EXPECT_EQ(report.filesCopied, 0);
#endif
}

TEST_F(FontDaw_SettingsCarryOverTests, NeverOverwritesADifferentType)
{
    writeFile(sourceDir() + "/keysigs", "a file in the source");
    writeFile(markerPath(), "started\n");
    writeFile(targetDir() + "/keysigs/inner.txt", "inner");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(report.filesCopied, 0);
    EXPECT_TRUE(report.filesKept >= 1 || !report.warnings.isEmpty());
    EXPECT_TRUE(QFileInfo(targetDir() + "/keysigs").isDir());
    EXPECT_EQ(readFile(targetDir() + "/keysigs/inner.txt"), QByteArray("inner"));
}

TEST_F(FontDaw_SettingsCarryOverTests, NotApplicable_SamePathOrEmptyPaths)
{
    writeFile(sourceDir() + "/shortcuts.xml", "x");

    SettingsCarryOverLocations same = locations();
    same.targetAppDataDir = sourceDir() + u'/';
    SettingsCarryOverReport report = carryOverSettings(same);
    EXPECT_EQ(report.outcome, Outcome::NotApplicable);
    EXPECT_FALSE(QFileInfo::exists(sourceDir() + "/" + settingsCarryOverMarkerName()));
    EXPECT_FALSE(QFileInfo::exists(targetIni()));

    SettingsCarryOverLocations noSource = locations();
    noSource.sourceAppDataDir.clear();
    report = carryOverSettings(noSource);
    EXPECT_EQ(report.outcome, Outcome::NotApplicable);

    SettingsCarryOverLocations noTarget = locations();
    noTarget.targetAppDataDir.clear();
    report = carryOverSettings(noTarget);
    EXPECT_EQ(report.outcome, Outcome::NotApplicable);

    EXPECT_FALSE(QFileInfo::exists(targetDir()));
    EXPECT_FALSE(QFileInfo::exists(targetIni()));
}

TEST_F(FontDaw_SettingsCarryOverTests, UserData_FoldersCopiedScoresAndSoundFontsPointedAt)
{
    writeFile(sourceDir() + "/shortcuts.xml", "<shortcuts/>");
    writeFile(docsSource() + "/Templates/t.mscz", "template");
    writeFile(docsSource() + "/Styles/s.mss", "style");
    writeFile(docsSource() + "/Plugins/p/p.qml", "plugin");
    writeFile(docsSource() + "/Keyswitch Maps/k.json", "{\"k\":1}");
    writeFile(docsSource() + "/Scores/a.mscz", "score");
    writeFile(docsSource() + "/SoundFonts/big.sf2", "soundfont");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_TRUE(report.warnings.isEmpty());
    EXPECT_EQ(report.filesCopied, 1);
    EXPECT_EQ(report.userFilesCopied, 4);

    EXPECT_EQ(readFile(docsTarget() + "/Templates/t.mscz"), QByteArray("template"));
    EXPECT_EQ(readFile(docsTarget() + "/Styles/s.mss"), QByteArray("style"));
    EXPECT_EQ(readFile(docsTarget() + "/Plugins/p/p.qml"), QByteArray("plugin"));
    EXPECT_EQ(readFile(docsTarget() + "/Keyswitch Maps/k.json"), QByteArray("{\"k\":1}"));

    // Scores and SoundFonts stay where they are
    EXPECT_FALSE(QFileInfo::exists(docsTarget() + "/Scores"));
    EXPECT_FALSE(QFileInfo::exists(docsTarget() + "/SoundFonts"));
    EXPECT_EQ(key(targetIni(), scoresFolderSettingsKey()), docsSource() + "/Scores");
    EXPECT_EQ(key(targetIni(), soundFontsFoldersSettingsKey()),
              docsTarget() + "/SoundFonts;" + docsSource() + "/SoundFonts");
    EXPECT_TRUE(report.pointedToDevelopment.contains(QStringLiteral("Scores")));
    EXPECT_TRUE(report.pointedToDevelopment.contains(QStringLiteral("SoundFonts")));

    EXPECT_EQ(markerState(), QByteArray("done"));

    // the source is only read
    EXPECT_EQ(readFile(docsSource() + "/Templates/t.mscz"), QByteArray("template"));
    EXPECT_EQ(readFile(docsSource() + "/Styles/s.mss"), QByteArray("style"));
    EXPECT_EQ(readFile(docsSource() + "/Plugins/p/p.qml"), QByteArray("plugin"));
    EXPECT_EQ(readFile(docsSource() + "/Keyswitch Maps/k.json"), QByteArray("{\"k\":1}"));
    EXPECT_EQ(readFile(docsSource() + "/Scores/a.mscz"), QByteArray("score"));
    EXPECT_EQ(readFile(docsSource() + "/SoundFonts/big.sf2"), QByteArray("soundfont"));
}

TEST_F(FontDaw_SettingsCarryOverTests, UserData_UserChosenFolderSettingsKept)
{
    setKey(sourceIni(), scoresFolderSettingsKey(), QStringLiteral("/my/scores"));
    setKey(sourceIni(), soundFontsFoldersSettingsKey(), QStringLiteral("/my/sf"));
    writeFile(docsSource() + "/Scores/a.mscz", "score");
    writeFile(docsSource() + "/SoundFonts/big.sf2", "soundfont");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(key(targetIni(), scoresFolderSettingsKey()), QStringLiteral("/my/scores"));
    EXPECT_EQ(key(targetIni(), soundFontsFoldersSettingsKey()), QStringLiteral("/my/sf"));
    EXPECT_TRUE(report.pointedToDevelopment.isEmpty());
}

TEST_F(FontDaw_SettingsCarryOverTests, UserData_NoOverwrite)
{
    writeFile(sourceDir() + "/shortcuts.xml", "from source");
    writeFile(docsSource() + "/Templates/t.mscz", "from source");
    writeFile(docsSource() + "/Templates/u.mscz", "other template");
    writeFile(docsSource() + "/Styles/s.mss", "style");

    // an earlier start was interrupted
    writeFile(markerPath(), "started\nfrom: x\n");
    writeFile(docsTarget() + "/Templates/t.mscz", "the user's own");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(report.userFilesCopied, 2);
    EXPECT_GE(report.filesKept, 1);
    EXPECT_EQ(readFile(docsTarget() + "/Templates/t.mscz"), QByteArray("the user's own"));
    EXPECT_EQ(readFile(docsTarget() + "/Templates/u.mscz"), QByteArray("other template"));
    EXPECT_EQ(readFile(docsTarget() + "/Styles/s.mss"), QByteArray("style"));
    EXPECT_EQ(markerState(), QByteArray("done"));
}

TEST_F(FontDaw_SettingsCarryOverTests, UserData_OnlyDocumentsFolderExists)
{
    ASSERT_FALSE(QFileInfo::exists(sourceDir()));
    ASSERT_FALSE(QFileInfo::exists(sourceIni()));
    writeFile(docsSource() + "/Templates/t.mscz", "template");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(report.userFilesCopied, 1);
    EXPECT_EQ(readFile(docsTarget() + "/Templates/t.mscz"), QByteArray("template"));
    EXPECT_EQ(markerState(), QByteArray("done"));
}

TEST_F(FontDaw_SettingsCarryOverTests, UserData_NoScoresOrSoundFontsFolder)
{
    writeFile(docsSource() + "/Styles/s.mss", "style");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(report.userFilesCopied, 1);
    EXPECT_EQ(readFile(docsTarget() + "/Styles/s.mss"), QByteArray("style"));
    EXPECT_TRUE(report.pointedToDevelopment.isEmpty());

    QSettings target(targetIni(), QSettings::IniFormat);
    EXPECT_FALSE(target.contains(scoresFolderSettingsKey()));
    EXPECT_FALSE(target.contains(soundFontsFoldersSettingsKey()));
}

TEST_F(FontDaw_SettingsCarryOverTests, UserData_LinksNotFollowed)
{
#ifdef Q_OS_WIN
    GTEST_SKIP() << "symbolic links need special rights on Windows";
#else
    writeFile(outsideDir() + "/secret.mscz", "outside");
    writeFile(m_tmp.path() + "/outside_file.mss", "outside file");
    writeFile(docsSource() + "/Styles/ok.mss", "inside");
    ASSERT_TRUE(QFile::link(outsideDir(), docsSource() + "/Templates"));
    ASSERT_TRUE(QFile::link(m_tmp.path() + "/outside_file.mss", docsSource() + "/Styles/link.mss"));

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(report.userFilesCopied, 1);
    EXPECT_EQ(readFile(docsTarget() + "/Styles/ok.mss"), QByteArray("inside"));
    EXPECT_FALSE(QFileInfo::exists(docsTarget() + "/Templates"));
    EXPECT_FALSE(QFileInfo::exists(docsTarget() + "/Styles/link.mss"));
    EXPECT_TRUE(report.skipped.contains(QStringLiteral("Documents/Templates (link or not a folder)")));
    EXPECT_TRUE(report.skipped.contains(QStringLiteral("Documents/Styles/link.mss (link)")));
#endif
}

TEST_F(FontDaw_SettingsCarryOverTests, UserData_NotRunWhenTargetInUse)
{
    writeFile(sourceDir() + "/shortcuts.xml", "from source");
    writeFile(targetDir() + "/shortcuts.xml", "stable content");
    writeFile(docsSource() + "/Templates/t.mscz", "template");
    writeFile(docsSource() + "/Scores/a.mscz", "score");
    writeFile(docsSource() + "/SoundFonts/big.sf2", "soundfont");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::TargetInUse);
    EXPECT_EQ(report.userFilesCopied, 0);
    EXPECT_FALSE(QFileInfo::exists(docsTarget()));
    EXPECT_FALSE(QFileInfo::exists(targetIni()));
    EXPECT_TRUE(report.pointedToDevelopment.isEmpty());
    EXPECT_EQ(markerState(), QByteArray("done"));
}

// macOS keeps Cocoa's own keys in the app's settings domain (FD-241, Fable check of #498, S1)
TEST_F(FontDaw_SettingsCarryOverTests, SystemKeysInTarget_DoNotCountAsInUse)
{
    setKey(sourceIni(), QStringLiteral("ui/theme"), QStringLiteral("dark"));
    writeFile(sourceDir() + "/shortcuts.xml", "from source");

    // e.g. after a --user-data-dir run that opened a file dialog
    setKey(targetIni(), QStringLiteral("NSNavLastRootDirectory"), QStringLiteral("/Users/x"));
    setKey(targetIni(), QStringLiteral("NSWindow Frame Main"), QStringLiteral("0 0 800 600"));
    setKey(targetIni(), QStringLiteral("AppleLanguages"), QStringLiteral("en"));
    setKey(targetIni(), QStringLiteral("com.apple.trackpad.scaling"), QStringLiteral("1"));
    setKey(targetIni(), QStringLiteral("com/apple/test"), QStringLiteral("1")); // as macOS reports com.apple.test

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(key(targetIni(), QStringLiteral("ui/theme")), QStringLiteral("dark"));
    EXPECT_EQ(readFile(targetDir() + "/shortcuts.xml"), QByteArray("from source"));
    EXPECT_EQ(markerState(), QByteArray("done"));
}

TEST_F(FontDaw_SettingsCarryOverTests, SystemKeysInSource_AreNotCopied)
{
    setKey(sourceIni(), QStringLiteral("ui/theme"), QStringLiteral("dark"));
    setKey(sourceIni(), QStringLiteral("NSWindow Frame Main"), QStringLiteral("0 0 800 600"));
    setKey(sourceIni(), QStringLiteral("AppleLanguages"), QStringLiteral("en"));

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(report.settingsKeysCopied, 1);
    QSettings target(targetIni(), QSettings::IniFormat);
    EXPECT_TRUE(target.contains(QStringLiteral("ui/theme")));
    EXPECT_FALSE(target.contains(QStringLiteral("NSWindow Frame Main")));
    EXPECT_FALSE(target.contains(QStringLiteral("AppleLanguages")));
}

TEST_F(FontDaw_SettingsCarryOverTests, IsSystemSettingsKey_Names)
{
    EXPECT_TRUE(isSystemSettingsKey(QStringLiteral("NSNavLastRootDirectory")));
    EXPECT_TRUE(isSystemSettingsKey(QStringLiteral("AppleLanguages")));
    EXPECT_TRUE(isSystemSettingsKey(QStringLiteral("com.apple.trackpad.scaling")));
    EXPECT_TRUE(isSystemSettingsKey(QStringLiteral("com/apple/trackpad/scaling"))); // macOS native format
    EXPECT_FALSE(isSystemSettingsKey(QStringLiteral("ui/application/currentThemeCode")));
    EXPECT_FALSE(isSystemSettingsKey(QStringLiteral("application/paths/myScores")));
    EXPECT_FALSE(isSystemSettingsKey(QStringLiteral("shortcuts/currentPreset")));
}

// Copies go through a temporary name and a rename (FD-241, review of #514)
TEST_F(FontDaw_SettingsCarryOverTests, NoTemporaryFilesLeftAfterCopy)
{
    writeFile(sourceDir() + "/shortcuts.xml", "a");
    writeFile(sourceDir() + "/workspaces/Mine.workspace", "b");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(report.filesCopied, 2);
    for (const QString& dir : { targetDir(), targetDir() + "/workspaces" }) {
        for (const QString& name : QDir(dir).entryList(QDir::Files | QDir::Hidden)) {
            EXPECT_FALSE(name.startsWith(QStringLiteral(".fontdaw-carryover-partial-"))) << name.toStdString();
        }
    }
}

TEST_F(FontDaw_SettingsCarryOverTests, LeftoverTemporaryFiles_AreRemovedOnResume)
{
    writeFile(sourceDir() + "/workspaces/Mine.workspace", "complete");
    // an interrupted earlier start left the marker and a half-written temporary file
    writeFile(markerPath(), "started\n");
    writeFile(targetDir() + "/workspaces/.fontdaw-carryover-partial-1234-Mine.workspace", "half");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_EQ(readFile(targetDir() + "/workspaces/Mine.workspace"), QByteArray("complete"));
    EXPECT_FALSE(QFileInfo::exists(targetDir() + "/workspaces/.fontdaw-carryover-partial-1234-Mine.workspace"));
    EXPECT_EQ(markerState(), QByteArray("done"));
}

// Fable check of #514: temporary names without the original name; strictly no replacing (FD-241)
TEST_F(FontDaw_SettingsCarryOverTests, LongFileName_IsCopied)
{
    const QString longName = QString(240, u'a') + QStringLiteral(".xml");
    writeFile(sourceDir() + "/" + longName, "long");

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_TRUE(report.warnings.isEmpty());
    EXPECT_EQ(readFile(targetDir() + "/" + longName), QByteArray("long"));
}

TEST_F(FontDaw_SettingsCarryOverTests, PlaceWithoutReplacing_KeepsExistingTarget)
{
    writeFile(targetDir() + "/tmp-copy", "new");
    writeFile(targetDir() + "/file.xml", "already there");

    EXPECT_EQ(placeWithoutReplacing(targetDir() + "/tmp-copy", targetDir() + "/file.xml"), PlaceResult::TargetExists);
    EXPECT_EQ(readFile(targetDir() + "/file.xml"), QByteArray("already there"));
    EXPECT_FALSE(QFileInfo::exists(targetDir() + "/tmp-copy"));
}

TEST_F(FontDaw_SettingsCarryOverTests, PlaceWithoutReplacing_PlacesWhenFree)
{
    writeFile(targetDir() + "/tmp-copy", "new");

    EXPECT_EQ(placeWithoutReplacing(targetDir() + "/tmp-copy", targetDir() + "/file.xml"), PlaceResult::Placed);
    EXPECT_EQ(readFile(targetDir() + "/file.xml"), QByteArray("new"));
    EXPECT_FALSE(QFileInfo::exists(targetDir() + "/tmp-copy"));
}

// Fable check of #515 (FD-241)
TEST_F(FontDaw_SettingsCarryOverTests, ReadOnlySourceFile_IsCopiedWithoutLeftovers)
{
    writeFile(sourceDir() + "/workspaces/Mine.workspace", "read only");
    const QString src = sourceDir() + "/workspaces/Mine.workspace";
    PermissionGuard guard { src };
    ASSERT_TRUE(QFile::setPermissions(src, QFileDevice::ReadOwner | QFileDevice::ReadUser));

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_TRUE(report.warnings.isEmpty()) << report.warnings.join(QStringLiteral("; ")).toStdString();
    EXPECT_EQ(readFile(targetDir() + "/workspaces/Mine.workspace"), QByteArray("read only"));
#ifdef Q_OS_WIN
    // CopyFile keeps the read-only attribute, and the hard link shares it: the copy stays read-only
    // after the temporary is removed. (On Linux, QFile::copy gives the copy a writable mode here.)
    EXPECT_FALSE(QFile::permissions(targetDir() + "/workspaces/Mine.workspace") & QFileDevice::WriteOwner);
#endif
    for (const QString& name : QDir(targetDir() + "/workspaces").entryList(QDir::Files | QDir::Hidden)) {
        EXPECT_FALSE(name.startsWith(QStringLiteral(".fontdaw-carryover-partial-"))) << name.toStdString();
    }
    QFile::setPermissions(targetDir() + "/workspaces/Mine.workspace", QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

TEST_F(FontDaw_SettingsCarryOverTests, PlaceWithoutReplacing_KeepsDanglingSymlink)
{
#ifdef Q_OS_WIN
    GTEST_SKIP() << "symbolic links need special rights on Windows";
#else
    writeFile(targetDir() + "/tmp-copy", "new");
    ASSERT_TRUE(QFile::link(targetDir() + "/nowhere", targetDir() + "/file.xml"));

    bool temporaryLeft = true;
    EXPECT_EQ(placeWithoutReplacing(targetDir() + "/tmp-copy", targetDir() + "/file.xml", &temporaryLeft),
              PlaceResult::TargetExists);
    EXPECT_FALSE(temporaryLeft);
    EXPECT_TRUE(QFileInfo(targetDir() + "/file.xml").isSymLink());
    EXPECT_FALSE(QFileInfo::exists(targetDir() + "/nowhere"));
    EXPECT_FALSE(QFileInfo::exists(targetDir() + "/tmp-copy"));
#endif
}

// Fable check of #517 (FD-241): a planted link with the reserved prefix is removed as a link only
TEST_F(FontDaw_SettingsCarryOverTests, LeftoverPrefixedSymlink_OutsideFileUntouched)
{
#ifdef Q_OS_WIN
    GTEST_SKIP() << "symbolic links need special rights on Windows";
#else
    writeFile(outsideDir() + "/precious.txt", "outside");
    const QString outside = outsideDir() + "/precious.txt";
    PermissionGuard guard { outside };
    const QFileDevice::Permissions readOnly = QFileDevice::ReadOwner | QFileDevice::ReadUser;
    ASSERT_TRUE(QFile::setPermissions(outside, readOnly));

    writeFile(sourceDir() + "/workspaces/Mine.workspace", "b");
    writeFile(markerPath(), "started\n");
    ASSERT_TRUE(QDir().mkpath(targetDir() + "/workspaces"));
    ASSERT_TRUE(QFile::link(outside, targetDir() + "/workspaces/.fontdaw-carryover-partial-9-x"));

    const SettingsCarryOverReport report = carryOverSettings(locations());

    EXPECT_EQ(report.outcome, Outcome::Copied);
    EXPECT_FALSE(QFileInfo(targetDir() + "/workspaces/.fontdaw-carryover-partial-9-x").isSymLink());
    EXPECT_EQ(readFile(outside), QByteArray("outside"));
    EXPECT_EQ(QFile::permissions(outside) & (QFileDevice::ReadOwner | QFileDevice::WriteOwner), QFileDevice::ReadOwner);
#endif
}
}
