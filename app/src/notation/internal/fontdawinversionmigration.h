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

// FontDaw (FD-174): FontDaw turns "Only invert in dark theme" on by default (upstream: off). Someone
// who had turned "Invert score" on before, with "Only invert in dark theme" never set, had a score
// inverted in every theme; this keeps it so by storing false. It runs once per settings store,
// guarded by a stored marker, so a later choice of the user is never touched, and it looks at the
// stored value of "Invert score", not only at whether one is stored.
// Called from NotationViewConfiguration::init (notationscene) before the defaults are set (a default makes a value
// look stored).

#pragma once

#include "settings.h"

namespace mu::notation::fontdaw {
struct InversionSettingsKeys {
    muse::Settings::Key invertScore;            // engraving/scoreColorInversion
    muse::Settings::Key onlyInvertInDarkTheme;  // ui/canvas/onlyInvertInDarkTheme
    muse::Settings::Key migrated;               // the one-time marker
};

void migrateInversionSettings(muse::Settings* settings, const InversionSettingsKeys& keys);

// Keeps the marker stored after "Reset preferences", which clears the settings file: without it the
// migration would run again at the next start and could take a later "Invert score" for an old one.
// Gives the marker the default false (so a reset changes it and says so) and writes it back when
// a reset changes it to false. Call it after migrateInversionSettings: a default makes a value look stored.
void keepInversionMigrationMarker(muse::Settings* settings, const muse::Settings::Key& migrated);
}
