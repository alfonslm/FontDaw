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

#include <algorithm>
#include <vector>

#include "global/io/buffer.h"

#include "engraving/dom/linkedobjects.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/mscore.h"
#include "engraving/dom/score.h"
#include "engraving/dom/stafftypechange.h"
#include "engraving/editing/editdata.h"
#include "engraving/infrastructure/mscwriter.h"
#include "engraving/rw/mscsaver.h"

#include "core/scorechecker.h"
#include "core/scorerepairs.h"

#include "scorerepairfixture.h"

using namespace mu::engraving;
using namespace mu::scorerepair;
using namespace mu::scorerepair::tests;
using namespace muse;

// FontDaw (FD-240, score repair b1): ScoreRepairs::apply and applyGroup, each inside a command of the full
// score, as the wizard's transaction runs them, with undo and redo.
class ScoreRepair_RepairsTests : public ::testing::Test, public ScoreRepairFixture
{
protected:
    static Findings ofKind(const Findings& all, FindingKind kind)
    {
        Findings result;
        for (const Finding& f : all) {
            if (f.kind == kind) {
                result.push_back(f);
            }
        }
        return result;
    }

    static void undo(MasterScore* score)
    {
        EditData ed;
        score->undoRedo(true, &ed);
    }

    static void redo(MasterScore* score)
    {
        EditData ed;
        score->undoRedo(false, &ed);
    }

    static Ret applyInCmd(MasterScore* score, const Finding& f, RepairOptionId option)
    {
        Ret ret = make_ok();
        cmd(score, [&]() { ret = ScoreRepairs::apply(score, f, option); });
        return ret;
    }

    static std::vector<StaffTypeChange*> changesIn(const Measure* m)
    {
        std::vector<StaffTypeChange*> result;
        for (EngravingItem* e : m->el()) {
            if (e && e->isStaffTypeChange()) {
                result.push_back(toStaffTypeChange(e));
            }
        }
        return result;
    }

    static const Finding* findingIn(const Findings& found, const Score* score)
    {
        for (const Finding& f : found) {
            if (f.score == score) {
                return &f;
            }
        }
        return nullptr;
    }

    //! The full save, with the parts on their own threads (test mode off), into memory. A write only, no
    //! reload: save and reload through the driver is a merge condition of c (README, "b1 structure").
    static void expectWrites(MasterScore* score, const char* step)
    {
        SCOPED_TRACE(step);
        const bool testMode = MScore::testMode;
        MScore::testMode = false;
        ByteArray data;
        {
            muse::io::Buffer buffer(&data);
            MscWriter::Params params;
            params.device = &buffer;
            params.mode = MscIoMode::Zip;
            MscWriter writer(params);
            ASSERT_TRUE(writer.open());
            EXPECT_TRUE(MscSaver(score->iocContext()).writeMscz(score, writer, /*createThumbnail*/ false));
            writer.close();
        }
        MScore::testMode = testMode;
        EXPECT_FALSE(data.empty());
    }

    static size_t changesOf(const Measure* m)
    {
        size_t n = 0;
        for (const EngravingItem* e : m->el()) {
            if (e && e->isStaffTypeChange()) {
                ++n;
            }
        }
        return n;
    }
};

TEST_F(ScoreRepair_RepairsTests, ApplyMovesAHeldChangeToTheRestsLastBar)
{
    // [GIVEN] A part whose bars 3-6 are one multimeasure rest, holding a staff type change
    auto score = createScore(8);
    addNote(score.get(), 1);
    addNote(score.get(), 6);
    Score* part = addPart(score.get());
    multimeasureRests(part, 2);
    ASSERT_TRUE(holdChangeOnRest(part, 2));
    Findings found = ofKind(ScoreChecker::check(score.get()), FindingKind::StaffTypeChangeOnMMRest);
    ASSERT_EQ(found.size(), 1u);

    // [WHEN] It is moved to the rest's end
    const Ret ret = applyInCmd(score.get(), found.front(), RepairOptionId::MoveChangeToRestEnd);

    // [THEN] Done, and the checker finds nothing
    EXPECT_TRUE(ret) << ret.text();
    EXPECT_TRUE(ScoreChecker::check(score.get()).empty());
    Measure* last = part->crMeasure(5);
    EXPECT_EQ(changesOf(last), 1u);

    // [WHEN] Undone, then redone
    undo(score.get());
    part->doLayout();
    EXPECT_EQ(ofKind(ScoreChecker::check(score.get()), FindingKind::StaffTypeChangeOnMMRest).size(), 1u) << "undo brings the finding back";
    redo(score.get());
    part->doLayout();
    EXPECT_TRUE(ScoreChecker::check(score.get()).empty()) << "redo removes it again";
}

