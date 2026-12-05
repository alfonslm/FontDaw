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

// FontDaw (FD-174): the one-time migration of the inversion settings, through the app's settings
// store. Each test works inside a settings transaction that is rolled back, with keys of its own,
// so nothing is written to the settings file.

#include <gtest/gtest.h>

#include <QUuid>

#include "settings.h"

#include "notation/internal/fontdawinversionmigration.h"

using namespace muse;
using namespace mu::notation::fontdaw;

class FontDaw_InversionMigrationTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        settings()->beginTransaction(false);
    }

    void TearDown() override
    {
        settings()->rollbackTransaction(false);
    }

    // keys of this test alone, so nothing left in a settings file can change the result
    static std::string uniqueKey(const std::string& name)
    {
        return "fontdaw_test_" + QUuid::createUuid().toString(QUuid::Id128).toStdString() + "/" + name;
    }

    const InversionSettingsKeys keys {
        Settings::Key("notation", uniqueKey("scoreColorInversion")),
        Settings::Key("notation", uniqueKey("onlyInvertInDarkTheme")),
        Settings::Key("notation", uniqueKey("inversionSettingsMigrated")),
    };

    bool isStored(const Settings::Key& key) const { return !settings()->value(key).isNull(); }
};

// "Invert score" on before the update, "Only invert in dark theme" never set: keep inverting in
// every theme
TEST_F(FontDaw_InversionMigrationTests, invertedBeforeKeepsInvertingInEveryTheme)
{
    settings()->setSharedValue(keys.invertScore, Val(true));

    migrateInversionSettings(settings(), keys);

    ASSERT_TRUE(isStored(keys.onlyInvertInDarkTheme));
    EXPECT_FALSE(settings()->value(keys.onlyInvertInDarkTheme).toBool());
    EXPECT_TRUE(settings()->value(keys.migrated).toBool());
}

// "Invert score" stored as off: nothing to keep, the new default applies
TEST_F(FontDaw_InversionMigrationTests, storedOffIsLeftAlone)
{
    settings()->setSharedValue(keys.invertScore, Val(false));

    migrateInversionSettings(settings(), keys);

    EXPECT_FALSE(isStored(keys.onlyInvertInDarkTheme));
    EXPECT_TRUE(settings()->value(keys.migrated).toBool());
}

// A new user who turns "Invert score" off and on again keeps the new default on the next start
TEST_F(FontDaw_InversionMigrationTests, aNewUserTogglingIsNotMigratedLater)
{
    migrateInversionSettings(settings(), keys); // first start: nothing stored
    EXPECT_FALSE(isStored(keys.onlyInvertInDarkTheme));
    EXPECT_TRUE(settings()->value(keys.migrated).toBool());

    settings()->setSharedValue(keys.invertScore, Val(false));
    settings()->setSharedValue(keys.invertScore, Val(true));

    migrateInversionSettings(settings(), keys); // second start
    EXPECT_FALSE(isStored(keys.onlyInvertInDarkTheme));
}

// The second start after a migration changes nothing, also not a choice made in between
TEST_F(FontDaw_InversionMigrationTests, theSecondStartChangesNothing)
{
    settings()->setSharedValue(keys.invertScore, Val(true));
    migrateInversionSettings(settings(), keys);
    EXPECT_FALSE(settings()->value(keys.onlyInvertInDarkTheme).toBool());

    settings()->setSharedValue(keys.onlyInvertInDarkTheme, Val(true)); // the user's choice

    migrateInversionSettings(settings(), keys);
    EXPECT_TRUE(settings()->value(keys.onlyInvertInDarkTheme).toBool());
}

// Both stored: the user's choice is kept
TEST_F(FontDaw_InversionMigrationTests, bothStoredAreLeftAlone)
{
    settings()->setSharedValue(keys.invertScore, Val(true));
    settings()->setSharedValue(keys.onlyInvertInDarkTheme, Val(true));

    migrateInversionSettings(settings(), keys);

    EXPECT_TRUE(settings()->value(keys.onlyInvertInDarkTheme).toBool());
}

// The settings file gives stored values back as strings, before a default gives them a type
TEST_F(FontDaw_InversionMigrationTests, stringValuesFromTheSettingsFile)
{
    settings()->setSharedValue(keys.invertScore, Val("true"));
    migrateInversionSettings(settings(), keys);
    ASSERT_TRUE(isStored(keys.onlyInvertInDarkTheme));
    EXPECT_FALSE(settings()->value(keys.onlyInvertInDarkTheme).toBool());
}

TEST_F(FontDaw_InversionMigrationTests, stringOffFromTheSettingsFileIsLeftAlone)
{
    settings()->setSharedValue(keys.invertScore, Val("false"));
    migrateInversionSettings(settings(), keys);
    EXPECT_FALSE(isStored(keys.onlyInvertInDarkTheme));
}

// A string marker ("true") counts as migrated
TEST_F(FontDaw_InversionMigrationTests, aStringMarkerCountsAsMigrated)
{
    settings()->setSharedValue(keys.migrated, Val("true"));
    settings()->setSharedValue(keys.invertScore, Val("true"));
    migrateInversionSettings(settings(), keys);
    EXPECT_FALSE(isStored(keys.onlyInvertInDarkTheme));
}

// "Reset preferences" sets every value back to its default and says so; the marker is written back
// at once, so the next start does not migrate a later "Invert score"
TEST_F(FontDaw_InversionMigrationTests, theMarkerIsWrittenBackAfterAReset)
{
    migrateInversionSettings(settings(), keys);
    keepInversionMigrationMarker(settings(), keys.migrated);
    EXPECT_TRUE(settings()->value(keys.migrated).toBool());

    settings()->setSharedValue(keys.migrated, settings()->defaultValue(keys.migrated)); // what a reset does
    EXPECT_TRUE(settings()->value(keys.migrated).toBool());
}
