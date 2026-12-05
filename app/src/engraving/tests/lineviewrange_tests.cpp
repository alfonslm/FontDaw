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

// The range layout of line view (FD-258).

#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "engraving/dom/chord.h"
#include "engraving/dom/fermata.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/staff.h"
#include "engraving/editing/editclef.h"
#include "engraving/editing/transaction/transaction.h"

#include "utils/scorerw.h"

using namespace mu::engraving;

namespace {
const String VTEST_SCORES = String::fromUtf8(engraving_tests_DATA_ROOT) + u"/../../../vtest/scores/";

Chord* firstChordIn(Measure* m)
{
    for (Segment* s = m ? m->first(SegmentType::ChordRest) : nullptr; s; s = s->next(SegmentType::ChordRest)) {
        for (track_idx_t t = 0; t < VOICES; ++t) {
            EngravingItem* e = s->element(t);
            if (e && e->isChord()) {
                return toChord(e);
            }
        }
    }
    return nullptr;
}

void changeClefAt(MasterScore* score, Chord* c)
{
    Staff* staff = score->staff(c->staffIdx());
    const ClefType now = staff->clef(c->tick());
    score->startCmd(TranslatableString::untranslatable("line view range test"));
    EditClef::undoChangeClef(*score->transactionManager()->currentTransaction(), score, staff, c,
                             now == ClefType::F ? ClefType::G : ClefType::F);
    score->endCmd();
}

std::vector<PointF> fermataPositions(Score* score)
{
    std::vector<PointF> result;
    for (Segment* s = score->firstSegment(SegmentType::ChordRest); s; s = s->next1(SegmentType::ChordRest)) {
        for (EngravingItem* e : s->annotations()) {
            if (e->isFermata()) {
                result.push_back(e->pagePos());
            }
        }
    }
    return result;
}
}

class Engraving_LineViewRangeTests : public ::testing::Test
{
};

// FD-258: a range layout in line view reuses the system, whose staff skylines held the shapes of the
// previous layout, among them ledger lines that this layout deletes and creates again. A fermata
// autoplaced before the skylines were rebuilt read the deleted ledger lines (a heap-use-after-free
// under ASan). The skylines are now emptied when the system is reused, as page view does.
// This test guards the fault only under ASan (the unit-test build): on a release build the position
// check passes with or without the fix, because the fermatas are placed again after createSkylines.
TEST_F(Engraving_LineViewRangeTests, FermataIsNotPlacedAgainstDeletedLedgerLines)
{
    std::unique_ptr<MasterScore> score(ScoreRW::readScore(VTEST_SCORES + u"fermata.mscz", true));
    ASSERT_TRUE(score);
    score->setLayoutMode(LayoutMode::LINE);
    score->doLayout();

    Measure* bar1 = score->firstMeasure();
    Measure* bar2 = bar1 ? bar1->nextMeasure() : nullptr;
    ASSERT_TRUE(firstChordIn(bar1));
    ASSERT_TRUE(firstChordIn(bar2));
    ASSERT_FALSE(fermataPositions(score.get()).empty());

    // [WHEN] the ordinary edits that reached the freed ledger lines: a clef change, its undo, and a clef
    // change in the next bar, each laid out as a range
    changeClefAt(score.get(), firstChordIn(bar1));
    score->undoRedo(true, nullptr);
    changeClefAt(score.get(), firstChordIn(bar2));   // under ASan this layout read freed memory

    // [THEN] the fermatas stand where a full layout puts them
    const std::vector<PointF> afterRange = fermataPositions(score.get());
    score->doLayout();
    const std::vector<PointF> afterFull = fermataPositions(score.get());
    ASSERT_EQ(afterRange.size(), afterFull.size());
    for (size_t i = 0; i < afterRange.size(); ++i) {
        EXPECT_NEAR(afterRange[i].x(), afterFull[i].x(), 0.01) << "fermata " << i;
        EXPECT_NEAR(afterRange[i].y(), afterFull[i].y(), 0.01) << "fermata " << i;
    }
}