TEST_F(ScoreRepair_RepairsTests, ApplyKeepsOneOfDuplicatesInTheFullScoreAndThePart)
{
    // [GIVEN] Two duplicate changes in bar 4 of the full score, and a part made afterwards. Making a part
    //         does not link staff type changes to the full score's (a file saved by the app has them
    //         linked), so the test links them, as stafftypechange_dup_tests.cpp does.
    auto score = createScore(8);
    addDuplicateChanges(score.get(), 3, 2);
    Score* part = addPart(score.get());
    {
        std::vector<StaffTypeChange*> masterChanges, partChanges;
        for (EngravingItem* e : score->crMeasure(3)->el()) {
            masterChanges.push_back(toStaffTypeChange(e));
        }
        for (EngravingItem* e : part->crMeasure(3)->el()) {
            partChanges.push_back(toStaffTypeChange(e));
        }
        ASSERT_EQ(masterChanges.size(), 2u);
        ASSERT_EQ(partChanges.size(), 2u);
        for (size_t i = 0; i < 2; ++i) {
            partChanges[i]->linkTo(masterChanges[i]);
        }
    }
    const Findings found = ofKind(ScoreChecker::check(score.get()), FindingKind::DuplicateStaffTypeChanges);
    ASSERT_EQ(found.size(), 2u) << "one in the full score, one in the part";
    const Finding* inFull = nullptr;
    for (const Finding& f : found) {
        if (f.score == score.get()) {
            inFull = &f;
        }
    }
    ASSERT_TRUE(inFull);
    ASSERT_EQ(changesOf(part->crMeasure(3)), 2u);

    // [WHEN] One is kept in the full score
    const Ret ret = applyInCmd(score.get(), *inFull, RepairOptionId::KeepOneChange);

    // [THEN] The part's linked duplicates went too
    EXPECT_TRUE(ret) << ret.text();
    EXPECT_TRUE(ScoreChecker::check(score.get()).empty());
    EXPECT_EQ(changesOf(score->crMeasure(3)), 1u);
    EXPECT_EQ(changesOf(part->crMeasure(3)), 1u);

    // [WHEN] Undone, then redone
    undo(score.get());
    EXPECT_EQ(ofKind(ScoreChecker::check(score.get()), FindingKind::DuplicateStaffTypeChanges).size(), 2u) << "both findings are back";
    redo(score.get());
    EXPECT_TRUE(ScoreChecker::check(score.get()).empty());
}

TEST_F(ScoreRepair_RepairsTests, ApplyGroupCutsEmptyExtraBarsOfTwoParts)
{
    // [GIVEN] Two parts, each with two empty bars more than the full score
    auto score = createScore(8, 2);
    Score* p0 = addPart(score.get(), 0);
    Score* p1 = addPart(score.get(), 1);
    insertBarsInOneScoreOnly(p0, -1, 2);
    insertBarsInOneScoreOnly(p1, -1, 2);
    Findings group;
    for (const Finding& f : ScoreChecker::check(score.get())) {
        if (f.group == RepairGroup::PartBarCounts) {
            group.push_back(f);
        }
    }
    ASSERT_EQ(group.size(), 2u);
    ASSERT_EQ(bars(p0), 10);
    ASSERT_EQ(bars(p1), 10);

    // [WHEN] Both are cut in one transaction
    Ret ret = make_ok();
    cmd(score.get(), [&]() { ret = ScoreRepairs::applyGroup(score.get(), group); });

    // [THEN] Both parts have 8 bars; one undo restores both
    EXPECT_TRUE(ret) << ret.text();
    EXPECT_EQ(bars(p0), 8);
    EXPECT_EQ(bars(p1), 8);
    undo(score.get());
    EXPECT_EQ(bars(p0), 10);
    EXPECT_EQ(bars(p1), 10);
    redo(score.get());
    EXPECT_EQ(bars(p0), 8);
    EXPECT_EQ(bars(p1), 8);
}

