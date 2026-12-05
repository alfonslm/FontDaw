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
#include "engraving/dom/measure.h"
#include "engraving/dom/stafftypechange.h"
#include "engraving/dom/score.h"
#include "engraving/editing/editdata.h"

#include "core/partalignment.h"
#include "core/scorechecker.h"

#include "scorerepairfixture.h"

using namespace mu::engraving;
using namespace mu::scorerepair;
using namespace mu::scorerepair::tests;

class ScoreRepair_ScoreCheckerTests : public ::testing::Test, public ScoreRepairFixture
{
};

namespace {
const RepairOption* findOption(const Finding& f, RepairOptionId id)
{
    for (const RepairOption& o : f.options) {
        if (o.id == id) {
            return &o;
        }
    }
    return nullptr;
}
}

TEST_F(ScoreRepair_ScoreCheckerTests, CleanScoreWithAPartHasNoFindings)
{
    // [GIVEN] A score with a well-formed part
    auto score = createScore(8);
    addNote(score.get(), 3);
    addPart(score.get());

    // [WHEN] It is checked
    const Findings found = ScoreChecker::check(score.get());

    // [THEN] There is nothing to report
    EXPECT_TRUE(found.empty());
}

TEST_F(ScoreRepair_ScoreCheckerTests, PartWithEmptyExtraBarsIsInThePartBarCountsGroup)
{
    // [GIVEN] A part with 3 empty bars at the end
    auto score = createScore(8);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);

    // [WHEN] The score is checked
    const Findings found = ScoreChecker::check(score.get());

    // [THEN] One finding, repairable by cutting the empty bars
    ASSERT_EQ(found.size(), 1u);
    const Finding& f = found.front();
    EXPECT_EQ(f.kind, FindingKind::PartLongerThanFullScore);
    EXPECT_EQ(f.group, RepairGroup::PartBarCounts);
    EXPECT_EQ(f.score, part);
    ASSERT_EQ(f.options.size(), 1u);
    EXPECT_EQ(f.options[0].id, RepairOptionId::CutEmptyExtraBars);
    EXPECT_TRUE(f.options[0].recommended);
    EXPECT_TRUE(f.options[0].enabled);
}

TEST_F(ScoreRepair_ScoreCheckerTests, ShiftedPartIsReportedOnlyWithAHint)
{
    // [GIVEN] A part with 2 empty bars inserted before its bar 4 (out of step)
    auto score = createScore(8);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);

    // [WHEN] The score is checked
    const Findings found = ScoreChecker::check(score.get());

    // [THEN] Reported only (owner, 2 December 2026: lining up is cut for 0.1.2), with the cut-and-paste hint
    ASSERT_EQ(found.size(), 1u);
    const Finding& f = found.front();
    EXPECT_EQ(f.kind, FindingKind::PartLongerThanFullScore);
    EXPECT_EQ(f.group, RepairGroup::ReportOnly);
    EXPECT_TRUE(f.options.empty());
    EXPECT_FALSE(f.hint.isEmpty());
    EXPECT_EQ(f.bar.partBar, 5);
}

TEST_F(ScoreRepair_ScoreCheckerTests, PartWithContentAfterTheEndIsReportedOnlyWithAHint)
{
    // [GIVEN] A part with 3 extra bars at the end, one holding a note
    auto score = createScore(8);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);
    putUnlinkedNote(part, 9);

    // [WHEN] The score is checked
    const Findings found = ScoreChecker::check(score.get());

    // [THEN] Reported only (adding the bars to the full score is cut for 0.1.2), with the hint
    ASSERT_EQ(found.size(), 1u);
    const Finding& f = found.front();
    EXPECT_EQ(f.group, RepairGroup::ReportOnly);
    EXPECT_TRUE(f.options.empty());
    EXPECT_FALSE(f.hint.isEmpty());
}

