/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw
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

#include <memory>
#include <vector>

#include "global/io/buffer.h"

#include "engraving/compat/scoreaccess.h"
#include "engraving/dom/excerpt.h"
#include "engraving/dom/factory.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/part.h"
#include "engraving/dom/staff.h"
#include "engraving/dom/stafftype.h"
#include "engraving/dom/stafftypechange.h"
#include "engraving/editing/editdata.h"
#include "engraving/infrastructure/mscwriter.h"
#include "engraving/rw/mscsaver.h"

using namespace mu::engraving;
using namespace muse;
using namespace muse::io;

// FontDaw (FD-240): deleting a bar whose staff type changes are linked to each other within the score
// (a linked staff in the same part, as a file can have) threw std::out_of_range in
// Score::undoRemoveMeasures: deleting one change deleted its linked twin in the same bar too, and the
// loop went on indexing the bar's elements past their end.
class Engraving_StaffTypeChangeLinkedDeleteTests : public ::testing::Test
{
public:
    static constexpr int NUM_MEASURES = 12;
    static constexpr int STC_MEASURE_IDX = 4; // bar 5

    static std::vector<StaffTypeChange*> staffTypeChanges(const Measure* m)
    {
        std::vector<StaffTypeChange*> result;
        for (EngravingItem* el : m->el()) {
            if (el && el->isStaffTypeChange()) {
                result.push_back(toStaffTypeChange(el));
            }
        }
        return result;
    }

    // Staff 1 with a linked staff 2 in the same part; changes in bar 5 (and bar 8) on staff 1, each
    // with a linked twin on staff 2; a part of that instrument
    std::unique_ptr<MasterScore> createScore(int changesInBar5)
    {
        MasterScore* score = compat::ScoreAccess::createMasterScore(nullptr);
        Part* part = new Part(score);
        score->appendPart(part);
        score->appendStaff(Factory::createStaff(part));
        score->appendMeasures(NUM_MEASURES);

        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        Staff* linked = Factory::createStaff(part);
        linked->setPart(part);
        score->undoInsertStaff(linked, 1, false);
        Excerpt::cloneStaff(score->staff(0), linked);
        score->endCmd();

        auto addLinkedPair = [&score](int measureIdx, int lines) {
            Measure* m = score->crMeasure(measureIdx);
            score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
            StaffTypeChange* stc = Factory::createStaffTypeChange(m);
            stc->setTrack(0);
            score->undoAddElement(stc);
            score->staff(0)->staffType(m->tick())->setLines(lines);
            StaffTypeChange* twin = toStaffTypeChange(stc->linkedClone());
            twin->setTrack(1 * VOICES);
            twin->setOwnershipParent(m);
            score->undoAddElement(twin, /*addToLinkedStaves*/ false);
            score->endCmd();
        };
        for (int i = 0; i < changesInBar5; ++i) {
            addLinkedPair(STC_MEASURE_IDX, 3);
        }
        addLinkedPair(7, 1);

        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ score->parts().front() }, score).front(), false);
        score->endCmd();
        score->doLayout();
        return std::unique_ptr<MasterScore>(score);
    }

    void deleteBar(MasterScore* score, int idx)
    {
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->select(score->crMeasure(idx), SelectType::RANGE, 0);
        score->select(score->crMeasure(idx), SelectType::RANGE, score->nstaves() - 1);
        score->cmdTimeDelete();
        score->endCmd();
    }

    void undoRedo(MasterScore* score, bool undo)
    {
        EditData ed;
        score->undoRedo(undo, &ed);
    }

    // Every change in every score points at its staff's live entry, and the full save succeeds
    void check(MasterScore* score, size_t expectedInMaster, const char* step)
    {
        SCOPED_TRACE(step);
        size_t inMaster = 0;
        for (Score* s : score->scoreList()) {
            for (Measure* m = s->firstMeasure(); m; m = m->nextMeasure()) {
                for (StaffTypeChange* stc : staffTypeChanges(m)) {
                    inMaster += s->isMaster() ? 1 : 0;
                    EXPECT_TRUE(stc->staff()->isStaffTypeStartFrom(m->tick()));
                    EXPECT_EQ(stc->staffType(), stc->staff()->staffType(m->tick()));
                }
            }
        }
        EXPECT_EQ(inMaster, expectedInMaster);

        ByteArray data;
        Buffer buffer(&data);
        MscWriter::Params params;
        params.device = &buffer;
        params.mode = MscIoMode::Zip;
        MscWriter writer(params);
        ASSERT_TRUE(writer.open());
        EXPECT_TRUE(MscSaver(score->iocContext()).writeMscz(score, writer, /*createThumbnail*/ false));
        writer.close();
    }
};

TEST_F(Engraving_StaffTypeChangeLinkedDeleteTests, DeleteABarWithLinkedChanges)
{
    for (int pairs : { 1, 2 }) {
        SCOPED_TRACE(std::to_string(pairs) + " linked pair(s) in the bar");
        std::unique_ptr<MasterScore> score = createScore(pairs);
        ASSERT_EQ(staffTypeChanges(score->crMeasure(STC_MEASURE_IDX)).size(), size_t(2 * pairs));
        const size_t all = 2 * pairs + 2;
        check(score.get(), all, "created");

        // [WHEN] The bar with the linked changes is deleted, undone and redone
        ASSERT_NO_THROW(deleteBar(score.get(), STC_MEASURE_IDX));
        check(score.get(), 2, "deleted");
        undoRedo(score.get(), true);
        check(score.get(), all, "undo");
        EXPECT_EQ(score->staff(0)->staffType(score->crMeasure(STC_MEASURE_IDX)->tick())->lines(), 3);
        undoRedo(score.get(), false);
        check(score.get(), 2, "redo");
    }
}