TEST_F(ScoreRepair_RepairsTests, ApplyReturnsGoneForAFindingThatIsGone)
{
    // [GIVEN] A duplicate finding whose duplicates the first apply removes
    auto score = createScore(8);
    addDuplicateChanges(score.get(), 3, 2);
    const Findings found = ofKind(ScoreChecker::check(score.get()), FindingKind::DuplicateStaffTypeChanges);
    ASSERT_EQ(found.size(), 1u);
    ASSERT_TRUE(applyInCmd(score.get(), found.front(), RepairOptionId::KeepOneChange));
    ASSERT_EQ(changesOf(score->crMeasure(3)), 1u);

    // [WHEN] The same finding is applied again
    const Ret ret = applyInCmd(score.get(), found.front(), RepairOptionId::KeepOneChange);

    // [THEN] "gone", and nothing changed
    EXPECT_FALSE(ret);
    EXPECT_EQ(ret.code(), static_cast<int>(Ret::Code::Cancel));
    EXPECT_EQ(ret.text(), "gone");
    EXPECT_EQ(changesOf(score->crMeasure(3)), 1u);
    EXPECT_TRUE(ScoreChecker::check(score.get()).empty());
}

TEST_F(ScoreRepair_RepairsTests, ARestAtBarOneIsReportedWithAHint)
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

    // [THEN] One finding, listed and not repaired, with a hint
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].group, RepairGroup::ReportOnly);
    EXPECT_TRUE(found[0].options.empty());
    EXPECT_FALSE(found[0].hint.isEmpty());
}

TEST_F(ScoreRepair_RepairsTests, AShorterPartHasItsOwnHint)
{
    // [GIVEN] A part with 2 empty bars inserted before its bar 4 (out of step)
    auto outOfStep = createScore(8);
    Score* shifted = addPart(outOfStep.get());
    insertBarsInOneScoreOnly(shifted, 4, 2);
    const Findings shiftedFound = ScoreChecker::check(outOfStep.get());
    ASSERT_EQ(shiftedFound.size(), 1u);

    // [GIVEN] A part shorter than the full score
    auto shorter = createScore(8);
    addPart(shorter.get());
    insertBarsInOneScoreOnly(shorter.get(), -1, 2);
    const Findings shorterFound = ScoreChecker::check(shorter.get());
    ASSERT_EQ(shorterFound.size(), 1u);

    // [THEN] Both carry a hint, and the two differ
    EXPECT_EQ(shorterFound[0].kind, FindingKind::PartShorterThanFullScore);
    EXPECT_FALSE(shiftedFound[0].hint.isEmpty());
    EXPECT_FALSE(shorterFound[0].hint.isEmpty());
    EXPECT_NE(shorterFound[0].hint.str, shiftedFound[0].hint.str);
}

