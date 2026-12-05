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

#include "scorerepairtypes.h"

namespace mu::engraving {
class MasterScore;
}

namespace mu::scorerepair {
//! Finds what the wizard can put right. **Pure**: read-only, no layout, no undo, no state; it never
//! changes the score. Called only by the controller (the one hook point, README "Contracts"),
//! after opening and from Tools ▸ Check score…; never from the load. One pass over the score and its
//! parts; doubled notes are linear in the number of notes (design README, "Doubled notes", "Cost").
class ScoreChecker
{
public:
    static Findings check(const mu::engraving::MasterScore* score);

    //! Checks one finding again, on reaching its page and just before its repair. Returns the
    //! finding as it is now (bars and options may have moved), or nothing when it is gone, which is
    //! not an error. Also false when f.score is no longer in score->scoreList().
    static bool recheck(const mu::engraving::MasterScore* score, Finding& f);

    // The detectors, one per kind; each sets group and options (README, "What trivial means",
    // "Choices per finding"). Separate so each has its own tests.
    static void findStaffTypeChangesOnMMRests(const mu::engraving::MasterScore* score, Findings& out);
    static void findDuplicateStaffTypeChanges(const mu::engraving::MasterScore* score, Findings& out);
    static void findDoubledNotes(const mu::engraving::MasterScore* score, Findings& out);
    //! Both directions: PartLongerThanFullScore (repairable) and PartShorterThanFullScore (reported).
    static void findPartBarCountMismatches(const mu::engraving::MasterScore* score, Findings& out);
};
}