TEST_F(ScoreRepair_ScoreCheckerTests, ShorterPartIsReportedOnly)
{
    // [GIVEN] A part shorter than the full score
    auto score = createScore(8);
    addPart(score.get());
    insertBarsInOneScoreOnly(score.get(), -1, 2);

    // [WHEN] The score is checked
    const Findings found = ScoreChecker::check(score.get());

    // [THEN] It is reported, with nothing to choose
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].kind, FindingKind::PartShorterThanFullScore);
    EXPECT_EQ(found[0].group, RepairGroup::ReportOnly);
    EXPECT_TRUE(found[0].options.empty());
}

TEST_F(ScoreRepair_ScoreCheckerTests, RecheckFindsTheFindingAgainAndLosesItWhenGone)
{
    // [GIVEN] A finding for a part with 3 empty extra bars
    auto score = createScore(8);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);
    Findings found = ScoreChecker::check(score.get());
    ASSERT_EQ(found.size(), 1u);
    Finding f = found.front();

    // [WHEN] It is checked again
    // [THEN] It is still there
    EXPECT_TRUE(ScoreChecker::recheck(score.get(), f));
    EXPECT_EQ(f.kind, FindingKind::PartLongerThanFullScore);

    // [WHEN] The insertion is undone
    EditData ed;
    score->undoRedo(true, &ed);
    ASSERT_EQ(bars(part), 8);

    // [THEN] The finding is gone
    EXPECT_FALSE(ScoreChecker::recheck(score.get(), f));
}

TEST_F(ScoreRepair_ScoreCheckerTests, RecheckRejectsAScoreNotInTheScoreList)
{
    // [GIVEN] A finding that names the score of another project
    auto score = createScore(8);
    addPart(score.get());
    auto other = createScore(2);
    Finding f;
    f.kind = FindingKind::PartLongerThanFullScore;
    f.score = other.get();

    // [WHEN] It is checked again against the first score
    // [THEN] It is refused
    EXPECT_FALSE(ScoreChecker::recheck(score.get(), f));
}

namespace {
std::vector<const StaffTypeChange*> changesIn(const Measure* m)
{
    std::vector<const StaffTypeChange*> result;
    for (const EngravingItem* e : m->el()) {
        if (e && e->isStaffTypeChange()) {
            result.push_back(toStaffTypeChange(e));
        }
    }
    return result;
}

Findings ofKind(const Findings& all, FindingKind kind)
{
    Findings result;
    for (const Finding& f : all) {
        if (f.kind == kind) {
            result.push_back(f);
        }
    }
    return result;
}
}

TEST_F(ScoreRepair_ScoreCheckerTests, AChangeHeldByARestOfThreeBarsIsOneFindingWithItsLastBar)
{
    // [GIVEN] A part whose bars 3-6 are one multimeasure rest, holding a staff type change
    auto score = createScore(8);
    addNote(score.get(), 1);
    addNote(score.get(), 6);
    Score* part = addPart(score.get());
    multimeasureRests(part, 2);
    ASSERT_TRUE(holdChangeOnRest(part, 2));

    // [WHEN] The score is checked
    const Findings found = ofKind(ScoreChecker::check(score.get()), FindingKind::StaffTypeChangeOnMMRest);

    // [THEN] One finding, to be moved to the rest's last bar
    ASSERT_EQ(found.size(), 1u);
    const Finding& f = found.front();
    EXPECT_EQ(f.score, part);
    EXPECT_EQ(f.group, RepairGroup::OnlyRests);
    EXPECT_EQ(f.bar.fullScoreBar, 3);
    EXPECT_EQ(f.lastBar.fullScoreBar, 6);
    ASSERT_FALSE(f.options.empty());
    EXPECT_EQ(f.options[0].id, RepairOptionId::MoveChangeToRestEnd);
    EXPECT_TRUE(f.options[0].recommended);
}

TEST_F(ScoreRepair_ScoreCheckerTests, ARestAtBarOneIsReportOnly)
{
    // [GIVEN] A part whose bars 1-3 are one multimeasure rest, holding a staff type change
    auto score = createScore(8);
    addNote(score.get(), 3);
    addNote(score.get(), 6);
    Score* part = addPart(score.get());
    multimeasureRests(part, 2);
    ASSERT_TRUE(holdChangeOnRest(part, 0));

    // [WHEN] The score is checked
    const Findings found = ofKind(ScoreChecker::check(score.get()), FindingKind::StaffTypeChangeOnMMRest);

    // [THEN] One finding, listed and not repaired
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].group, RepairGroup::ReportOnly);
    EXPECT_TRUE(found[0].options.empty());
}

