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

#include <vector>

#include "engraving/dom/masterscore.h"
#include "engraving/dom/score.h"
#include "engraving/dom/staff.h"

#include "core/partalignment.h"
#include "core/scorechecker.h"

#include "scorerepairfixture.h"

using namespace mu::engraving;
using namespace mu::scorerepair;
using namespace mu::scorerepair::tests;

class ScoreRepair_PartAlignmentTests : public ::testing::Test, public ScoreRepairFixture
{
};

using Ints = std::vector<int>;

TEST_F(ScoreRepair_PartAlignmentTests, WellFormedPartIsInStep)
{
    // [GIVEN] A score of 8 bars with a part made from it
    auto score = createScore(8);
    Score* part = addPart(score.get());
    ASSERT_TRUE(part);

    // [WHEN] They are aligned
    const PartAlignment a = PartAligner::align(score.get(), part);

    // [THEN] The part is in step
    EXPECT_TRUE(a.inStep);
    EXPECT_FALSE(a.hasExtraBars());
    EXPECT_EQ(a.partBars, 8);
    EXPECT_EQ(a.fullScoreBars, 8);
    ASSERT_EQ(a.fullScoreBarOfPartBar.size(), 8u);
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(a.fullScoreBarOfPartBar[i], i) << "bar " << i;
    }
}

TEST_F(ScoreRepair_PartAlignmentTests, ExtraBarsAtTheEnd)
{
    // [GIVEN] A part with 3 bars the full score does not have, at the end
    auto score = createScore(8);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);

    // [WHEN] They are aligned
    const PartAlignment a = PartAligner::align(score.get(), part);

    // [THEN] The 3 bars are extra and empty, and the part is still in step
    EXPECT_EQ(a.partBars, 11);
    EXPECT_EQ(a.extraBars, (Ints { 8, 9, 10 }));
    EXPECT_TRUE(a.extraBarsWithContent.empty());
    EXPECT_TRUE(a.inStep);
    EXPECT_FALSE(a.lineUpIsUnambiguous);
}

TEST_F(ScoreRepair_PartAlignmentTests, ExtraBarsAtTheStart)
{
    // [GIVEN] A part with 2 extra bars before its first bar
    auto score = createScore(8);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 0, 2);

    // [WHEN] They are aligned
    const PartAlignment a = PartAligner::align(score.get(), part);

    // [THEN] The part is out of step from its first bar and the line-up is unambiguous
    EXPECT_EQ(a.extraBars, (Ints { 0, 1 }));
    EXPECT_FALSE(a.inStep);
    EXPECT_EQ(a.outOfStepFromPartBar, 0);
    EXPECT_TRUE(a.lineUpIsUnambiguous);
    EXPECT_EQ(a.lineUpBars, (Ints { 0, 1 }));
    ASSERT_EQ(a.fullScoreBarOfPartBar.size(), 10u);
    EXPECT_EQ(a.fullScoreBarOfPartBar[2], 0);
}

TEST_F(ScoreRepair_PartAlignmentTests, ExtraBarsInBetween)
{
    // [GIVEN] A part with 2 extra bars before its bar 4 (the shift)
    auto score = createScore(8);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);

    // [WHEN] They are aligned
    const PartAlignment a = PartAligner::align(score.get(), part);

    // [THEN] The later bars match the full score's bars two places earlier
    EXPECT_EQ(a.extraBars, (Ints { 4, 5 }));
    EXPECT_FALSE(a.inStep);
    EXPECT_EQ(a.outOfStepFromPartBar, 4);
    EXPECT_TRUE(a.lineUpIsUnambiguous);
    EXPECT_EQ(a.lineUpBars, (Ints { 4, 5 }));
    ASSERT_EQ(a.fullScoreBarOfPartBar.size(), 10u);
    EXPECT_EQ(a.fullScoreBarOfPartBar[3], 3);
    EXPECT_EQ(a.fullScoreBarOfPartBar[6], 4);
    EXPECT_EQ(a.fullScoreBarOfPartBar[9], 7);
}

TEST_F(ScoreRepair_PartAlignmentTests, ShiftWithContent)
{
    // [GIVEN] The shift, with a note in the first extra bar
    auto score = createScore(8);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    putUnlinkedNote(part, 4);

    // [WHEN] They are aligned
    const PartAlignment a = PartAligner::align(score.get(), part);

    // [THEN] The bar is reported with content and the line-up is not unambiguous
    EXPECT_EQ(a.extraBars, (Ints { 4, 5 }));
    EXPECT_EQ(a.extraBarsWithContent, (Ints { 4 }));
    EXPECT_FALSE(a.inStep);
    EXPECT_FALSE(a.lineUpIsUnambiguous);
}

TEST_F(ScoreRepair_PartAlignmentTests, ExtraBarAtTheEndWithContent)
{
    // [GIVEN] 3 extra bars at the end, a note in the second
    auto score = createScore(8);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);
    putUnlinkedNote(part, 9);

    // [WHEN] They are aligned
    const PartAlignment a = PartAligner::align(score.get(), part);

    // [THEN] The part is in step, and bar 9 is the one with content
    EXPECT_TRUE(a.inStep);
    EXPECT_EQ(a.extraBars, (Ints { 8, 9, 10 }));
    EXPECT_EQ(a.extraBarsWithContent, (Ints { 9 }));
}