TEST_F(ScoreRepair_RepairsTests, ApplyMovesAHeldChangeToTheRestsFirstBar)
{
    // [GIVEN] A part whose bars 3-6 are one multimeasure rest, holding a staff type change
    auto score = createScore(8);
    addNote(score.get(), 1);
    addNote(score.get(), 6);
    Score* part = addPart(score.get());
    multimeasureRests(part, 2);
    Measure* rest = holdChangeOnRest(part, 2);
    ASSERT_TRUE(rest);
    StaffTypeChange* held = changesIn(rest).front();
    Measure* first = part->crMeasure(2);
    Measure* last = part->crMeasure(5);
    ASSERT_EQ(rest->mmRestLast(), last);
    Findings found = ofKind(ScoreChecker::check(score.get()), FindingKind::StaffTypeChangeOnMMRest);
    ASSERT_EQ(found.size(), 1u);

    // [WHEN] It is moved to the rest's first bar
    const Ret ret = applyInCmd(score.get(), found.front(), RepairOptionId::MoveChangeToRestStart);

    // [THEN] The change is on the first bar, at the rest's entry, and the checker finds nothing
    EXPECT_TRUE(ret) << ret.text();
    EXPECT_EQ(changesIn(first), (std::vector<StaffTypeChange*> { held }));
    EXPECT_TRUE(changesIn(rest).empty());
    EXPECT_TRUE(changesIn(last).empty());
    EXPECT_EQ(held->staffType(), part->staff(0)->staffType(first->tick()));
    EXPECT_TRUE(part->staff(0)->isStaffTypeStartFrom(first->tick()));
    EXPECT_FALSE(part->staff(0)->isStaffTypeStartFrom(last->tick()));
    EXPECT_TRUE(ScoreChecker::check(score.get()).empty());
    expectWrites(score.get(), "after the repair");

    // [WHEN] Undone, then redone
    undo(score.get());
    part->doLayout();
    EXPECT_EQ(changesIn(rest), (std::vector<StaffTypeChange*> { held })) << "the same change is back on the rest";
    EXPECT_TRUE(changesIn(first).empty());
    EXPECT_EQ(held->staffType(), part->staff(0)->staffType(first->tick()));
    EXPECT_EQ(ofKind(ScoreChecker::check(score.get()), FindingKind::StaffTypeChangeOnMMRest).size(), 1u);
    expectWrites(score.get(), "after undo");
    redo(score.get());
    part->doLayout();
    EXPECT_EQ(changesIn(first), (std::vector<StaffTypeChange*> { held }));
    EXPECT_TRUE(ScoreChecker::check(score.get()).empty());
    expectWrites(score.get(), "after redo");
}