TEST_F(ScoreRepair_ScoreCheckerTests, DuplicatesGiveOneFindingPerStaffAndBar)
{
    // [GIVEN] Two staves, each with two changes in one bar
    auto score = createScore(8, 2);
    addDuplicateChanges(score.get(), 3, 2, 0);
    addDuplicateChanges(score.get(), 5, 3, 1);

    // [WHEN] The score is checked
    const Findings all = ScoreChecker::check(score.get());
    const Findings found = ofKind(all, FindingKind::DuplicateStaffTypeChanges);

    // [THEN] One finding per staff and bar, in the full score, each with keep one and keep both (greyed)
    EXPECT_EQ(all.size(), 2u);
    ASSERT_EQ(found.size(), 2u);
    for (const Finding& f : found) {
        EXPECT_EQ(f.score, score.get());
        const RepairOption* keepOne = findOption(f, RepairOptionId::KeepOneChange);
        const RepairOption* keepBoth = findOption(f, RepairOptionId::KeepBoth);
        ASSERT_TRUE(keepOne);
        ASSERT_TRUE(keepBoth);
        EXPECT_TRUE(keepOne->enabled);
        EXPECT_TRUE(keepOne->recommended);
        EXPECT_FALSE(keepBoth->enabled);
        EXPECT_FALSE(keepBoth->disabledReason.isEmpty());
    }
    EXPECT_EQ(found[0].staffIdx, 0u);
    EXPECT_EQ(found[0].bar.fullScoreBar, 4);
    EXPECT_EQ(found[1].staffIdx, 1u);
    EXPECT_EQ(found[1].bar.fullScoreBar, 6);
}

TEST_F(ScoreRepair_ScoreCheckerTests, RecheckKeepsAndLosesTheStaffTypeFindings)
{
    // [GIVEN] A duplicate finding, and a finding for a change held by a rest
    auto score = createScore(8);
    addDuplicateChanges(score.get(), 3, 2, 0);
    Findings dups = ofKind(ScoreChecker::check(score.get()), FindingKind::DuplicateStaffTypeChanges);
    ASSERT_EQ(dups.size(), 1u);
    Finding dup = dups.front();

    // [THEN] It is found again
    EXPECT_TRUE(ScoreChecker::recheck(score.get(), dup));

    // [WHEN] One of the two changes is deleted
    cmd(score.get(), [&]() {
        std::vector<const StaffTypeChange*> stcs = changesIn(score->crMeasure(3));
        ASSERT_EQ(stcs.size(), 2u);
        score->deleteItem(const_cast<StaffTypeChange*>(stcs.front()));
    });

    // [THEN] The finding is gone
    EXPECT_FALSE(ScoreChecker::recheck(score.get(), dup));

    // [GIVEN] A change held by a rest
    auto score2 = createScore(8);
    addNote(score2.get(), 1);
    addNote(score2.get(), 6);
    Score* part = addPart(score2.get());
    multimeasureRests(part, 2);
    Measure* rest = holdChangeOnRest(part, 2);
    ASSERT_TRUE(rest);
    EngravingItem* held = nullptr;
    for (EngravingItem* e : rest->el()) {
        if (e && e->isStaffTypeChange()) {
            held = e;
        }
    }
    ASSERT_TRUE(held);
    Findings held1 = ofKind(ScoreChecker::check(score2.get()), FindingKind::StaffTypeChangeOnMMRest);
    ASSERT_EQ(held1.size(), 1u);
    Finding heldFinding = held1.front();

    // [THEN] It is found again
    EXPECT_TRUE(ScoreChecker::recheck(score2.get(), heldFinding));

    // [WHEN] The change is taken off the rest (directly, as the fixture put it there)
    rest->remove(held);

    // [THEN] The finding is gone
    EXPECT_FALSE(ScoreChecker::recheck(score2.get(), heldFinding));
    delete held;
}