TEST_F(ScoreRepair_PartAlignmentTests, LinkedNotesMatchTheirBars)
{
    // [GIVEN] A score with notes in bars 2 and 5 before its part is made
    auto score = createScore(8);
    addNote(score.get(), 2);
    addNote(score.get(), 5);
    Score* part = addPart(score.get());
    ASSERT_TRUE(part);

    // [WHEN] They are aligned
    const PartAlignment a = PartAligner::align(score.get(), part);

    // [THEN] Every bar matches its own number
    EXPECT_TRUE(a.inStep);
    EXPECT_FALSE(a.hasExtraBars());
    EXPECT_TRUE(a.ambiguousBars.empty());
    ASSERT_EQ(a.fullScoreBarOfPartBar.size(), 8u);
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(a.fullScoreBarOfPartBar[i], i) << "bar " << i;
    }
}

TEST_F(ScoreRepair_PartAlignmentTests, ShorterPart)
{
    // [GIVEN] A full score that got 2 bars in its own list after the part was made
    auto score = createScore(8);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(score.get(), -1, 2);

    // [WHEN] They are aligned
    const PartAlignment a = PartAligner::align(score.get(), part);

    // [THEN] The part is shorter, with nothing extra, and not in step
    EXPECT_EQ(a.partBars, 8);
    EXPECT_EQ(a.fullScoreBars, 10);
    EXPECT_TRUE(a.isShorter());
    EXPECT_TRUE(a.extraBars.empty());
    EXPECT_FALSE(a.inStep);
}

TEST_F(ScoreRepair_PartAlignmentTests, BarHoldsOnlyRests)
{
    // [GIVEN] A full score with a rest in every bar
    auto score = createScore(8);
    EXPECT_TRUE(PartAligner::barHoldsOnlyRests(score.get(), 0));

    // [WHEN] A note is put in bar 0
    addNote(score.get(), 0);

    // [THEN] Bar 0 no longer holds only rests, bar 1 still does
    EXPECT_FALSE(PartAligner::barHoldsOnlyRests(score.get(), 0));
    EXPECT_TRUE(PartAligner::barHoldsOnlyRests(score.get(), 1));
}

TEST_F(ScoreRepair_PartAlignmentTests, UnlinkedBarInAPartWithNoSurplusIsNotExtra)
{
    // [GIVEN] A part with as many bars as the full score, bar 3 holding only unlinked content
    auto score = createScore(8);
    Score* part = addPart(score.get());
    putUnlinkedNote(part, 3);

    // [WHEN] They are aligned
    const PartAlignment a = PartAligner::align(score.get(), part);

    // [THEN] The bar is unlinked, not extra, and the part is in step
    EXPECT_TRUE(a.extraBars.empty());
    EXPECT_EQ(a.unlinkedBars, (Ints { 3 }));
    EXPECT_TRUE(a.inStep);

    // [THEN] The checker has nothing to report
    const Findings found = ScoreChecker::check(score.get());
    for (const Finding& f : found) {
        EXPECT_NE(f.kind, FindingKind::PartLongerThanFullScore);
    }
    EXPECT_TRUE(found.empty());
}

TEST_F(ScoreRepair_PartAlignmentTests, LinkedStavesInOneScore)
{
    // [GIVEN] A full score whose one instrument has two staves, the second linked to the first
    MasterScore* raw = compat::ScoreAccess::createMasterScore(nullptr);
    std::unique_ptr<MasterScore> score(raw);
    Part* instrument = new Part(raw);
    raw->appendPart(instrument);
    raw->appendStaff(Factory::createStaff(instrument));
    raw->appendStaff(Factory::createStaff(instrument));
    raw->sigmap()->add(0, Fraction(4, 4));
    cmd(raw, [raw]() {
        Score::InsertMeasureOptions options;
        options.createMeasureRests = false;
        for (int i = 0; i < 8; ++i) {
            static_cast<Score*>(raw)->insertMeasure(ElementType::MEASURE, nullptr, options);
        }
    });
    cmd(raw, [raw]() {
        Excerpt::cloneStaff(raw->staff(0), raw->staff(1));
    });
    ASSERT_EQ(raw->nstaves(), 2u);

    // [WHEN] A part is made and aligned
    Score* part = addPart(raw);
    ASSERT_TRUE(part);
    const PartAlignment a = PartAligner::align(raw, part);

    // [THEN] It is in step, nothing is extra and each bar matches its own index
    EXPECT_TRUE(a.inStep);
    EXPECT_TRUE(a.extraBars.empty());
    ASSERT_EQ(a.fullScoreBarOfPartBar.size(), 8u);
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(a.fullScoreBarOfPartBar[i], i) << "bar " << i;
    }
}

TEST_F(ScoreRepair_PartAlignmentTests, PartWithItsOwnMultimeasureRests)
{
    // [GIVEN] A part with multimeasure rests (bars 3-6 are one rest), in a score with notes in bars 2 and 7
    auto score = createScore(8);
    addNote(score.get(), 1);
    addNote(score.get(), 6);
    Score* part = addPart(score.get());
    multimeasureRests(part, 2);

    // [WHEN] They are aligned
    PartAlignment a = PartAligner::align(score.get(), part);

    // [THEN] The part is in step and every bar matches its own index
    EXPECT_TRUE(a.inStep);
    EXPECT_TRUE(a.extraBars.empty());
    ASSERT_EQ(a.fullScoreBarOfPartBar.size(), 8u);
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(a.fullScoreBarOfPartBar[i], i) << "bar " << i;
    }

    // [WHEN] Three bars are added at the end of the part only
    insertBarsInOneScoreOnly(part, -1, 3);
    part->doLayout();
    a = PartAligner::align(score.get(), part);

    // [THEN] They are the extra bars, and the part is still in step
    EXPECT_EQ(a.extraBars, (Ints { 8, 9, 10 }));
    EXPECT_TRUE(a.inStep);
}