TEST_F(ScoreRepair_RepairsTests, ApplyMovesTwoHeldChangesOfOneStaffOnOneRest)
{
    // Two held changes of one staff on one rest (M5), unlinked, and linked to each other (one link set:
    // then each is the other's twin, and the driver must queue each once, S-b of Fable's check of #495)
    for (bool linked : { false, true }) {
        SCOPED_TRACE(linked ? "the two linked to each other" : "no links");
        // [GIVEN] A part whose bars 3-6 are one multimeasure rest, holding two changes of staff 1
        auto score = createScore(8);
        addNote(score.get(), 1);
        addNote(score.get(), 6);
        Score* part = addPart(score.get());
        multimeasureRests(part, 2);
        Measure* rest = holdChangeOnRest(part, 2);
        ASSERT_TRUE(rest);
        ASSERT_EQ(holdChangeOnRest(part, 2), rest);
        const std::vector<StaffTypeChange*> held = changesIn(rest);
        ASSERT_EQ(held.size(), 2u);
        if (linked) {
            held[1]->linkTo(held[0]);
        }
        Measure* first = part->crMeasure(2);
        Measure* last = part->crMeasure(5);
        Staff* staff = part->staff(0);
        const Findings found = ofKind(ScoreChecker::check(score.get()), FindingKind::StaffTypeChangeOnMMRest);
        ASSERT_EQ(found.size(), 2u) << "one finding per held change";

        // [WHEN] The first finding is repaired
        const Ret ret = applyInCmd(score.get(), found.front(), RepairOptionId::MoveChangeToRestEnd);

        // [THEN] The first moves to the last bar, the second is dropped (the last bar now has its own), and
        //        the rest's entry is erased once
        EXPECT_TRUE(ret) << ret.text();
        EXPECT_TRUE(changesIn(rest).empty());
        EXPECT_EQ(changesIn(last), (std::vector<StaffTypeChange*> { held[0] }));
        EXPECT_TRUE(changesIn(first).empty());
        EXPECT_FALSE(staff->isStaffTypeStartFrom(first->tick()));
        EXPECT_TRUE(staff->isStaffTypeStartFrom(last->tick()));
        EXPECT_EQ(held[0]->staffType(), staff->staffType(last->tick()));
        EXPECT_FALSE(held[0]->links()) << "the dropped one was unlinked from it";
        EXPECT_TRUE(ScoreChecker::check(score.get()).empty());
        expectWrites(score.get(), "after the repair");

        // [THEN] The second finding is gone
        const Ret again = applyInCmd(score.get(), found.back(), RepairOptionId::MoveChangeToRestEnd);
        EXPECT_EQ(again.code(), static_cast<int>(Ret::Code::Cancel));
        // (an empty command: nothing on the stack to undo for it)

        // [WHEN] Undone
        undo(score.get());
        part->doLayout();

        // [THEN] Both are back on the rest, in their order, pointing at the rest's entry
        EXPECT_EQ(changesIn(rest), held);
        EXPECT_TRUE(changesIn(last).empty());
        EXPECT_TRUE(staff->isStaffTypeStartFrom(first->tick()));
        EXPECT_FALSE(staff->isStaffTypeStartFrom(last->tick()));
        EXPECT_EQ(held[0]->staffType(), staff->staffType(first->tick()));
        EXPECT_EQ(held[1]->staffType(), staff->staffType(first->tick()));
        EXPECT_EQ(held[1]->isLinked(held[0]), linked) << "their links are as before";
        EXPECT_EQ(ofKind(ScoreChecker::check(score.get()), FindingKind::StaffTypeChangeOnMMRest).size(), 2u);
        expectWrites(score.get(), "after undo");

        // [WHEN] Redone
        redo(score.get());
        part->doLayout();
        EXPECT_TRUE(changesIn(rest).empty());
        EXPECT_EQ(changesIn(last), (std::vector<StaffTypeChange*> { held[0] }));
        EXPECT_EQ(held[0]->staffType(), staff->staffType(last->tick()));
        EXPECT_TRUE(ScoreChecker::check(score.get()).empty());
        expectWrites(score.get(), "after redo");
    }
}

TEST_F(ScoreRepair_RepairsTests, KeepOneKeepsTheKeptChangesLinkedInCrosswiseOrder)
{
    // [GIVEN] Two duplicates in bar 4 of the full score, [A, B], and in the part, linked crosswise: the part's
    //         first is B's twin and its second A's (S-e of Fable's check of #495)
    for (bool fromThePart : { false, true }) {
        SCOPED_TRACE(fromThePart ? "the part's finding" : "the full score's finding");
        auto score = createScore(8);
        addDuplicateChanges(score.get(), 3, 2);
        Score* part = addPart(score.get());
        const std::vector<StaffTypeChange*> m = changesIn(score->crMeasure(3));
        const std::vector<StaffTypeChange*> p = changesIn(part->crMeasure(3));
        ASSERT_EQ(m.size(), 2u);
        ASSERT_EQ(p.size(), 2u);
        p[0]->linkTo(m[1]);
        p[1]->linkTo(m[0]);
        const Findings found = ofKind(ScoreChecker::check(score.get()), FindingKind::DuplicateStaffTypeChanges);
        const Finding* f = findingIn(found, fromThePart ? part : static_cast<Score*>(score.get()));
        ASSERT_TRUE(f);

        // [WHEN] One is kept
        const Ret ret = applyInCmd(score.get(), *f, RepairOptionId::KeepOneChange);

        // [THEN] Each score keeps one, and the two kept are each other's twins
        EXPECT_TRUE(ret) << ret.text();
        StaffTypeChange* keptM = fromThePart ? m[1] : m[0];
        StaffTypeChange* keptP = fromThePart ? p[0] : p[1];
        EXPECT_EQ(changesIn(score->crMeasure(3)), (std::vector<StaffTypeChange*> { keptM }));
        EXPECT_EQ(changesIn(part->crMeasure(3)), (std::vector<StaffTypeChange*> { keptP }));
        EXPECT_TRUE(keptM->isLinked(keptP));
        ASSERT_TRUE(keptM->links());
        EXPECT_EQ(keptM->links()->size(), 2u);
        EXPECT_TRUE(ScoreChecker::check(score.get()).empty());
        expectWrites(score.get(), "after the repair");

        // [WHEN] Undone
        undo(score.get());
        EXPECT_EQ(changesIn(score->crMeasure(3)), m) << "both back, in their order";
        EXPECT_EQ(changesIn(part->crMeasure(3)), p);
        EXPECT_TRUE(p[0]->isLinked(m[1]));
        EXPECT_TRUE(p[1]->isLinked(m[0]));
        EXPECT_FALSE(p[0]->isLinked(m[0]));
        expectWrites(score.get(), "after undo");

        // [WHEN] Redone
        redo(score.get());
        EXPECT_EQ(changesIn(score->crMeasure(3)).size(), 1u);
        EXPECT_EQ(changesIn(part->crMeasure(3)).size(), 1u);
        EXPECT_TRUE(keptM->isLinked(keptP));
        EXPECT_TRUE(ScoreChecker::check(score.get()).empty());
        expectWrites(score.get(), "after redo");
    }
}

