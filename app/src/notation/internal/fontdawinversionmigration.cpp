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

#include "fontdawinversionmigration.h"

using namespace muse;

namespace mu::notation::fontdaw {
void migrateInversionSettings(Settings* settings, const InversionSettingsKeys& keys)
{
    const Val& migrated = settings->value(keys.migrated);
    if (!migrated.isNull() && migrated.toBool()) {
        return;
    }

    const Val& invertScore = settings->value(keys.invertScore);
    const bool onlyInvertInDarkThemeStored = !settings->value(keys.onlyInvertInDarkTheme).isNull();
    if (!invertScore.isNull() && invertScore.toBool() && !onlyInvertInDarkThemeStored) {
        settings->setSharedValue(keys.onlyInvertInDarkTheme, Val(false));
    }

    settings->setSharedValue(keys.migrated, Val(true));
}

void keepInversionMigrationMarker(Settings* settings, const Settings::Key& migrated)
{
    settings->setDefaultValue(migrated, Val(false));
    settings->valueChanged(migrated).onReceive(nullptr, [settings, migrated](const Val& value) {
        // a reset sends the default (false); a rolled-back transaction sends nothing (null), which
        // is not a reset and must not write to the settings file
        if (!value.isNull() && !value.toBool()) {
            settings->setSharedValue(migrated, Val(true));
        }
    });
}
}
