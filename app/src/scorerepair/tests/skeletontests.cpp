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

#include "engraving/dom/masterscore.h"
#include "engraving/tests/utils/scorerw.h"

#include "core/scorechecker.h"

using namespace mu::engraving;
using namespace mu::scorerepair;

// The skeleton's one test: the module builds, links against engraving, and the check runs on a
// clean score. Each PR adds its own suites (README.md, "Tests"):
// TODO(FontDaw FD-240 a): PartAlignmentTests (in step, extra bars at start, end, in between, a shift
//   by an insert or delete in one score only, unlinked content, linked staves in one score,
//   percussion, per-part multimeasure-rest settings), ScoreCheckerTests (one per detector, recheck,
//   shorter parts), RemoveBarsFromPartOnlyTests (as core/scorerepairs.h lists: the full score's
//   spanners after a removal in the middle, a partial removal under a multimeasure rest, undo, redo,
//   save, reload), and the safety tests without any repair (README, "Safety without the repair"),
//   which are a merge condition of c+d.
// TODO(FontDaw FD-240 b): one suite per repair, each with undo back to the state before and a save
//   and reload; doubled notes in its own PR (ties, fingerings, linked parts, tablature).
// TODO(FontDaw FD-240 c): BackupCopyTests (name, identical copy kept, dated copy, unwritable folder,
//   and the cases of must 9: autosave restore, imports, folder projects, cloud cache).
// TODO(FontDaw FD-240 d): the load no longer changes a damaged file (#489/#490's tests turn into
//   "detected, not repaired" plus "repaired by the wizard's step, with the same result").

TEST(ScoreRepair_Skeleton, CleanScoreHasNoFindings)
{
    MasterScore* score = ScoreRW::readScore(u"data/clean.mscx");
    ASSERT_TRUE(score);

    EXPECT_TRUE(ScoreChecker::check(score).empty());

    delete score;
}