TEST_F(ScoreRepair_RepairsTests, KeepOneLinksTheKeptChangesWhenNoTwinIsKept)
{
    // [GIVEN] Duplicates [A, B] in bar 4 of the full score and [P0, P1] in the part, where only P1 is linked
    //         (to B): the part has no twin of A, the change kept in the full score
    auto score = createScore(8);
    addDuplicateChanges(score.get(), 3, 2);
    Score* part = addPart(score.get());
    const std::vector<StaffTypeChange*> m = changesIn(score->crMeasure(3));
    const std::vector<StaffTypeChange*> p = changesIn(part->crMeasure(3));
    ASSERT_EQ(m.size(), 2u);
    ASSERT_EQ(p.size(), 2u);
    ASSERT_FALSE(m[0]->links());
    ASSERT_FALSE(p[0]->links());
    p[1]->linkTo(m[1]);
    const Findings found = ofKind(ScoreChecker::check(score.get()), FindingKind::DuplicateStaffTypeChanges);
    const Finding* f = findingIn(found, score.get());
    ASSERT_TRUE(f);

    // [WHEN] One is kept, from the full score's finding
    const Ret ret = applyInCmd(score.get(), *f, RepairOptionId::KeepOneChange);

    // [THEN] A and P0 stay, linked to each other after the removals
    EXPECT_TRUE(ret) << ret.text();
    EXPECT_EQ(changesIn(score->crMeasure(3)), (std::vector<StaffTypeChange*> { m[0] }));
    EXPECT_EQ(changesIn(part->crMeasure(3)), (std::vector<StaffTypeChange*> { p[0] }));
    EXPECT_TRUE(m[0]->isLinked(p[0]));
    EXPECT_TRUE(ScoreChecker::check(score.get()).empty());
    expectWrites(score.get(), "after the repair");

    // [WHEN] Undone: the links are as before
    undo(score.get());
    EXPECT_EQ(changesIn(score->crMeasure(3)), m);
    EXPECT_EQ(changesIn(part->crMeasure(3)), p);
    EXPECT_FALSE(m[0]->links());
    EXPECT_FALSE(p[0]->links());
    EXPECT_TRUE(p[1]->isLinked(m[1]));
    expectWrites(score.get(), "after undo");

    // [WHEN] Redone
    redo(score.get());
    EXPECT_EQ(changesIn(score->crMeasure(3)), (std::vector<StaffTypeChange*> { m[0] }));
    EXPECT_EQ(changesIn(part->crMeasure(3)), (std::vector<StaffTypeChange*> { p[0] }));
    EXPECT_TRUE(m[0]->isLinked(p[0]));
    expectWrites(score.get(), "after redo");
}
