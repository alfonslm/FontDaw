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

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <unistd.h>
#include <vector>

#include "global/io/buffer.h"
#include "global/io/file.h"

#include "engraving/compat/scoreaccess.h"
#include "engraving/dom/chord.h"
#include "engraving/dom/excerpt.h"
#include "engraving/dom/factory.h"
#include "engraving/dom/hairpin.h"
#include "engraving/dom/linkedobjects.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/mscore.h"
#include "engraving/dom/note.h"
#include "engraving/dom/part.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/staff.h"
#include "engraving/dom/stafftype.h"
#include "engraving/dom/stafftypechange.h"
#include "engraving/editing/addremoveelement.h"
#include "engraving/editing/editdata.h"
#include "engraving/editing/repairstafftypechanges.h"
#include "engraving/editing/splitjoinmeasure.h"
#include "engraving/editing/transaction/transaction.h"
#include "engraving/infrastructure/mscwriter.h"
#include "engraving/rw/compat/compatutils.h"
#include "engraving/rw/mscsaver.h"
#include "engraving/rw/rwregister.h"

#include "utils/scorerw.h"

using namespace mu::engraving;
using namespace mu::engraving::compat;
using namespace muse;
using namespace muse::io;

// FontDaw (FD-213): several staff type changes of one staff in one bar share the staff's entry
// for that bar. Inserting or deleting bars, or deleting one of them, used to leave the others
// pointing at a freed entry, and the next save read it (a crash on save on macOS).
class Engraving_StaffTypeChangeDuplicateTests : public ::testing::Test
{
public:
    static constexpr int NUM_MEASURES = 8;
    static constexpr int STC_MEASURE_IDX = 3; // bar 4
    static constexpr size_t ANY_COUNT = size_t(-1);

    std::unique_ptr<MasterScore> createScore()
    {
        MasterScore* score = compat::ScoreAccess::createMasterScore(nullptr);
        Part* part = new Part(score);
        score->appendPart(part);
        score->appendStaff(Factory::createStaff(part));
        score->appendMeasures(NUM_MEASURES);
        return std::unique_ptr<MasterScore>(score);
    }

    // Adds the changes the way a file or the plug-in API does, without the drop's check
    void addStaffTypeChanges(MasterScore* score, int count)
    {
        Measure* m = score->crMeasure(STC_MEASURE_IDX);
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        for (int i = 0; i < count; ++i) {
            StaffTypeChange* stc = Factory::createStaffTypeChange(m);
            stc->setTrack(0);
            score->undoAddElement(stc);
        }
        score->endCmd();
    }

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

    // Every change in every score (master and parts) points at the staff's live entry for its bar
    void expectChangesPointAtLiveEntries(MasterScore* masterScore, size_t expectedCount, const char* step)
    {
        SCOPED_TRACE(step);
        for (Score* score : masterScore->scoreList()) {
            size_t count = 0;
            for (Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
                for (StaffTypeChange* stc : staffTypeChanges(m)) {
                    ++count;
                    Staff* staff = stc->staff();
                    ASSERT_TRUE(staff);
                    if (!m->tick().isZero()) { // the first bar's type is kept outside the list
                        EXPECT_TRUE(staff->isStaffTypeStartFrom(m->tick())) << "bar " << m->measureIndex() + 1;
                    }
                    EXPECT_EQ(stc->staffType(), staff->staffType(m->tick())) << "bar " << m->measureIndex() + 1;
                }
            }
            if (expectedCount != ANY_COUNT) {
                EXPECT_EQ(count, expectedCount) << (score->isMaster() ? "master score" : "part");
            }
        }
    }

    // Writes every score, as a save does (this read the freed entry before the fix)
    void expectScoreWrites(MasterScore* masterScore, const char* step)
    {
        SCOPED_TRACE(step);
        for (Score* score : masterScore->scoreList()) {
            ByteArray data;
            Buffer buffer(&data);
            ASSERT_TRUE(buffer.open(IODevice::WriteOnly));
            EXPECT_TRUE(rw::RWRegister::writer()->writeScore(score, &buffer));
            buffer.close();
            EXPECT_FALSE(data.empty());
        }
    }

    void check(MasterScore* score, size_t expectedCount, const char* step)
    {
        expectChangesPointAtLiveEntries(score, expectedCount, step);
        expectScoreWrites(score, step);
    }

    void undo(MasterScore* score)
    {
        EditData ed;
        score->undoRedo(true, &ed);
    }

    void redo(MasterScore* score)
    {
        EditData ed;
        score->undoRedo(false, &ed);
    }

    void editAndSave(int count)
    {
        // [GIVEN] A staff with `count` staff type changes in bar 4
        std::unique_ptr<MasterScore> score = createScore();
        addStaffTypeChanges(score.get(), count);
        ASSERT_EQ(staffTypeChanges(score->crMeasure(STC_MEASURE_IDX)).size(), size_t(count));
        check(score.get(), count, "added");

        // [WHEN] A bar is inserted before them, undone and redone
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->insertMeasure(score->crMeasure(1));
        score->endCmd();
        ASSERT_EQ(staffTypeChanges(score->crMeasure(STC_MEASURE_IDX + 1)).size(), size_t(count));
        check(score.get(), count, "bar inserted");
        undo(score.get());
        check(score.get(), count, "insert undone");
        redo(score.get());
        check(score.get(), count, "insert redone");

        // [WHEN] A bar before them is deleted, undone and redone
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->deleteMeasures(score->firstMeasure(), score->firstMeasure());
        score->endCmd();
        check(score.get(), count, "bar deleted");
        undo(score.get());
        check(score.get(), count, "delete undone");
        redo(score.get());
        check(score.get(), count, "delete redone");

        // [WHEN] One of them is deleted (the first, the one the bar edits used to re-point), undone and redone
        Measure* m = score->crMeasure(STC_MEASURE_IDX);
        std::vector<StaffTypeChange*> stcs = staffTypeChanges(m);
        ASSERT_EQ(stcs.size(), size_t(count));
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->deleteItem(stcs.front());
        score->endCmd();
        check(score.get(), count - 1, "one change deleted");
        undo(score.get());
        check(score.get(), count, "change delete undone");
        redo(score.get());
        check(score.get(), count - 1, "change delete redone");

        // [WHEN] A bar is inserted before the rest and undone again
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->insertMeasure(score->firstMeasure());
        score->endCmd();
        check(score.get(), count - 1, "bar inserted after the delete");
        undo(score.get());
        check(score.get(), count - 1, "insert undone after the delete");
    }
};

TEST_F(Engraving_StaffTypeChangeDuplicateTests, TwoChangesInOneBarSurviveBarEditsAndSave)
{
    editAndSave(2);
}

TEST_F(Engraving_StaffTypeChangeDuplicateTests, ThreeChangesInOneBarSurviveBarEditsAndSave)
{
    editAndSave(3);
}

TEST_F(Engraving_StaffTypeChangeDuplicateTests, DroppingASecondChangeOnTheSameStaffAndBarIsRefused)
{
    // [GIVEN] A staff with one staff type change in bar 4
    std::unique_ptr<MasterScore> score = createScore();
    addStaffTypeChanges(score.get(), 1);
    Measure* m = score->crMeasure(STC_MEASURE_IDX);

    // [WHEN] Another one is dropped on the same staff and bar
    EditData ed;
    ed.dropElement = Factory::createStaffTypeChange(m);
    ed.track = 0;

    // [THEN] The drop is refused, and dropping anyway adds nothing
    EXPECT_FALSE(m->acceptDrop(ed));

    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    EXPECT_EQ(m->drop(score->transactionManager()->currentOrDummyTransaction(), ed), nullptr);
    score->endCmd();
    EXPECT_EQ(staffTypeChanges(m).size(), 1u);

    // [THEN] A different bar still accepts one
    Measure* next = score->crMeasure(STC_MEASURE_IDX + 1);
    EditData ed2;
    ed2.dropElement = Factory::createStaffTypeChange(next);
    ed2.track = 0;
    EXPECT_TRUE(next->acceptDrop(ed2));
    delete ed2.dropElement;
}

TEST_F(Engraving_StaffTypeChangeDuplicateTests, DuplicatesAreMergedOnLoad)
{
    // [GIVEN] A file with three staff type changes of one staff in bar 4, with 3 lines from there
    std::unique_ptr<MasterScore> score = createScore();
    addStaffTypeChanges(score.get(), 3);
    const Measure* stcMeasure = score->crMeasure(STC_MEASURE_IDX);
    ASSERT_EQ(staffTypeChanges(stcMeasure).size(), 3u);
    score->staff(0)->staffType(stcMeasure->tick())->setLines(3);

    // In the system's temporary directory, removed however the test ends
    struct TempFile {
        std::filesystem::path path = std::filesystem::temp_directory_path()
                                     / ("fontdaw-stafftypechange-duplicates-" + std::to_string(::getpid()) + ".mscx");
        ~TempFile() { std::error_code ec; std::filesystem::remove(path, ec); }
    } tempFile;
    const String path = String::fromStdString(tempFile.path.string());
    ASSERT_TRUE(ScoreRW::saveScore(score.get(), path));

    // [WHEN] It is read
    std::unique_ptr<MasterScore> loaded(ScoreRW::readScore(path, /*isAbsolutePath*/ true));
    ASSERT_TRUE(loaded);

    // [THEN] One change is left in that bar, pointing at the live entry, with the type the file had
    Measure* m = loaded->crMeasure(STC_MEASURE_IDX);
    ASSERT_EQ(staffTypeChanges(m).size(), 1u);
    expectChangesPointAtLiveEntries(loaded.get(), 1, "loaded");
    EXPECT_EQ(loaded->staff(0)->staffType(m->tick())->lines(), 3);

    // [THEN] And the score still survives a bar edit and a save
    loaded->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    loaded->insertMeasure(loaded->firstMeasure());
    loaded->endCmd();
    check(loaded.get(), 1, "loaded, bar inserted");
}

TEST_F(Engraving_StaffTypeChangeDuplicateTests, DeletingTheBarThatHoldsThePair)
{
    // [GIVEN] Two changes in bar 4
    std::unique_ptr<MasterScore> score = createScore();
    addStaffTypeChanges(score.get(), 2);

    // [WHEN] Bar 4 itself is deleted, undone and redone
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->deleteMeasures(score->crMeasure(STC_MEASURE_IDX), score->crMeasure(STC_MEASURE_IDX));
    score->endCmd();
    check(score.get(), 0, "bar with the pair deleted");
    undo(score.get());
    check(score.get(), 2, "delete undone");
    redo(score.get());
    check(score.get(), 0, "delete redone");
    undo(score.get());
    check(score.get(), 2, "delete undone again");

    // [THEN] A bar inserted before them afterwards still leaves them valid
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->insertMeasure(score->firstMeasure());
    score->endCmd();
    check(score.get(), 2, "bar inserted after the undo");
}

TEST_F(Engraving_StaffTypeChangeDuplicateTests, DeletingANonFirstChangeOfThree)
{
    std::unique_ptr<MasterScore> score = createScore();
    addStaffTypeChanges(score.get(), 3);

    // [WHEN] The middle and then the last change are deleted, with a bar inserted in between
    std::vector<StaffTypeChange*> stcs = staffTypeChanges(score->crMeasure(STC_MEASURE_IDX));
    ASSERT_EQ(stcs.size(), 3u);
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->deleteItem(stcs.at(1));
    score->endCmd();
    check(score.get(), 2, "middle change deleted");

    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->insertMeasure(score->firstMeasure());
    score->endCmd();
    check(score.get(), 2, "bar inserted");

    stcs = staffTypeChanges(score->crMeasure(STC_MEASURE_IDX + 1));
    ASSERT_EQ(stcs.size(), 2u);
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->deleteItem(stcs.back());
    score->endCmd();
    check(score.get(), 1, "last change deleted");

    // [THEN] Undoing everything brings all three back, valid
    undo(score.get());
    check(score.get(), 2, "last delete undone");
    undo(score.get());
    check(score.get(), 2, "insert undone");
    undo(score.get());
    check(score.get(), 3, "middle delete undone");
}

TEST_F(Engraving_StaffTypeChangeDuplicateTests, PairInAScoreWithAPart)
{
    // [GIVEN] Two changes in bar 4, then a part of the staff (the part's bar 4 gets both, linked)
    std::unique_ptr<MasterScore> score = createScore();
    addStaffTypeChanges(score.get(), 2);
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ score->parts().front() }, score.get()).front(), false);
    score->endCmd();
    ASSERT_EQ(score->excerpts().size(), 1u);
    check(score.get(), 2, "added");

    // [WHEN] A bar is inserted before them, one of them is deleted, and all is undone
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->insertMeasure(score->firstMeasure());
    score->endCmd();
    check(score.get(), 2, "bar inserted");

    std::vector<StaffTypeChange*> stcs = staffTypeChanges(score->crMeasure(STC_MEASURE_IDX + 1));
    ASSERT_EQ(stcs.size(), 2u);
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->deleteItem(stcs.front());
    score->endCmd();
    // Staff type changes are not linked between score and part, so the part keeps both
    check(score.get(), ANY_COUNT, "one change deleted");

    undo(score.get());
    check(score.get(), 2, "delete undone");
    undo(score.get());
    check(score.get(), 2, "insert undone");
}

// FontDaw (FD-296 dangling-staff-types): a split or join keeps the old bar, with its change, in the undo history. A bar
// inserted before it replaced the staff's entry; undoing the split brought back a change that
// pointed at the freed entry. No duplicates are needed for this.
TEST_F(Engraving_StaffTypeChangeDuplicateTests, SplitThenInsertBeforeThenUndoBoth)
{
    std::unique_ptr<MasterScore> score = createScore();
    addStaffTypeChanges(score.get(), 1);

    // [GIVEN] Notes in bar 4, so that it can be split after the first beat
    Measure* m = score->crMeasure(STC_MEASURE_IDX);
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->setNoteRest(m->first(SegmentType::ChordRest), 0, NoteVal(60), Fraction(1, 4));
    score->setNoteRest(m->first(SegmentType::ChordRest)->next(SegmentType::ChordRest), 0, NoteVal(62), Fraction(1, 4));
    score->endCmd();
    const Fraction splitTick = m->tick() + Fraction(1, 4);

    // [WHEN] Bar 4 is split, a bar is inserted before it, then both are undone and redone
    score->transactionManager()->transaction(TranslatableString::untranslatable("Staff type change tests"), [&](auto& tx) {
        SplitJoinMeasure::splitMeasure(tx, score.get(), splitTick);
    });
    check(score.get(), 1, "split");

    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->insertMeasure(score->crMeasure(1));
    score->endCmd();
    check(score.get(), 1, "bar inserted");

    undo(score.get());
    check(score.get(), 1, "insert undone");
    undo(score.get());
    check(score.get(), 1, "split undone");
    redo(score.get());
    check(score.get(), 1, "split redone");
    redo(score.get());
    check(score.get(), 1, "insert redone");
}

TEST_F(Engraving_StaffTypeChangeDuplicateTests, JoinThenInsertBeforeThenUndoBoth)
{
    std::unique_ptr<MasterScore> score = createScore();
    addStaffTypeChanges(score.get(), 1);

    // [WHEN] Bars 4 and 5 are joined, a bar is inserted before them, then both are undone and redone
    const Fraction tick1 = score->crMeasure(STC_MEASURE_IDX)->tick();
    const Fraction tick2 = score->crMeasure(STC_MEASURE_IDX + 1)->tick();
    score->transactionManager()->transaction(TranslatableString::untranslatable("Staff type change tests"), [&](auto& tx) {
        SplitJoinMeasure::joinMeasures(tx, score.get(), tick1, tick2);
    });
    // [THEN] The joined bar keeps the change of its first bar (a join used to drop it, FD-296)
    check(score.get(), 1, "joined");

    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->insertMeasure(score->crMeasure(1));
    score->endCmd();
    check(score.get(), 1, "bar inserted");

    undo(score.get());
    check(score.get(), 1, "insert undone");
    undo(score.get());
    check(score.get(), 1, "join undone");
    redo(score.get());
    check(score.get(), 1, "join redone");
    redo(score.get());
    check(score.get(), 1, "insert redone");
}

// FontDaw (FD-296): staff type changes do not end a multimeasure rest. The change in the rest's last
// bar is moved onto the rest measure (the first bar's tick) and back, which can erase the entry of
// the first bar's own change.
TEST_F(Engraving_StaffTypeChangeDuplicateTests, ChangesInsideAMultimeasureRest)
{
    std::unique_ptr<MasterScore> score = createScore();

    // [GIVEN] A note in bar 3, so the multimeasure rest starts at bar 4; changes in bars 4 and 8 (its last)
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->setNoteRest(score->crMeasure(2)->first(SegmentType::ChordRest), 0, NoteVal(60), Fraction(1, 4));
    score->endCmd();
    for (int idx : { STC_MEASURE_IDX, NUM_MEASURES - 1 }) {
        Measure* m = score->crMeasure(idx);
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        StaffTypeChange* stc = Factory::createStaffTypeChange(m);
        stc->setTrack(0);
        score->undoAddElement(stc);
        score->endCmd();
    }
    score->doLayout();
    check(score.get(), 2, "added");

    // [WHEN] Multimeasure rests are switched on, then off again, and both are undone
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
    score->endCmd();
    check(score.get(), 2, "multimeasure rests on");

    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->undoChangeStyleVal(Sid::createMultiMeasureRests, false);
    score->endCmd();
    check(score.get(), 2, "multimeasure rests off");

    undo(score.get());
    check(score.get(), 2, "off undone");
    undo(score.get());
    check(score.get(), 2, "on undone");

    // [THEN] The staff types are still at bars 4 and 8, not moved to another bar
    EXPECT_TRUE(score->staff(0)->isStaffTypeStartFrom(score->crMeasure(STC_MEASURE_IDX)->tick()));
    EXPECT_TRUE(score->staff(0)->isStaffTypeStartFrom(score->crMeasure(NUM_MEASURES - 1)->tick()));
}

// FontDaw (FD-296): a join deleted its bars with moveStaffTypeChanges on, which moved the entries of
// later changes back by the joined bar's length, then inserted the joined bar without moving them
// forward again: a later bar's change pointed at an entry at the wrong tick, and a bar inserted
// before re-pointed only the change in the bar at that tick, leaving the later one dangling.
TEST_F(Engraving_StaffTypeChangeDuplicateTests, JoinWithALaterChangeThenInsertBefore)
{
    std::unique_ptr<MasterScore> score = createScore();

    // [GIVEN] A change in bar 6, after the two bars to be joined
    Measure* m6 = score->crMeasure(5);
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    StaffTypeChange* stc = Factory::createStaffTypeChange(m6);
    stc->setTrack(0);
    score->undoAddElement(stc);
    score->endCmd();

    // [WHEN] Bars 4 and 5 are joined, a bar is inserted before them, then both are undone and redone
    const Fraction tick1 = score->crMeasure(STC_MEASURE_IDX)->tick();
    const Fraction tick2 = score->crMeasure(STC_MEASURE_IDX + 1)->tick();
    score->transactionManager()->transaction(TranslatableString::untranslatable("Staff type change tests"), [&](auto& tx) {
        SplitJoinMeasure::joinMeasures(tx, score.get(), tick1, tick2);
    });
    check(score.get(), 1, "joined");

    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->insertMeasure(score->crMeasure(1));
    score->endCmd();
    check(score.get(), 1, "bar inserted");

    undo(score.get());
    check(score.get(), 1, "insert undone");
    undo(score.get());
    check(score.get(), 1, "join undone");
    redo(score.get());
    check(score.get(), 1, "join redone");
    redo(score.get());
    check(score.get(), 1, "insert redone");
}

// FontDaw (FD-231): the vertical continuous view (LayoutMode::SYSTEM) lays out staff type changes in
// PassLayoutIndependentItems before any system but the first exists, and layoutStaffTypeChange read
// its measure's system without a check: a change in a bar outside the first system, or in a bar
// covered by a multimeasure rest, crashed on switching to that view.
class Engraving_StaffTypeChangeViewModeTests : public Engraving_StaffTypeChangeDuplicateTests
{
public:
    static constexpr int MANY_MEASURES = 60;

    std::unique_ptr<MasterScore> createLongScore()
    {
        MasterScore* score = compat::ScoreAccess::createMasterScore(nullptr);
        for (int i = 0; i < 2; ++i) {
            Part* part = new Part(score);
            score->appendPart(part);
            score->appendStaff(Factory::createStaff(part));
        }
        score->appendMeasures(MANY_MEASURES);
        return std::unique_ptr<MasterScore>(score);
    }

    void addChange(MasterScore* score, int measureIdx, staff_idx_t staffIdx, int lines)
    {
        Measure* m = score->crMeasure(measureIdx);
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        StaffTypeChange* stc = Factory::createStaffTypeChange(m);
        stc->setTrack(staffIdx * VOICES);
        score->undoAddElement(stc);
        score->staff(staffIdx)->staffType(m->tick())->setLines(lines);
        score->endCmd();
    }

    void addNote(MasterScore* score, int measureIdx)
    {
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->setNoteRest(score->crMeasure(measureIdx)->first(SegmentType::ChordRest), 0, NoteVal(60), Fraction(1, 4));
        score->endCmd();
    }

    void cycleViewModes(Score* score)
    {
        for (LayoutMode mode : { LayoutMode::PAGE, LayoutMode::SYSTEM, LayoutMode::FLOAT, LayoutMode::SYSTEM, LayoutMode::LINE,
                                 LayoutMode::SYSTEM, LayoutMode::HORIZONTAL_FIXED, LayoutMode::SYSTEM, LayoutMode::PAGE }) {
            SCOPED_TRACE(static_cast<int>(mode));
            score->setLayoutMode(mode);
            score->doLayout();
            EXPECT_EQ(score->layoutMode(), mode);
        }
    }

    void expectLines(MasterScore* score, int measureIdx, staff_idx_t staffIdx, int lines)
    {
        EXPECT_EQ(score->staff(staffIdx)->staffType(score->crMeasure(measureIdx)->tick())->lines(), lines);
    }
};

TEST_F(Engraving_StaffTypeChangeViewModeTests, ChangesOutsideTheFirstSystemSurviveEveryViewMode)
{
    // [GIVEN] A long score with changes far from the first system, on both staves
    std::unique_ptr<MasterScore> score = createLongScore();
    addChange(score.get(), 30, 0, 3);
    addChange(score.get(), 50, 1, 1);

    // [WHEN] The view is switched through every mode, the vertical continuous view in between
    cycleViewModes(score.get());

    // [THEN] Nothing crashed, the changes and their types are unchanged, and the score writes
    check(score.get(), 2, "view modes cycled");
    expectLines(score.get(), 30, 0, 3);
    expectLines(score.get(), 50, 1, 1);
}

TEST_F(Engraving_StaffTypeChangeViewModeTests, ChangesUnderAMultimeasureRestSurviveEveryViewMode)
{
    // [GIVEN] Changes in the first, a middle and the last bar of a multimeasure rest (bars 3–10),
    //         and one inside a later rest, with multimeasure rests on
    std::unique_ptr<MasterScore> score = createLongScore();
    addNote(score.get(), 1);
    addNote(score.get(), 10);
    addChange(score.get(), 2, 0, 3);
    addChange(score.get(), 5, 0, 4);
    addChange(score.get(), 9, 0, 2);
    addChange(score.get(), 40, 1, 1);
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
    score->endCmd();
    ASSERT_TRUE(score->crMeasure(2)->mmRest());

    // [WHEN] The view is switched through every mode
    cycleViewModes(score.get());

    // [THEN] Nothing crashed, the changes and their types are unchanged, and the score writes
    check(score.get(), 4, "view modes cycled with multimeasure rests");
    expectLines(score.get(), 2, 0, 3);
    expectLines(score.get(), 5, 0, 4);
    expectLines(score.get(), 9, 0, 2);
    expectLines(score.get(), 40, 1, 1);
}

TEST_F(Engraving_StaffTypeChangeViewModeTests, ChangesInAPartWithMultimeasureRestsSurviveEveryViewMode)
{
    // [GIVEN] Changes in the score, then a part of the first staff with multimeasure rests on
    std::unique_ptr<MasterScore> score = createLongScore();
    addNote(score.get(), 1);
    addChange(score.get(), 5, 0, 3);
    addChange(score.get(), 45, 0, 1);
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ score->parts().front() }, score.get()).front(), false);
    score->endCmd();
    ASSERT_EQ(score->excerpts().size(), 1u);
    Score* part = score->excerpts().front()->excerptScore();
    ASSERT_TRUE(part);
    part->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    part->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
    part->endCmd();

    // [WHEN] The part's view is switched through every mode, then the score's
    cycleViewModes(part);
    cycleViewModes(score.get());

    // [THEN] Nothing crashed and every score writes
    check(score.get(), 2, "view modes cycled in a part");
    expectLines(score.get(), 5, 0, 3);
    expectLines(score.get(), 45, 0, 1);
}

// FontDaw (FD-231): shaped like the score of the Mac crash: keyswitch-like staff type changes on one
// staff (29, some bars with two or three), one each on three other staves, 69 bars inserted before
// them, a part with multimeasure rests; then the owner's steps (Page, Draft = Page, Continuous
// horizontal) and the vertical continuous view the crash report shows.
TEST_F(Engraving_StaffTypeChangeViewModeTests, ScoreShapedLikeTheCrashReport)
{
    MasterScore* raw = compat::ScoreAccess::createMasterScore(nullptr);
    std::unique_ptr<MasterScore> score(raw);
    for (int i = 0; i < 4; ++i) {
        Part* part = new Part(raw);
        score->appendPart(part);
        score->appendStaff(Factory::createStaff(part));
    }
    score->appendMeasures(120);

    // 20 bars with one change on staff 1, 3 more bars with two and 1 with three (29), and one each
    // on the three other staves: 32
    int lines = 1;
    for (int idx = 18; idx < 98; idx += 4) {
        addChange(score.get(), idx, 0, lines);
        lines = lines % 5 + 1;
    }
    for (int idx : { 20, 28, 40 }) {
        addChange(score.get(), idx, 0, 2);
        addChange(score.get(), idx, 0, 3);
    }
    for (int i = 0; i < 3; ++i) {
        addChange(score.get(), 44, 0, 4);
    }
    addChange(score.get(), 30, 1, 1);
    addChange(score.get(), 60, 2, 1);
    addChange(score.get(), 90, 3, 1);
    addNote(score.get(), 10);

    // 69 bars inserted before them
    for (int i = 0; i < 69; ++i) {
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->insertMeasure(score->crMeasure(5));
        score->endCmd();
    }
    check(score.get(), 32, "bars inserted");

    // A part of the first staff, with multimeasure rests
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ score->parts().front() }, score.get()).front(), false);
    score->endCmd();
    Score* part = score->excerpts().front()->excerptScore();
    ASSERT_TRUE(part);
    part->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    part->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
    part->endCmd();

    // The owner's steps: Page, Draft (laid out as Page), Continuous horizontal
    for (Score* s : std::vector<Score*> { score.get(), part }) {
        for (LayoutMode mode : { LayoutMode::PAGE, LayoutMode::PAGE, LayoutMode::LINE }) {
            s->setLayoutMode(mode);
            s->doLayout();
        }
    }
    check(score.get(), ANY_COUNT, "page, draft, continuous horizontal");

    // The view the crash report shows: Continuous vertical, from there and back
    for (Score* s : std::vector<Score*> { score.get(), part }) {
        for (LayoutMode mode : { LayoutMode::SYSTEM, LayoutMode::LINE, LayoutMode::SYSTEM, LayoutMode::PAGE }) {
            s->setLayoutMode(mode);
            s->doLayout();
        }
    }
    check(score.get(), ANY_COUNT, "continuous vertical");
    expectLines(score.get(), 44 + 69, 0, 4);
}

// FontDaw (FD-240): deleting bars, then saving, in a score with staff type
// changes like the owner's (several per bar, a part with multimeasure rests). After every step:
// every change points at a live entry and every score writes; the staff's list has an entry exactly
// at the bars with a change (the file holds only the changes, so a list entry without one is lost
// on saving, and a change without an entry writes another bar's type); and saving and reading the
// score back gives every bar the same staff type.
class Engraving_StaffTypeChangeDeleteTests : public Engraving_StaffTypeChangeViewModeTests
{
public:
    static std::set<int> entryTicks(const Staff* staff)
    {
        std::set<int> ticks;
        int t = 0;
        for (;;) {
            const int next = staff->staffTypeRange(Fraction::fromTicks(t)).second;
            if (next < 0) {
                break;
            }
            ticks.insert(next);
            t = next;
        }
        return ticks;
    }

    static std::set<int> changeTicks(const Score* score, staff_idx_t staffIdx)
    {
        std::set<int> ticks;
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            if (m->tick().isZero()) {
                continue;
            }
            for (const StaffTypeChange* stc : staffTypeChanges(m)) {
                if (stc->staffIdx() == staffIdx) {
                    ticks.insert(m->tick().ticks());
                }
            }
        }
        return ticks;
    }

    static std::vector<int> linesPerBar(const Score* score, staff_idx_t staffIdx)
    {
        std::vector<int> lines;
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            lines.push_back(score->staff(staffIdx)->staffType(m->tick())->lines());
        }
        return lines;
    }

    void verify(MasterScore* score, const char* step)
    {
        SCOPED_TRACE(step);
        check(score, ANY_COUNT, step);

        for (Score* s : score->scoreList()) {
            for (staff_idx_t idx = 0; idx < s->nstaves(); ++idx) {
                EXPECT_EQ(entryTicks(s->staff(idx)), changeTicks(s, idx))
                    << (s->isMaster() ? "master" : "part") << ", staff " << idx + 1 << ": list entries vs. changes";
            }
        }

        // Saved and read back, every bar keeps its staff type
        struct TempFile {
            std::filesystem::path path = std::filesystem::temp_directory_path()
                                         / ("fontdaw-stc-delete-" + std::to_string(::getpid()) + ".mscx");
            ~TempFile() { std::error_code ec; std::filesystem::remove(path, ec); }
        } tempFile;
        const String path = String::fromStdString(tempFile.path.string());
        ASSERT_TRUE(ScoreRW::saveScore(score, path));
        std::unique_ptr<MasterScore> loaded(ScoreRW::readScore(path, /*isAbsolutePath*/ true));
        ASSERT_TRUE(loaded);
        for (staff_idx_t idx = 0; idx < score->nstaves(); ++idx) {
            EXPECT_EQ(linesPerBar(loaded.get(), idx), linesPerBar(score, idx)) << "staff " << idx + 1 << " after saving and reading";
        }
    }

    // The "Delete measures" command: a range selection over all staves, then cmdTimeDelete
    void deleteBars(Score* score, int firstIdx, int lastIdx)
    {
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        // Bars by the master score's bar index; as in the UI, a bar under a multimeasure rest is
        // selected through the rest
        auto bar = [score](int idx) {
            return score->tick2measure(score->masterScore()->crMeasure(idx)->tick())->coveringMMRestOrThis();
        };
        score->select(bar(firstIdx), SelectType::RANGE, 0);
        score->select(bar(lastIdx), SelectType::RANGE, score->nstaves() - 1);
        score->cmdTimeDelete();
        score->endCmd();
    }

    std::unique_ptr<MasterScore> createOwnerLikeScore(bool withPart)
    {
        std::unique_ptr<MasterScore> score = createLongScore();
        // notes that end the multimeasure rests, so the rests are a few bars long as in a real part
        for (int idx : { 1, 9, 11, 13, 16, 25, 33 }) {
            addNote(score.get(), idx);
        }
        addChange(score.get(), 10, 0, 3);
        addChange(score.get(), 12, 0, 1);
        addChange(score.get(), 12, 0, 2);                   // a pair
        addChange(score.get(), 14, 0, 4);
        addChange(score.get(), 14, 0, 4);
        addChange(score.get(), 14, 0, 5);                   // three
        addChange(score.get(), 15, 0, 1);
        addChange(score.get(), 20, 1, 3);
        addChange(score.get(), 30, 0, 2);
        addChange(score.get(), 31, 1, 4);
        if (withPart) {
            score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
            score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ score->parts().front() }, score.get()).front(), false);
            score->endCmd();
            Score* part = score->excerpts().front()->excerptScore();
            part->startCmd(TranslatableString::untranslatable("Staff type change tests"));
            part->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
            part->endCmd();
            part->doLayout();
        }
        score->doLayout();
        return score;
    }
};

TEST_F(Engraving_StaffTypeChangeDeleteTests, DeleteTheBarsThatHoldChanges)
{
    std::unique_ptr<MasterScore> score = createOwnerLikeScore(true);
    verify(score.get(), "created");

    deleteBars(score.get(), 12, 12);                    // the pair
    verify(score.get(), "bar with a pair deleted");
    deleteBars(score.get(), 13, 13);                    // the three (now bar 14)
    verify(score.get(), "bar with three deleted");
    undo(score.get());
    verify(score.get(), "undo");
    undo(score.get());
    verify(score.get(), "undo again");
    redo(score.get());
    verify(score.get(), "redo");
    redo(score.get());
    verify(score.get(), "redo again");
}

TEST_F(Engraving_StaffTypeChangeDeleteTests, DeleteARangeAcrossChanges)
{
    std::unique_ptr<MasterScore> score = createOwnerLikeScore(true);
    deleteBars(score.get(), 11, 16);
    verify(score.get(), "bars 12-17 deleted");
    undo(score.get());
    verify(score.get(), "undo");
    redo(score.get());
    verify(score.get(), "redo");
}

TEST_F(Engraving_StaffTypeChangeDeleteTests, DeleteBarsBeforeChanges)
{
    std::unique_ptr<MasterScore> score = createOwnerLikeScore(true);
    deleteBars(score.get(), 3, 5);
    verify(score.get(), "bars 4-6 deleted");
    deleteBars(score.get(), 0, 0);
    verify(score.get(), "bar 1 deleted");
    undo(score.get());
    verify(score.get(), "undo bar 1");
    undo(score.get());
    verify(score.get(), "undo bars 4-6");
}

TEST_F(Engraving_StaffTypeChangeDeleteTests, DeleteTheBarBeforeAChangeAtTheStart)
{
    // A change in bar 2; bar 1 is deleted, so the change ends up in the first bar
    std::unique_ptr<MasterScore> score = createLongScore();
    addChange(score.get(), 1, 0, 3);
    addChange(score.get(), 5, 0, 1);
    verify(score.get(), "created");
    const std::vector<int> linesBefore = linesPerBar(score.get(), 0);
    ASSERT_EQ(linesBefore.at(0), 5);
    ASSERT_EQ(linesBefore.at(1), 3);
    deleteBars(score.get(), 0, 0);
    verify(score.get(), "bar 1 deleted");
    EXPECT_EQ(linesPerBar(score.get(), 0).at(0), 3) << "the old bar 2 is now bar 1";
    undo(score.get());
    verify(score.get(), "undo");
    EXPECT_EQ(linesPerBar(score.get(), 0), linesBefore) << "undo restores every bar's staff type";
    redo(score.get());
    verify(score.get(), "redo");
}

TEST_F(Engraving_StaffTypeChangeDeleteTests, InsertThenDelete)
{
    std::unique_ptr<MasterScore> score = createOwnerLikeScore(true);
    for (int i = 0; i < 5; ++i) {
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->insertMeasure(score->crMeasure(5));
        score->endCmd();
    }
    verify(score.get(), "5 bars inserted");
    deleteBars(score.get(), 5, 9);
    verify(score.get(), "the inserted bars deleted");
    deleteBars(score.get(), 14, 14);
    verify(score.get(), "bar with the pair deleted");
    undo(score.get());
    undo(score.get());
    verify(score.get(), "two undos");
}

TEST_F(Engraving_StaffTypeChangeDeleteTests, DeleteInThePart)
{
    std::unique_ptr<MasterScore> score = createOwnerLikeScore(true);
    Score* part = score->excerpts().front()->excerptScore();
    ASSERT_TRUE(part);
    deleteBars(part, 12, 12);
    verify(score.get(), "bar with a pair deleted in the part");
    deleteBars(part, 3, 8);
    verify(score.get(), "bars before them deleted in the part");
    undo(score.get());
    verify(score.get(), "undo");
}

// FontDaw (FD-240): the owner's order on RC2 crashed in the save, on a part's thread: insert a bar
// early, save, split and join with undo, delete a bar, save. Every save is the full one (MscSaver,
// parts on their own threads).
class Engraving_StaffTypeChangeOwnerOrderTests : public Engraving_StaffTypeChangeDeleteTests
{
public:
    struct TempFile {
        std::filesystem::path path;
        explicit TempFile(const std::string& name)
            : path(std::filesystem::temp_directory_path() / ("fontdaw-" + name + "-" + std::to_string(::getpid()) + ".mscz")) {}
        ~TempFile() { std::error_code ec; std::filesystem::remove(path, ec); }
    };

    static void fullSave(MasterScore* score, const std::filesystem::path* toFile = nullptr)
    {
        ByteArray data;
        {
            Buffer buffer(&data);
            MscWriter::Params params;
            params.device = &buffer;
            params.mode = MscIoMode::Zip;
            MscWriter writer(params);
            ASSERT_TRUE(writer.open());
            EXPECT_TRUE(MscSaver(score->iocContext()).writeMscz(score, writer, /*createThumbnail*/ false));
            writer.close();
        }
        if (toFile) {
            ASSERT_TRUE(muse::io::File::writeFile(String::fromStdString(toFile->string()), data));
        }
    }

    // Every change points at its staff's type for its bar: its own entry, or the first type when
    // the bar has no entry of its own (after an insert at tick 0)
    void expectChangesPointAtLiveEntriesOrFirstType(MasterScore* masterScore, const char* step)
    {
        SCOPED_TRACE(step);
        for (Score* s : masterScore->scoreList()) {
            for (Measure* m = s->firstMeasure(); m; m = m->nextMeasure()) {
                for (StaffTypeChange* stc : staffTypeChanges(m)) {
                    EXPECT_EQ(stc->staffType(), stc->staff()->staffType(m->tick()))
                        << (s->isMaster() ? "master" : "part") << ", bar " << m->measureIndex() + 1;
                }
            }
        }
    }

    // Every staff type change held by a multimeasure rest points at its staff's live entry
    void expectRestHeldChangesPointAtEntries(MasterScore* masterScore, const char* step)
    {
        SCOPED_TRACE(step);
        for (Score* s : masterScore->scoreList()) {
            for (Measure* m = s->firstMeasure(); m; m = m->nextMeasure()) {
                if (!m->mmRest()) {
                    continue;
                }
                for (StaffTypeChange* stc : staffTypeChanges(m->mmRest())) {
                    EXPECT_EQ(stc->staffType(), stc->staff()->staffType(m->mmRest()->tick()))
                        << (s->isMaster() ? "master" : "part") << ", rest at bar " << m->measureIndex() + 1;
                }
            }
        }
    }

    void transaction(MasterScore* score, const std::function<void(Transaction&)>& f)
    {
        score->transactionManager()->transaction(TranslatableString::untranslatable("Staff type change tests"), f);
    }

    // insert early, save, split and undo, join and undo, delete bar `deleteIdx`, save
    void ownerOrder(int splitIdx, int joinIdx, int deleteIdx)
    {
        SCOPED_TRACE("split " + std::to_string(splitIdx) + ", join " + std::to_string(joinIdx)
                     + ", delete " + std::to_string(deleteIdx));
        std::unique_ptr<MasterScore> score = createOwnerLikeScore(true);
        ASSERT_EQ(score->excerpts().size(), 1u);

        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->insertMeasure(score->crMeasure(2));
        score->endCmd();
        fullSave(score.get());
        fullSave(score.get());

        if (splitIdx >= 0) {
            Measure* m = score->crMeasure(splitIdx);
            const Fraction splitTick = m->tick() + Fraction(1, 4);
            if (m->tick2segment(splitTick, SegmentType::ChordRest)) {
                transaction(score.get(), [&](Transaction& tx) { SplitJoinMeasure::splitMeasure(tx, score.get(), splitTick); });
                fullSave(score.get());
                undo(score.get());
            }
        }
        if (joinIdx >= 0) {
            const Fraction t1 = score->crMeasure(joinIdx)->tick();
            const Fraction t2 = score->crMeasure(joinIdx + 1)->tick();
            transaction(score.get(), [&](Transaction& tx) { SplitJoinMeasure::joinMeasures(tx, score.get(), t1, t2); });
            fullSave(score.get());
            undo(score.get());
        }
        check(score.get(), ANY_COUNT, "after split/join and undo");

        deleteBars(score.get(), deleteIdx, deleteIdx);
        check(score.get(), ANY_COUNT, "after the delete");
        fullSave(score.get());
        fullSave(score.get());
    }
};

TEST_F(Engraving_StaffTypeChangeOwnerOrderTests, InsertSaveSplitJoinUndoDeleteSave)
{
    // changes (after the insert) in bars 12, 14 (pair), 16 (three), 17, 32; staff 2 in 22, 33
    // a subset of the 63 orders tried in the investigation (all passed), to keep the run short
    for (int splitIdx : { -1, 11 }) {
        for (int joinIdx : { 15 }) {
            for (int deleteIdx : { 0, 13, 15, 31 }) {
                ownerOrder(splitIdx, joinIdx, deleteIdx);
            }
        }
    }
}

TEST_F(Engraving_StaffTypeChangeOwnerOrderTests, DeleteBarOneBeforeAChangeWithAPartAndFullSaves)
{
    // FOUND 1 with a part and the full save: a change in bar 2 (and later ones), bar 1 or bars 1-3
    // deleted, then undo, redo, undo, each followed by a full save
    for (int lastIdx : { 0, 2 }) {
        SCOPED_TRACE("delete bars 1-" + std::to_string(lastIdx + 1));
        std::unique_ptr<MasterScore> score = createLongScore();
        addNote(score.get(), 4);
        addChange(score.get(), 1, 0, 3);
        addChange(score.get(), 3, 0, 2);
        addChange(score.get(), 8, 0, 1);
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ score->parts().front() }, score.get()).front(), false);
        score->endCmd();
        Score* part = score->excerpts().front()->excerptScore();
        part->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        part->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
        part->endCmd();

        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->insertMeasure(score->crMeasure(5));
        score->endCmd();
        fullSave(score.get());

        deleteBars(score.get(), 0, lastIdx);
        check(score.get(), ANY_COUNT, "deleted");
        fullSave(score.get());
        undo(score.get());
        check(score.get(), ANY_COUNT, "undo");
        fullSave(score.get());
        redo(score.get());
        check(score.get(), ANY_COUNT, "redo");
        fullSave(score.get());
        undo(score.get());
        check(score.get(), ANY_COUNT, "undo again");
        fullSave(score.get());
        undo(score.get()); // the insert
        check(score.get(), ANY_COUNT, "insert undone");
        fullSave(score.get());
    }
}

TEST_F(Engraving_StaffTypeChangeOwnerOrderTests, DeleteFromBarOneWhenBarOneHoldsAChange)
{
    // Bar 1 itself holds a change (2 lines), bar 2 one (3 lines), bar 6 one (1 line); bar 1, or
    // bars 1-3, deleted; undo, redo, undo, each with a full save. After the undo the first type is
    // bar 1's change's type again, and every change points at its own entry
    for (int lastIdx : { 0, 2 }) {
        SCOPED_TRACE("delete bars 1-" + std::to_string(lastIdx + 1));
        std::unique_ptr<MasterScore> score = createLongScore();
        addNote(score.get(), 4);
        addChange(score.get(), 0, 0, 2);
        addChange(score.get(), 1, 0, 3);
        addChange(score.get(), 5, 0, 1);
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ score->parts().front() }, score.get()).front(), false);
        score->endCmd();
        const std::vector<int> linesBefore = linesPerBar(score.get(), 0);
        ASSERT_EQ(linesBefore.at(0), 2);
        ASSERT_EQ(linesBefore.at(1), 3);
        ASSERT_EQ(linesBefore.at(5), 1);
        fullSave(score.get());

        deleteBars(score.get(), 0, lastIdx);
        verify(score.get(), "deleted");
        fullSave(score.get());
        undo(score.get());
        verify(score.get(), "undo");
        EXPECT_EQ(linesPerBar(score.get(), 0), linesBefore) << "after the undo";
        fullSave(score.get());
        redo(score.get());
        verify(score.get(), "redo");
        fullSave(score.get());
        undo(score.get());
        verify(score.get(), "undo again");
        EXPECT_EQ(linesPerBar(score.get(), 0), linesBefore) << "after the second undo";
        fullSave(score.get());
    }
}

TEST_F(Engraving_StaffTypeChangeOwnerOrderTests, SplitAndJoinAroundADeleteFromBarOne)
{
    // A split (and a join) with nothing moved onto the first bar, then a deletion from bar 1 that
    // does move a type onto it, then undo of all: covers the command with and without a kept type
    for (bool join : { false, true }) {
        SCOPED_TRACE(join ? "join" : "split");
        std::unique_ptr<MasterScore> score = createLongScore();
        addNote(score.get(), 4);
        addNote(score.get(), 8);
        addChange(score.get(), 1, 0, 3);
        addChange(score.get(), 8, 0, 1);
        const std::vector<int> linesBefore = linesPerBar(score.get(), 0);

        if (join) {
            const Fraction t1 = score->crMeasure(8)->tick();
            const Fraction t2 = score->crMeasure(9)->tick();
            transaction(score.get(), [&](Transaction& tx) { SplitJoinMeasure::joinMeasures(tx, score.get(), t1, t2); });
        } else {
            const Fraction splitTick = score->crMeasure(8)->tick() + Fraction(1, 4);
            transaction(score.get(), [&](Transaction& tx) { SplitJoinMeasure::splitMeasure(tx, score.get(), splitTick); });
        }
        verify(score.get(), "split or join");
        fullSave(score.get());

        deleteBars(score.get(), 0, 0);
        verify(score.get(), "bar 1 deleted");
        fullSave(score.get());

        undo(score.get());
        verify(score.get(), "delete undone");
        undo(score.get());
        verify(score.get(), "split or join undone");
        EXPECT_EQ(linesPerBar(score.get(), 0), linesBefore);
        fullSave(score.get());
        redo(score.get());
        redo(score.get());
        verify(score.get(), "both redone");
        fullSave(score.get());
    }
}

// FontDaw (FD-240): the owner's RC2 crash order: insert a bar at bar 1, save, undo (which removes the
// bar at tick 0), save. (A change in old bar 1 has no list entry after the insert, by upstream's
// design: an insert at tick 0 leaves the first type at tick 0, so the count of list entries is not
// checked here.) A two-staff instrument (like a drum set with a pitched staff) whose second
// staff has staff type changes near the start, a part of it, and a second instrument
TEST_F(Engraving_StaffTypeChangeOwnerOrderTests, InsertAtBarOneSaveUndoSave)
{
    for (bool changeInBarOne : { false, true }) {
        for (bool partWithoutChanges : { false, true }) {
            SCOPED_TRACE(std::string(changeInBarOne ? "change in bar 1" : "no change in bar 1")
                         + (partWithoutChanges ? ", part without changes" : ", part with changes"));
            MasterScore* raw = compat::ScoreAccess::createMasterScore(nullptr);
            std::unique_ptr<MasterScore> score(raw);
            Part* drums = new Part(raw);
            score->appendPart(drums);
            score->appendStaff(Factory::createStaff(drums));
            score->appendStaff(Factory::createStaff(drums));
            Part* other = new Part(raw);
            score->appendPart(other);
            score->appendStaff(Factory::createStaff(other));
            score->appendMeasures(40);
            addNote(score.get(), 2);

            if (changeInBarOne) {
                addChange(score.get(), 0, 1, 1);
            }
            addChange(score.get(), 1, 1, 3);
            addChange(score.get(), 3, 1, 2);
            addChange(score.get(), 10, 1, 4);

            score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
            score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ drums }, score.get()).front(), false);
            score->endCmd();
            Score* part = score->excerpts().front()->excerptScore();
            if (partWithoutChanges) {
                for (Measure* m = part->firstMeasure(); m; m = m->nextMeasure()) {
                    for (StaffTypeChange* stc : staffTypeChanges(m)) {
                        stc->unlink();
                        part->removeElement(stc);
                        delete stc;
                    }
                }
            }
            score->doLayout();
            const std::vector<int> linesBefore = linesPerBar(score.get(), 1);
            fullSave(score.get());

            score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
            score->insertMeasure(score->firstMeasure());
            score->endCmd();
            expectChangesPointAtLiveEntriesOrFirstType(score.get(), "bar inserted at bar 1");
            expectScoreWrites(score.get(), "bar inserted at bar 1");
            fullSave(score.get());

            undo(score.get());
            check(score.get(), ANY_COUNT, "insert undone");
            EXPECT_EQ(linesPerBar(score.get(), 1), linesBefore) << "after the undo";
            fullSave(score.get());

            redo(score.get());
            expectChangesPointAtLiveEntriesOrFirstType(score.get(), "insert redone");
            fullSave(score.get());
            undo(score.get());
            check(score.get(), ANY_COUNT, "undone again");
            fullSave(score.get());
        }
    }
}

// FontDaw (FD-240): the same with the UI's command for "Insert measures before" the first bar
// (NotationInteraction::addBoxes: Score::insertMeasure(MEASURE, first bar) without rests, moving
// signatures and clefs), laid out in Continuous horizontal (LINE) and in Page view, from the score
// and from the part
TEST_F(Engraving_StaffTypeChangeOwnerOrderTests, InsertBeforeBarOneCommandUndoSave)
{
    for (LayoutMode mode : { LayoutMode::LINE, LayoutMode::PAGE }) {
        for (bool fromPart : { false, true }) {
            for (bool changeInBarOne : { false, true }) {
                SCOPED_TRACE(std::string(mode == LayoutMode::LINE ? "LINE" : "PAGE") + (fromPart ? ", from the part" : ", from the score")
                             + (changeInBarOne ? ", change in bar 1" : ""));
                MasterScore* raw = compat::ScoreAccess::createMasterScore(nullptr);
                std::unique_ptr<MasterScore> score(raw);
                Part* drums = new Part(raw);
                score->appendPart(drums);
                score->appendStaff(Factory::createStaff(drums));
                score->appendStaff(Factory::createStaff(drums));
                Part* drums2 = new Part(raw);
                score->appendPart(drums2);
                score->appendStaff(Factory::createStaff(drums2));
                score->appendStaff(Factory::createStaff(drums2));
                score->appendMeasures(40);
                addNote(score.get(), 2);
                if (changeInBarOne) {
                    addChange(score.get(), 0, 1, 1);
                }
                addChange(score.get(), 1, 1, 3);
                addChange(score.get(), 3, 1, 2);
                addChange(score.get(), 10, 1, 4);

                for (Part* p : { drums, drums2 }) {
                    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
                    score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ p }, score.get()).front(), false);
                    score->endCmd();
                }
                for (Score* s : score->scoreList()) {
                    s->setLayoutMode(mode);
                    s->doLayout();
                }
                fullSave(score.get());

                Score* target = fromPart ? score->excerpts().front()->excerptScore() : static_cast<Score*>(score.get());
                Score::InsertMeasureOptions options;
                options.createMeasureRests = false;
                options.moveSignaturesClef = true;
                options.needDeselectAll = false;
                options.cloneBoxToAllParts = true;
                target->startCmd(TranslatableString::untranslatable("Staff type change tests"));
                target->insertMeasure(ElementType::MEASURE, target->measure(0), options);
                target->endCmd();
                for (Score* s : score->scoreList()) {
                    EXPECT_EQ(s->nmeasures(), 41) << (s->isMaster() ? "master" : "part");
                }
                expectChangesPointAtLiveEntriesOrFirstType(score.get(), "inserted before bar 1");
                fullSave(score.get());

                undo(score.get());
                check(score.get(), ANY_COUNT, "insert undone");
                fullSave(score.get());
                redo(score.get());
                expectChangesPointAtLiveEntriesOrFirstType(score.get(), "insert redone");
                fullSave(score.get());
                undo(score.get());
                check(score.get(), ANY_COUNT, "undone again");
                fullSave(score.get());
            }
        }
    }
}

// FontDaw (FD-240): the RC2 save crash. A part with multimeasure rests on, and a staff type change
// held by a rest measure (a file saved before #471 can hold one: the 5.0 format writes and reads the
// rest measures with their elements). "Insert measures before" bar 1 moves the staff's type entries;
// the changes in the bars were re-pointed, the one in the rest measure was not, and the part's save
// thread (which writes each bar's rest measure) read the freed entry.
TEST_F(Engraving_StaffTypeChangeOwnerOrderTests, ChangeHeldByAMultimeasureRestInsertBeforeBarOneUndoSave)
{
    for (int minEmpty : { 2, 1 }) {
        SCOPED_TRACE("rests of at least " + std::to_string(minEmpty) + " bar(s)");
        MasterScore* raw = compat::ScoreAccess::createMasterScore(nullptr);
        std::unique_ptr<MasterScore> score(raw);
        Part* drums = new Part(raw);
        score->appendPart(drums);
        score->appendStaff(Factory::createStaff(drums));
        score->appendStaff(Factory::createStaff(drums));
        Part* other = new Part(raw);
        score->appendPart(other);
        score->appendStaff(Factory::createStaff(other));
        score->appendMeasures(30);
        // notes in bars 2 and 6 (and 4 for one-bar rests), so the part's rests are short
        addNote(score.get(), 1);
        addNote(score.get(), 5);
        if (minEmpty == 1) {
            addNote(score.get(), 3);
        }
        addChange(score.get(), 8, 1, 3);    // an ordinary change later on, on the second staff

        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ drums }, score.get()).front(), false);
        score->endCmd();
        Score* part = score->excerpts().front()->excerptScore();
        part->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        part->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
        part->undoChangeStyleVal(Sid::minEmptyMeasures, minEmpty);
        part->endCmd();
        part->doLayout();

        // the rest measure covering bar 3, with a change on the second staff, as the reader adds it
        Measure* underlying = part->tick2measure(score->crMeasure(2)->tick());
        ASSERT_TRUE(underlying);
        Measure* mmRest = underlying->mmRest();
        ASSERT_TRUE(mmRest) << "bar 3 is under a multimeasure rest in the part";
        StaffTypeChange* held = Factory::createStaffTypeChange(mmRest);
        held->setTrack(1 * VOICES);
        mmRest->add(held);

        const bool testMode = MScore::testMode;
        MScore::testMode = false; // as in the app: parts are saved on their own threads
        expectRestHeldChangesPointAtEntries(score.get(), "created");
        fullSave(score.get());

        Score::InsertMeasureOptions options;
        options.createMeasureRests = false;
        options.moveSignaturesClef = true;
        options.needDeselectAll = false;
        options.cloneBoxToAllParts = true;
        Score* asScore = score.get(); // the UI calls Score::insertMeasure(type, …)
        asScore->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        asScore->insertMeasure(ElementType::MEASURE, asScore->measure(0), options);
        asScore->endCmd();
        expectRestHeldChangesPointAtEntries(score.get(), "inserted before bar 1");
        fullSave(score.get());

        undo(score.get());
        expectRestHeldChangesPointAtEntries(score.get(), "undo");
        fullSave(score.get());
        redo(score.get());
        expectRestHeldChangesPointAtEntries(score.get(), "redo");
        fullSave(score.get());
        undo(score.get());
        expectRestHeldChangesPointAtEntries(score.get(), "undo again");
        fullSave(score.get());

        // [THEN] Deleting the bars under that rest deletes its change too, and leaves no stray entry
        deleteBars(score.get(), 2, 4);
        expectRestHeldChangesPointAtEntries(score.get(), "bars under the rest deleted");
        for (Score* s : score->scoreList()) {
            EXPECT_EQ(entryTicks(s->staff(1)), changeTicks(s, 1)) << (s->isMaster() ? "master" : "part") << ": entries vs. changes";
        }
        fullSave(score.get());
        undo(score.get());
        expectRestHeldChangesPointAtEntries(score.get(), "delete undone");
        fullSave(score.get());
        MScore::testMode = testMode;
    }
}

TEST_F(Engraving_StaffTypeChangeOwnerOrderTests, ChangeHeldByAMultimeasureRestIsMovedToItsBarOnLoad)
{
    // [GIVEN] A file whose multimeasure rest (bars 3-5) holds a staff type change (4 lines)
    std::unique_ptr<MasterScore> score = createLongScore();
    addNote(score.get(), 1);
    addNote(score.get(), 5);
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
    score->endCmd();
    score->doLayout();
    Measure* mmRest = score->crMeasure(2)->mmRest();
    ASSERT_TRUE(mmRest);
    ASSERT_EQ(mmRest->mmRestLast(), score->crMeasure(4));
    StaffTypeChange* held = Factory::createStaffTypeChange(mmRest);
    held->setTrack(0);
    mmRest->add(held);
    score->staff(0)->staffType(mmRest->tick())->setLines(4);

    struct TempFile {
        std::filesystem::path path = std::filesystem::temp_directory_path()
                                     / ("fontdaw-stc-mmrest-" + std::to_string(::getpid()) + ".mscx");
        ~TempFile() { std::error_code ec; std::filesystem::remove(path, ec); }
    } tempFile;
    const String path = String::fromStdString(tempFile.path.string());
    ASSERT_TRUE(ScoreRW::saveScore(score.get(), path));

    // [WHEN] It is read
    std::unique_ptr<MasterScore> loaded(ScoreRW::readScore(path, /*isAbsolutePath*/ true));
    ASSERT_TRUE(loaded);

    // [THEN] No rest measure holds a change; it is on the rest's last bar, with its type
    for (Measure* m = loaded->firstMeasure(); m; m = m->nextMeasure()) {
        if (m->mmRest()) {
            EXPECT_TRUE(staffTypeChanges(m->mmRest()).empty()) << "rest at bar " << m->measureIndex() + 1;
        }
    }
    const Measure* last = loaded->crMeasure(4);
    ASSERT_EQ(staffTypeChanges(last).size(), 1u);
    EXPECT_EQ(loaded->staff(0)->staffType(last->tick())->lines(), 4);
    check(loaded.get(), 1, "loaded");
}

// FontDaw (FD-240): the load repair of staff type changes held by multimeasure rests, on a part score
// as the reader leaves it (CompatUtils::moveStaffTypeChangesOutOfMMRests called directly).
class Engraving_StaffTypeChangeRestRepairTests : public Engraving_StaffTypeChangeOwnerOrderTests
{
public:
    struct Setup {
        std::unique_ptr<MasterScore> score;
        Score* part = nullptr;
        Measure* first = nullptr;   // the rest's first bar, in the part
        Measure* last = nullptr;    // the rest's last bar, in the part
        Measure* mmRest = nullptr;
        Note* noteAfter = nullptr;  // in the part, after the rest
        HairpinSegment* hairpinSegment = nullptr; // in the part, after the rest
        EngravingItem* insideRest = nullptr; // in the part, the rest in the first bar under the rest
    };

    // Notes in the master's bars `noteIdx`; a hairpin after bar `afterIdx`; a part of the first
    // instrument with multimeasure rests of at least `minEmpty` bars; the rest over bar `restIdx`
    // holds a change of staff 1 with user scale `mag`
    Setup create(std::vector<int> noteIdx, int afterIdx, int minEmpty, int restIdx, double mag)
    {
        Setup st;
        st.score = createLongScore();
        MasterScore* score = st.score.get();
        for (int idx : noteIdx) {
            addNote(score, idx);
        }
        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        Hairpin* hairpin = Factory::createHairpin(score->dummy());
        hairpin->setTick(score->crMeasure(afterIdx)->tick());
        hairpin->setTick2(score->crMeasure(afterIdx + 2)->tick());
        hairpin->setTrack(0);
        hairpin->setTrack2(0);
        score->undoAddElement(hairpin);
        score->endCmd();

        score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ score->parts().front() }, score).front(), false);
        score->endCmd();
        st.part = score->excerpts().front()->excerptScore();
        st.part->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        st.part->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
        st.part->undoChangeStyleVal(Sid::minEmptyMeasures, minEmpty);
        st.part->endCmd();
        st.part->doLayout();

        st.first = st.part->tick2measure(score->crMeasure(restIdx)->tick());
        st.mmRest = st.first ? st.first->mmRest() : nullptr;
        if (!st.mmRest) {
            return st;
        }
        st.last = st.mmRest->mmRestLast();

        // as the reader adds it: the change on the rest measure, its entry at the rest's tick
        StaffTypeChange* held = Factory::createStaffTypeChange(st.mmRest);
        held->setTrack(0);
        st.mmRest->add(held);
        st.part->staff(0)->staffType(st.mmRest->tick())->setUserMag(mag);
        st.part->doLayout();

        // a manual offset inside the rest: the full-bar rest of its first bar
        if (ChordRest* inside = st.first->findChordRest(st.first->tick(), 0)) {
            st.insideRest = inside;
            st.insideRest->setOffset(PointF(1.0, 2.0));
        }

        // manual offsets after the rest
        Measure* after = st.part->tick2measure(score->crMeasure(afterIdx)->tick());
        ChordRest* cr = after ? after->findChordRest(after->tick(), 0) : nullptr;
        if (cr && cr->isChord()) {
            st.noteAfter = toChord(cr)->upNote();
            st.noteAfter->setOffset(PointF(3.0, 7.0));
        }
        for (auto& [tick, sp] : st.part->spannerMap().map()) {
            if (sp->isHairpin() && !sp->spannerSegments().empty()) {
                st.hairpinSegment = toHairpinSegment(sp->frontSegment());
                st.hairpinSegment->setOffset(PointF(5.0, 11.0));
                st.hairpinSegment->setUserOff2(PointF(2.0, 13.0));
            }
        }
        return st;
    }
};

TEST_F(Engraving_StaffTypeChangeRestRepairTests, MovesTheChangeAndKeepsOffsetsAfterTheRest)
{
    for (int minEmpty : { 2, 1 }) {
        SCOPED_TRACE("rests of at least " + std::to_string(minEmpty) + " bar(s)");
        // notes in bars 2 and 6 (and 4 for a one-bar rest); the rest over bar 3; a note and a hairpin in bar 6
        Setup st = minEmpty == 2 ? create({ 1, 5 }, 5, 2, 2, 0.7) : create({ 1, 3, 5 }, 5, 1, 2, 0.7);
        ASSERT_TRUE(st.mmRest);
        ASSERT_TRUE(st.noteAfter);
        ASSERT_TRUE(st.hairpinSegment);
        const PointF noteOffset = st.noteAfter->offset();
        const PointF hairpinOffset = st.hairpinSegment->offset();
        const PointF hairpinOff2 = st.hairpinSegment->userOff2();
        ASSERT_TRUE(st.insideRest);
        const PointF insideOffset = st.insideRest->offset();

        CompatUtils::moveStaffTypeChangesOutOfMMRests(st.score.get());

        Staff* staff = st.part->staff(0);
        EXPECT_TRUE(staffTypeChanges(st.mmRest).empty()) << "no change left on the rest measure";
        ASSERT_EQ(staffTypeChanges(st.last).size(), 1u) << "the change is on the rest's last bar";
        EXPECT_TRUE(staff->isStaffTypeStartFrom(st.last->tick()));
        EXPECT_DOUBLE_EQ(staff->staffType(st.last->tick())->userMag(), 0.7);
        if (st.last != st.first) {
            EXPECT_FALSE(staff->isStaffTypeStartFrom(st.first->tick())) << "the rest's first bar has no entry any more";
            EXPECT_DOUBLE_EQ(staff->staffType(st.first->tick())->userMag(), 1.0);
        }
        EXPECT_EQ(staffTypeChanges(st.last).front()->staffType(), staff->staffType(st.last->tick()));
        EXPECT_EQ(st.noteAfter->offset(), noteOffset) << "offsets after the rest are not rescaled";
        EXPECT_EQ(st.hairpinSegment->offset(), hairpinOffset);
        EXPECT_EQ(st.hairpinSegment->userOff2(), hairpinOff2);
        EXPECT_EQ(st.insideRest->offset(), insideOffset) << "offsets inside the rest are not rescaled either";
        check(st.score.get(), ANY_COUNT, "repaired");
    }
}

TEST_F(Engraving_StaffTypeChangeRestRepairTests, LastBarWithItsOwnChangeKeepsIt)
{
    Setup st = create({ 1, 5 }, 5, 2, 2, 0.7);
    ASSERT_TRUE(st.mmRest);
    ASSERT_NE(st.last, st.first);
    // the rest's last bar has a change of its own (lines 3); the held one has user scale 0.7
    StaffTypeChange* own = Factory::createStaffTypeChange(st.last);
    own->setTrack(0);
    st.last->add(own);
    st.part->staff(0)->staffType(st.last->tick())->setLines(3);
    st.part->staff(0)->staffType(st.last->tick())->setUserMag(1.0); // its own type: full size

    CompatUtils::moveStaffTypeChangesOutOfMMRests(st.score.get());

    Staff* staff = st.part->staff(0);
    EXPECT_TRUE(staffTypeChanges(st.mmRest).empty());
    ASSERT_EQ(staffTypeChanges(st.last).size(), 1u);
    EXPECT_EQ(staffTypeChanges(st.last).front(), own);
    EXPECT_EQ(staff->staffType(st.last->tick())->lines(), 3);
    EXPECT_DOUBLE_EQ(staff->staffType(st.last->tick())->userMag(), 1.0) << "the held change did not overwrite it";
    EXPECT_FALSE(staff->isStaffTypeStartFrom(st.first->tick()));
    check(st.score.get(), ANY_COUNT, "repaired");
}

TEST_F(Engraving_StaffTypeChangeRestRepairTests, RestAtBarOneIsLeftAsItIs)
{
    // notes from bar 4 on: the rest covers bars 1-3
    Setup st = create({ 3, 5 }, 5, 2, 0, 0.7);
    ASSERT_TRUE(st.mmRest);
    ASSERT_TRUE(st.mmRest->tick().isZero());
    CompatUtils::moveStaffTypeChangesOutOfMMRests(st.score.get());
    EXPECT_EQ(staffTypeChanges(st.mmRest).size(), 1u) << "left in place (logged)";
    EXPECT_DOUBLE_EQ(st.part->staff(0)->staffType(Fraction(0, 1))->userMag(), 0.7);
}

TEST_F(Engraving_StaffTypeChangeRestRepairTests, DroppedHeldChangeKeepsTheLinkToTheMaster)
{
    // [GIVEN] The master's change at the rest's last bar, linked to the part's held change; the
    //         part's last bar has a change of its own, not linked
    Setup st = create({ 1, 5 }, 5, 2, 2, 0.7);
    ASSERT_TRUE(st.mmRest);
    ASSERT_NE(st.last, st.first);
    MasterScore* score = st.score.get();
    Measure* masterLast = score->tick2measure(st.last->tick());
    StaffTypeChange* masterChange = Factory::createStaffTypeChange(masterLast);
    masterChange->setTrack(0);
    masterLast->add(masterChange);

    StaffTypeChange* held = staffTypeChanges(st.mmRest).front();
    held->linkTo(masterChange);
    StaffTypeChange* own = Factory::createStaffTypeChange(st.last);
    own->setTrack(0);
    st.last->add(own);
    ASSERT_FALSE(own->isLinked());

    // [WHEN] The repair drops the held change
    CompatUtils::moveStaffTypeChangesOutOfMMRests(score);

    // [THEN] The part's remaining change is linked to the master's, and nothing links to the dropped one
    ASSERT_EQ(staffTypeChanges(st.last).size(), 1u);
    EXPECT_EQ(staffTypeChanges(st.last).front(), own);
    EXPECT_TRUE(own->isLinked(masterChange));
    EXPECT_EQ(masterChange->linkList().size(), 2u);
    check(score, ANY_COUNT, "repaired");
}

TEST_F(Engraving_StaffTypeChangeRestRepairTests, DroppedHeldChangeLeavesAnAlreadyLinkedChangeAlone)
{
    // [GIVEN] The master with multimeasure rests on; its rest over bars 3-5 holds a change linked to a
    //         change in the part; the master's last bar has its own change, already linked to the
    //         part's (the master's is the main element of that link set)
    std::unique_ptr<MasterScore> score = createLongScore();
    addNote(score.get(), 1);
    addNote(score.get(), 5);
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ score->parts().front() }, score.get()).front(), false);
    score->endCmd();
    Score* part = score->excerpts().front()->excerptScore();
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
    score->endCmd();
    score->doLayout();

    Measure* mmRest = score->crMeasure(2)->mmRest();
    ASSERT_TRUE(mmRest);
    Measure* last = mmRest->mmRestLast();
    ASSERT_EQ(last, score->crMeasure(4));

    Measure* partFirst = part->tick2measure(score->crMeasure(2)->tick());
    Measure* partLast = part->tick2measure(last->tick());
    auto addChangeTo = [](Measure* m) {
        StaffTypeChange* stc = Factory::createStaffTypeChange(m);
        stc->setTrack(0);
        m->add(stc);
        return stc;
    };
    StaffTypeChange* own = addChangeTo(last);
    StaffTypeChange* partOwn = addChangeTo(partLast);
    partOwn->linkTo(own);
    ASSERT_EQ(own->links()->mainElement(), own);
    ASSERT_FALSE(own->isLinked()) << "the main element's isLinked() is false";

    StaffTypeChange* held = Factory::createStaffTypeChange(mmRest);
    held->setTrack(0);
    mmRest->add(held);
    StaffTypeChange* partHeldTwin = addChangeTo(partFirst);
    held->linkTo(partHeldTwin);

    // [WHEN] The repair drops the held change
    CompatUtils::moveStaffTypeChangesOutOfMMRests(score.get());

    // [THEN] No abort, and the bar's change keeps exactly its own link set
    ASSERT_EQ(staffTypeChanges(last).size(), 1u);
    EXPECT_EQ(staffTypeChanges(last).front(), own);
    ASSERT_TRUE(own->links());
    EXPECT_EQ(own->linkList().size(), 2u);
    EXPECT_TRUE(muse::contains(own->linkList(), static_cast<EngravingObject*>(partOwn)));
    EXPECT_FALSE(muse::contains(own->linkList(), static_cast<EngravingObject*>(partHeldTwin)));
}

// FontDaw (FD-240, score repair PR a): an unrepaired score must be safe to edit and save, since the
// score repair wizard's "Not now" and Skip leave a change held by a multimeasure rest in place for
// the whole session (src/scorerepair/README.md, "Safety without the repair"). These run the paths
// #489 did not touch, with such a change in place and no repair; the parts are saved on their own
// threads, as in the app. MMRestLayout::restoreMeasureElParents moves a held change to the rest's
// last bar whenever a layout drops or re-spans the rest.
class Engraving_StaffTypeChangeHeldRestSafetyTests : public Engraving_StaffTypeChangeOwnerOrderTests
{
public:
    struct Held {
        std::unique_ptr<MasterScore> score;
        Score* part = nullptr;
    };

    // A drum-like part (two staves) with multimeasure rests of at least `minEmpty` bars, whose rest
    // covering bar 3 holds a staff type change on its second staff, as the reader adds it.
    Held makeHeld(int minEmpty = 2)
    {
        Held h;
        MasterScore* raw = compat::ScoreAccess::createMasterScore(nullptr);
        h.score.reset(raw);
        Part* drums = new Part(raw);
        raw->appendPart(drums);
        raw->appendStaff(Factory::createStaff(drums));
        raw->appendStaff(Factory::createStaff(drums));
        Part* other = new Part(raw);
        raw->appendPart(other);
        raw->appendStaff(Factory::createStaff(other));
        raw->appendMeasures(30);
        addNote(raw, 1);   // bar 2
        addNote(raw, 6);   // bar 7: the part's rest covers bars 3-6
        raw->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        raw->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ drums }, raw).front(), false);
        raw->endCmd();
        h.part = raw->excerpts().front()->excerptScore();
        h.part->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        h.part->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
        h.part->undoChangeStyleVal(Sid::minEmptyMeasures, minEmpty);
        h.part->endCmd();
        h.part->doLayout();

        Measure* underlying = h.part->tick2measure(raw->crMeasure(2)->tick());
        EXPECT_TRUE(underlying && underlying->mmRest()) << "bar 3 is under a multimeasure rest in the part";
        if (underlying && underlying->mmRest()) {
            StaffTypeChange* held = Factory::createStaffTypeChange(underlying->mmRest());
            held->setTrack(1 * VOICES);
            underlying->mmRest()->add(held);
        }
        return h;
    }

    void expectSafe(MasterScore* score, const char* step)
    {
        SCOPED_TRACE(step);
        expectRestHeldChangesPointAtEntries(score, step);
        expectChangesPointAtLiveEntriesOrFirstType(score, step);
        fullSave(score);
    }

    void setPartStyle(Score* part, Sid sid, const PropertyValue& value)
    {
        part->startCmd(TranslatableString::untranslatable("Staff type change tests"));
        part->undoChangeStyleVal(sid, value);
        part->endCmd();
        part->doLayout();
    }
};

TEST_F(Engraving_StaffTypeChangeHeldRestSafetyTests, NoteEnteredUnderTheRestThenUndo)
{
    Held h = makeHeld();
    const bool testMode = MScore::testMode;
    MScore::testMode = false;
    expectSafe(h.score.get(), "created");

    // [WHEN] A note is entered in bar 4, under the rest: the layout splits the rest
    addNote(h.score.get(), 3);
    h.part->doLayout();
    expectSafe(h.score.get(), "note entered under the rest");

    undo(h.score.get());
    h.part->doLayout();
    expectSafe(h.score.get(), "undo");
    redo(h.score.get());
    h.part->doLayout();
    expectSafe(h.score.get(), "redo");
    MScore::testMode = testMode;
}

TEST_F(Engraving_StaffTypeChangeHeldRestSafetyTests, RestReSpannedByItsSettings)
{
    Held h = makeHeld(2);
    const bool testMode = MScore::testMode;
    MScore::testMode = false;

    // [WHEN] The part's rests must be longer than this one (a different span), then short again
    setPartStyle(h.part, Sid::minEmptyMeasures, 5);
    expectSafe(h.score.get(), "minimum 5 bars: the rest goes");
    setPartStyle(h.part, Sid::minEmptyMeasures, 2);
    expectSafe(h.score.get(), "minimum 2 bars again");
    undo(h.score.get());
    h.part->doLayout();
    expectSafe(h.score.get(), "undo");
    MScore::testMode = testMode;
}

TEST_F(Engraving_StaffTypeChangeHeldRestSafetyTests, MultimeasureRestsOffAndOn)
{
    Held h = makeHeld();
    const bool testMode = MScore::testMode;
    MScore::testMode = false;

    setPartStyle(h.part, Sid::createMultiMeasureRests, false);
    expectSafe(h.score.get(), "rests off");
    setPartStyle(h.part, Sid::createMultiMeasureRests, true);
    expectSafe(h.score.get(), "rests on again");
    undo(h.score.get());
    h.part->doLayout();
    expectSafe(h.score.get(), "undo");
    undo(h.score.get());
    h.part->doLayout();
    expectSafe(h.score.get(), "undo again");
    MScore::testMode = testMode;
}

TEST_F(Engraving_StaffTypeChangeHeldRestSafetyTests, DeletingSomeOfTheBarsUnderTheRest)
{
    Held h = makeHeld();
    const bool testMode = MScore::testMode;
    MScore::testMode = false;

    // [WHEN] Bar 4 only (inside the rest), then bar 3 (the rest's first bar), from the full score
    deleteBars(h.score.get(), 3, 3);
    h.part->doLayout();
    expectSafe(h.score.get(), "bar 4 deleted");
    deleteBars(h.score.get(), 2, 2);
    h.part->doLayout();
    expectSafe(h.score.get(), "bar 3 deleted");
    undo(h.score.get());
    h.part->doLayout();
    expectSafe(h.score.get(), "undo");
    undo(h.score.get());
    h.part->doLayout();
    expectSafe(h.score.get(), "undo again");
    MScore::testMode = testMode;
}

TEST_F(Engraving_StaffTypeChangeHeldRestSafetyTests, PartRemovedAndMadeAgain)
{
    Held h = makeHeld();
    const bool testMode = MScore::testMode;
    MScore::testMode = false;

    MasterScore* score = h.score.get();
    Excerpt* ex = score->excerpts().front();
    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->deleteExcerpt(ex);
    score->endCmd();
    expectSafe(score, "part removed");

    score->startCmd(TranslatableString::untranslatable("Staff type change tests"));
    score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ score->parts().front() }, score).front(), false);
    score->endCmd();
    expectSafe(score, "part made again from the full score");

    undo(score);
    expectSafe(score, "undo the new part");
    undo(score);
    expectSafe(score, "undo the removal");
    MScore::testMode = testMode;
}

// Not written here, and why (src/scorerepair/README.md, "Safety without the repair"):
// - save, reload and save again without any repair: the load repairs (#489) until PR c+d removes it;
//   the test comes with c+d, where reading no longer repairs.
// - copy and paste over the bars under the rest, and changing the held change's staff type
//   properties: TODO(FontDaw FD-240 a2) in a follow-up of this PR, with the paste helpers of
//   src/engraving/tests/copypaste_tests.cpp.

// FontDaw (FD-240, score repair b1): the undoable repair commands (src/engraving/editing/
// repairstafftypechanges.h), pushed the way the repair wizard pushes them, inside a command of the part.
class Engraving_StaffTypeChangeRepairCommandTests : public Engraving_StaffTypeChangeRestRepairTests
{
public:
    using Target = MoveHeldStaffTypeChange::Target;

    struct Snapshot {
        std::set<int> entries;           // every staff type entry tick of the part's staff 1
        std::vector<double> mags;        // the user scale at each bar of the part
        PointF note;
        PointF hairpin;
        PointF hairpinOff2;
        PointF inside;
    };

    static HairpinSegment* hairpinSegmentOf(Score* part)
    {
        for (auto& [tick, sp] : part->spannerMap().map()) {
            if (sp->isHairpin() && !sp->spannerSegments().empty()) {
                return toHairpinSegment(sp->frontSegment());
            }
        }
        return nullptr;
    }

    static Snapshot snapshot(Setup& st)
    {
        Snapshot s;
        Staff* staff = st.part->staff(0);
        s.entries = entryTicks(staff);
        for (Measure* m = st.part->firstMeasure(); m; m = m->nextMeasure()) {
            s.mags.push_back(staff->staffType(m->tick())->userMag());
        }
        s.note = st.noteAfter->offset();
        if (HairpinSegment* hs = hairpinSegmentOf(st.part)) {
            s.hairpin = hs->offset();
            s.hairpinOff2 = hs->userOff2();
        }
        s.inside = st.insideRest->offset();
        return s;
    }

    static void expectSame(const Snapshot& a, const Snapshot& b, double tolerance, const char* step)
    {
        SCOPED_TRACE(step);
        EXPECT_EQ(a.entries, b.entries);
        EXPECT_EQ(a.mags, b.mags);
        expectSameOffsets(a, b, tolerance, step);
    }

    static void expectSameOffsets(const Snapshot& a, const Snapshot& b, double tolerance, const char* step)
    {
        SCOPED_TRACE(step);
        auto near = [tolerance](const PointF& x, const PointF& y) {
            return std::abs(x.x() - y.x()) <= tolerance && std::abs(x.y() - y.y()) <= tolerance;
        };
        EXPECT_TRUE(near(a.note, b.note)) << "note offset";
        EXPECT_TRUE(near(a.hairpin, b.hairpin)) << "hairpin offset";
        EXPECT_TRUE(near(a.hairpinOff2, b.hairpinOff2)) << "hairpin off2";
        EXPECT_TRUE(near(a.inside, b.inside)) << "offset inside the rest";
    }

    static bool inAnyEl(Score* score, const EngravingItem* e)
    {
        for (Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            for (Measure* x : { m, m->mmRest() }) {
                if (x && std::find(x->el().begin(), x->el().end(), e) != x->el().end()) {
                    return true;
                }
            }
        }
        return false;
    }

    static bool holdsEl(const Measure* m, const EngravingItem* e)
    {
        return m && std::find(m->el().begin(), m->el().end(), e) != m->el().end();
    }

    // The change(s) of staff 1 on a bar and on its multimeasure rest
    static size_t changesAt(Measure* bar)
    {
        size_t n = staffTypeChanges(bar).size();
        if (bar->mmRest()) {
            n += staffTypeChanges(bar->mmRest()).size();
        }
        return n;
    }

    void runMove(Setup& st, StaffTypeChange* held)
    {
        st.part->startCmd(TranslatableString::untranslatable("Staff type change repair tests"));
        st.part->undo(new MoveHeldStaffTypeChange(held, st.mmRest, Target::RestLastBar));
        st.part->endCmd();
    }

    void expectMoved(Setup& st, StaffTypeChange* held, double mag, const char* step)
    {
        SCOPED_TRACE(step);
        Staff* staff = st.part->staff(0);
        EXPECT_TRUE(staffTypeChanges(st.mmRest).empty()) << "no change on the rest";
        ASSERT_EQ(staffTypeChanges(st.last).size(), 1u);
        EXPECT_EQ(staffTypeChanges(st.last).front(), held);
        EXPECT_TRUE(staff->isStaffTypeStartFrom(st.last->tick()));
        EXPECT_EQ(staffTypeChanges(st.last).front()->staffType(), staff->staffType(st.last->tick()));
        EXPECT_DOUBLE_EQ(staff->staffType(st.last->tick())->userMag(), mag);
        if (st.last != st.first) {
            EXPECT_FALSE(staff->isStaffTypeStartFrom(st.first->tick()));
            EXPECT_DOUBLE_EQ(staff->staffType(st.first->tick())->userMag(), 1.0);
        }
    }

    void expectHeldOnRest(Setup& st, StaffTypeChange* held, double mag, const char* step)
    {
        SCOPED_TRACE(step);
        Staff* staff = st.part->staff(0);
        ASSERT_EQ(staffTypeChanges(st.mmRest).size(), 1u);
        EXPECT_EQ(staffTypeChanges(st.mmRest).front(), held) << "the same change is back on the rest";
        EXPECT_EQ(held->staffType(), staff->staffType(st.first->tick())) << "it points at the live entry";
        EXPECT_TRUE(staff->isStaffTypeStartFrom(st.first->tick()));
        EXPECT_DOUBLE_EQ(staff->staffType(st.first->tick())->userMag(), mag);
        EXPECT_TRUE(staffTypeChanges(st.last).empty());
        if (st.last != st.first) {
            EXPECT_FALSE(staff->isStaffTypeStartFrom(st.last->tick()));
        }
    }
};

TEST_F(Engraving_StaffTypeChangeRepairCommandTests, CommandMovesLikeTheLoadRepairAndUndoesExactly)
{
    for (int minEmpty : { 2, 1 }) {
        SCOPED_TRACE("rests of at least " + std::to_string(minEmpty) + " bar(s)");
        Setup st = minEmpty == 2 ? create({ 1, 5 }, 5, 2, 2, 0.7) : create({ 1, 3, 5 }, 5, 1, 2, 0.7);
        ASSERT_TRUE(st.mmRest);
        ASSERT_TRUE(st.noteAfter);
        ASSERT_TRUE(st.hairpinSegment);
        ASSERT_TRUE(st.insideRest);
        ASSERT_EQ(st.last != st.first, minEmpty == 2) << "a one-bar rest has its first bar as its last";
        ASSERT_EQ(staffTypeChanges(st.mmRest).size(), 1u);
        StaffTypeChange* held = staffTypeChanges(st.mmRest).front();
        MasterScore* score = st.score.get();

        const Snapshot before = snapshot(st);
        expectHeldOnRest(st, held, 0.7, "before");

        runMove(st, held);
        const Snapshot moved = snapshot(st);
        expectMoved(st, held, 0.7, "after redo");
        expectSameOffsets(before, moved, 0.0, "offsets unchanged by the command");
        EXPECT_EQ(moved.mags[st.last->measureIndex()], 0.7);
        if (st.last != st.first) {
            EXPECT_EQ(moved.mags[st.first->measureIndex()], 1.0);
        }

        undo(score);
        expectHeldOnRest(st, held, 0.7, "after undo");
        expectSame(before, snapshot(st), 0.0, "after undo");

        redo(score);
        expectMoved(st, held, 0.7, "after redo again");
        expectSame(moved, snapshot(st), 0.0, "after redo again");

        const bool testMode = MScore::testMode;
        MScore::testMode = false;
        fullSave(score);
        MScore::testMode = testMode;
    }
}

TEST_F(Engraving_StaffTypeChangeRepairCommandTests, CommandAndLoadRepairAgree)
{
    for (int minEmpty : { 2, 1 }) {
        SCOPED_TRACE("rests of at least " + std::to_string(minEmpty) + " bar(s)");
        auto make = [&]() { return minEmpty == 2 ? create({ 1, 5 }, 5, 2, 2, 0.7) : create({ 1, 3, 5 }, 5, 1, 2, 0.7); };
        Setup byCommand = make();
        Setup byLoad = make();
        ASSERT_TRUE(byCommand.mmRest);
        ASSERT_TRUE(byLoad.mmRest);

        runMove(byCommand, staffTypeChanges(byCommand.mmRest).front());
        CompatUtils::moveStaffTypeChangesOutOfMMRests(byLoad.score.get());

        expectSame(snapshot(byCommand), snapshot(byLoad), 1e-9, "command vs. load repair");
        EXPECT_TRUE(staffTypeChanges(byLoad.mmRest).empty());
        ASSERT_EQ(staffTypeChanges(byLoad.last).size(), 1u);
        ASSERT_EQ(staffTypeChanges(byCommand.last).size(), 1u);
    }
}

TEST_F(Engraving_StaffTypeChangeRepairCommandTests, LastBarWithItsOwnChangeDropsTheHeldOne)
{
    for (bool withLinks : { true, false }) {
        for (bool finishAfterRedo : { true, false }) {
            SCOPED_TRACE(std::string(withLinks ? "held change linked to the master's" : "no links")
                         + (finishAfterRedo ? ", score destroyed in the redone state" : ", score destroyed in the undone state"));
            Setup st = create({ 1, 5 }, 5, 2, 2, 0.7);
            ASSERT_TRUE(st.mmRest);
            ASSERT_NE(st.last, st.first);
            MasterScore* score = st.score.get();
            Staff* staff = st.part->staff(0);

            StaffTypeChange* held = staffTypeChanges(st.mmRest).front();
            StaffTypeChange* twin = nullptr;
            if (withLinks) {
                Measure* masterLast = score->tick2measure(st.last->tick());
                twin = Factory::createStaffTypeChange(masterLast);
                twin->setTrack(0);
                masterLast->add(twin);
                held->linkTo(twin);
            }
            StaffTypeChange* own = Factory::createStaffTypeChange(st.last);
            own->setTrack(0);
            st.last->add(own);
            staff->staffType(st.last->tick())->setLines(3);
            staff->staffType(st.last->tick())->setUserMag(1.0);
            ASSERT_FALSE(own->links());
            const bool heldHadLinks = held->links() != nullptr;
            ASSERT_EQ(heldHadLinks, withLinks);

            // The pushes of ScoreRepairs::moveOneHeldChange
            st.part->startCmd(TranslatableString::untranslatable("Staff type change repair tests"));
            if (held->links()) {
                st.part->undo(new Unlink(held));
            }
            st.part->undo(new MoveHeldStaffTypeChange(held, st.mmRest, Target::RestLastBar));
            if (twin && twin != own && !own->links()) {
                st.part->undo(new Link(own, twin));
            }
            st.part->endCmd();

            EXPECT_FALSE(inAnyEl(st.part, held)) << "the held change is off the score";
            ASSERT_EQ(staffTypeChanges(st.last).size(), 1u);
            EXPECT_EQ(staffTypeChanges(st.last).front(), own);
            EXPECT_EQ(changesAt(st.last), 1u);
            EXPECT_TRUE(staffTypeChanges(st.mmRest).empty());
            EXPECT_EQ(staff->staffType(st.last->tick())->lines(), 3);
            EXPECT_FALSE(staff->isStaffTypeStartFrom(st.first->tick()));
            if (withLinks) {
                EXPECT_TRUE(own->links());
                EXPECT_TRUE(own->isLinked(twin)) << "the bar's own change took the master's link";
            }

            undo(score);
            ASSERT_EQ(staffTypeChanges(st.mmRest).size(), 1u);
            EXPECT_EQ(staffTypeChanges(st.mmRest).front(), held);
            EXPECT_TRUE(inAnyEl(st.part, held));
            EXPECT_EQ(held->staffType(), staff->staffType(st.first->tick()));
            EXPECT_EQ(held->links() != nullptr, heldHadLinks) << "the held change has its links again";
            if (withLinks) {
                EXPECT_TRUE(held->isLinked(twin));
                EXPECT_EQ(held->linkList().size(), 2u);
            }
            EXPECT_FALSE(own->links()) << "the own change's links are as before";
            ASSERT_EQ(staffTypeChanges(st.last).size(), 1u);
            EXPECT_EQ(staffTypeChanges(st.last).front(), own);

            if (finishAfterRedo) {
                redo(score);
                EXPECT_FALSE(inAnyEl(st.part, held));
                EXPECT_EQ(changesAt(st.last), 1u);
                const bool testMode = MScore::testMode;
                MScore::testMode = false;
                fullSave(score);
                MScore::testMode = testMode;
            }
            // the score is destroyed here, with the stack in the redone or the undone state
        }
    }
}

TEST_F(Engraving_StaffTypeChangeRepairCommandTests, EntryInBetweenDoesNotRescaleOnUndo)
{
    Setup st = create({ 1, 6 }, 6, 2, 2, 0.7);
    ASSERT_TRUE(st.mmRest);
    ASSERT_TRUE(st.noteAfter);
    ASSERT_TRUE(st.hairpinSegment);
    ASSERT_TRUE(st.insideRest);
    ASSERT_TRUE(st.first && st.last);
    ASSERT_GE(st.last->measureIndex(), st.first->measureIndex() + 2) << "the rest spans at least three bars";
    MasterScore* score = st.score.get();
    Staff* staff = st.part->staff(0);
    Measure* middle = st.first->nextMeasure();
    ASSERT_TRUE(middle && middle != st.last);

    // a raw entry on a middle bar, without a change element, with a user scale of its own
    StaffType* mid = staff->setStaffType(middle->tick(), *staff->staffType(middle->tick()));
    mid->setUserMag(0.85);
    st.part->doLayout();
    ASSERT_EQ(st.first->mmRest(), st.mmRest);
    ASSERT_EQ(st.mmRest->mmRestLast(), st.last);

    StaffTypeChange* held = staffTypeChanges(st.mmRest).front();
    const Snapshot before = snapshot(st);
    EXPECT_TRUE(before.entries.count(middle->tick().ticks()));

    runMove(st, held);
    const Snapshot moved = snapshot(st);
    expectMoved(st, held, 0.7, "after redo");
    expectSameOffsets(before, moved, 0.0, "offsets unchanged by the command");
    EXPECT_TRUE(moved.entries.count(middle->tick().ticks()));
    EXPECT_DOUBLE_EQ(staff->staffType(middle->tick())->userMag(), 0.85);

    undo(score);
    expectSame(before, snapshot(st), 0.0, "after undo");
    EXPECT_EQ(held->staffType(), staff->staffType(st.first->tick()));
    EXPECT_DOUBLE_EQ(staff->staffType(middle->tick())->userMag(), 0.85);
    check(score, ANY_COUNT, "undone");
}

TEST_F(Engraving_StaffTypeChangeRepairCommandTests, UndoAfterTheRestWasDetachedPutsTheChangeOnTheFirstBar)
{
    const bool testMode = MScore::testMode;
    MScore::testMode = false;
    // cmd 2 is either "multimeasure rests off" (the rest measure stays attached to its first bar, unused)
    // or "rests need 20 bars" (layout detaches the rest from its first bar)
    for (bool restsOff : { true, false }) {
        SCOPED_TRACE(restsOff ? "multimeasure rests off" : "minimum of 20 empty bars");
        const std::string label = restsOff ? "[ N1 rests off ] " : "[ N1 min 20 ] ";
        Setup st = create({ 1, 5 }, 5, 2, 2, 0.7);
        ASSERT_TRUE(st.mmRest);
        ASSERT_NE(st.last, st.first);
        MasterScore* score = st.score.get();
        Staff* staff = st.part->staff(0);
        StaffTypeChange* held = staffTypeChanges(st.mmRest).front();
        const Fraction firstTick = st.first->tick();
        Measure* const oldRest = st.mmRest;

        // cmd 1: the repair
        runMove(st, held);
        expectMoved(st, held, 0.7, "cmd 1");
        // cmd 2
        st.part->startCmd(TranslatableString::untranslatable("Staff type change repair tests"));
        if (restsOff) {
            st.part->undoChangeStyleVal(Sid::createMultiMeasureRests, false);
        } else {
            st.part->undoChangeStyleVal(Sid::minEmptyMeasures, 20);
        }
        st.part->endCmd();
        st.part->doLayout();
        std::cout << label << "after cmd 2: first->mmRest() " << (st.first->mmRest() ? "still set" : "null") << std::endl;
        fullSave(score);

        // undo cmd 2
        undo(score);
        st.part->doLayout();
        std::cout << label << "after undoing cmd 2: first->mmRest() "
                  << (st.first->mmRest() ? (st.first->mmRest() == oldRest ? "is the same rest measure" : "is a different rest measure") : "is null")
                  << std::endl;
        fullSave(score);

        // undo cmd 1
        undo(score);
        st.part->doLayout();
        std::cout << label << "after undoing cmd 1: the held change is on "
                  << (holdsEl(st.first->mmRest(), held) ? "the rest" : (holdsEl(st.first, held) ? "the first bar" : "NEITHER"))
                  << std::endl;
        EXPECT_TRUE(holdsEl(st.first->mmRest(), held) || holdsEl(st.first, held));
        EXPECT_EQ(changesAt(st.first), 1u) << "one change of staff 1 at the first bar's tick (bar or rest)";
        EXPECT_TRUE(inAnyEl(st.part, held));
        EXPECT_TRUE(staff->isStaffTypeStartFrom(firstTick));
        EXPECT_EQ(held->staffType(), staff->staffType(firstTick)) << "it points at the live entry";
        EXPECT_FALSE(staff->isStaffTypeStartFrom(st.last->tick()));
        EXPECT_DOUBLE_EQ(staff->staffType(firstTick)->userMag(), 0.7);
        fullSave(score);

        // redo cmd 1
        redo(score);
        st.part->doLayout();
        std::cout << label << "after redoing cmd 1: the change is on "
                  << (holdsEl(st.last, held) ? "the last bar" : (holdsEl(st.first, held) ? "the first bar" : (holdsEl(st.first->mmRest(), held) ? "the rest" : "NEITHER")))
                  << std::endl;
        expectMoved(st, held, 0.7, "cmd 1 redone");
        fullSave(score);
    }
    MScore::testMode = testMode;
}

TEST_F(Engraving_StaffTypeChangeRepairCommandTests, RemoveDuplicateCommandKeepsOrderAndUndoes)
{
    std::unique_ptr<MasterScore> score = createScore();
    addStaffTypeChanges(score.get(), 3);
    Measure* bar = score->crMeasure(STC_MEASURE_IDX);
    Staff* staff = score->staff(0);
    const std::vector<StaffTypeChange*> all = staffTypeChanges(bar);
    ASSERT_EQ(all.size(), 3u);
    StaffTypeChange* a = all[0];
    StaffTypeChange* b = all[1];
    StaffTypeChange* c = all[2];
    const StaffType* entry = staff->staffType(bar->tick());
    ASSERT_TRUE(staff->isStaffTypeStartFrom(bar->tick()));
    check(score.get(), 3, "three changes");

    score->startCmd(TranslatableString::untranslatable("Staff type change repair tests"));
    score->undo(new RemoveDuplicateStaffTypeChange(b, bar));
    score->endCmd();
    EXPECT_EQ(staffTypeChanges(bar), (std::vector<StaffTypeChange*> { a, c }));
    EXPECT_EQ(staff->staffType(bar->tick()), entry) << "the shared entry is unchanged";
    EXPECT_TRUE(staff->isStaffTypeStartFrom(bar->tick()));
    check(score.get(), 2, "removed");

    undo(score.get());
    EXPECT_EQ(staffTypeChanges(bar), (std::vector<StaffTypeChange*> { a, b, c })) << "B is back at index 1";
    EXPECT_EQ(b->staffType(), staff->staffType(bar->tick())) << "it points at the live entry";
    check(score.get(), 3, "undone");

    redo(score.get());
    EXPECT_EQ(staffTypeChanges(bar), (std::vector<StaffTypeChange*> { a, c }));
    check(score.get(), 2, "redone");

    // The use-after-free scenario: the user deletes the kept changes, undoes that, then the wizard step is undone
    score->startCmd(TranslatableString::untranslatable("Staff type change repair tests"));
    score->deleteItem(a);
    score->endCmd();
    check(score.get(), ANY_COUNT, "first change deleted");
    score->startCmd(TranslatableString::untranslatable("Staff type change repair tests"));
    score->deleteItem(c);
    score->endCmd();
    EXPECT_TRUE(staffTypeChanges(bar).empty());
    check(score.get(), 0, "both kept changes deleted");

    // (undoing a delete appends the change again, so the order of A and C is not the old one: not the command's)
    undo(score.get());
    undo(score.get());
    EXPECT_EQ(staffTypeChanges(bar).size(), 2u);
    EXPECT_TRUE(muse::contains(staffTypeChanges(bar), a));
    EXPECT_TRUE(muse::contains(staffTypeChanges(bar), c));
    check(score.get(), 2, "deletes undone");
    undo(score.get());
    ASSERT_EQ(staffTypeChanges(bar).size(), 3u);
    EXPECT_EQ(staffTypeChanges(bar)[1], b) << "B is back at its index";
    EXPECT_EQ(b->staffType(), staff->staffType(bar->tick()));
    check(score.get(), 3, "removal undone");
    redo(score.get());
    check(score.get(), 2, "removal redone");
}

TEST_F(Engraving_StaffTypeChangeRepairCommandTests, TargetEntryWithoutAChangeIsRestoredOnUndo)
{
    // [GIVEN] A held change at 70 % user scale, and on the rest's last bar a staff type entry of its own
    //         (3 lines, 90 %) with no change element, as older files can have (FD-213). S-d of Fable's check
    //         of #495: the command's m_overwrittenTargetEntry.
    Setup st = create({ 1, 5 }, 5, 2, 2, 0.7);
    ASSERT_TRUE(st.mmRest);
    ASSERT_TRUE(st.noteAfter);
    ASSERT_TRUE(st.insideRest);
    ASSERT_NE(st.last, st.first);
    MasterScore* score = st.score.get();
    Staff* staff = st.part->staff(0);
    StaffType* own = staff->setStaffType(st.last->tick(), *staff->staffType(st.last->tick()));
    own->setLines(3);
    own->setUserMag(0.9);
    st.part->doLayout();
    ASSERT_EQ(st.first->mmRest(), st.mmRest);
    ASSERT_EQ(st.mmRest->mmRestLast(), st.last);
    ASSERT_TRUE(staffTypeChanges(st.last).empty());
    StaffTypeChange* held = staffTypeChanges(st.mmRest).front();
    const Snapshot before = snapshot(st);
    ASSERT_TRUE(before.entries.count(st.last->tick().ticks()));

    // [WHEN] The held change is moved to the last bar
    runMove(st, held);

    // [THEN] It takes the last bar's entry over: the held change's type is in effect there
    expectMoved(st, held, 0.7, "after redo");
    EXPECT_EQ(staff->staffType(st.last->tick())->lines(), 5);
    expectSameOffsets(before, snapshot(st), 0.0, "offsets unchanged by the command");

    // [WHEN] Undone
    undo(score);

    // [THEN] The last bar's own entry is back as it was, and nothing else changed
    expectSame(before, snapshot(st), 0.0, "after undo");
    EXPECT_TRUE(staff->isStaffTypeStartFrom(st.last->tick()));
    EXPECT_EQ(staff->staffType(st.last->tick())->lines(), 3);
    EXPECT_DOUBLE_EQ(staff->staffType(st.last->tick())->userMag(), 0.9);
    EXPECT_TRUE(staffTypeChanges(st.last).empty());
    ASSERT_EQ(staffTypeChanges(st.mmRest).size(), 1u);
    EXPECT_EQ(held->staffType(), staff->staffType(st.first->tick()));

    // [WHEN] Redone
    redo(score);
    expectMoved(st, held, 0.7, "after redo again");
    EXPECT_EQ(staff->staffType(st.last->tick())->lines(), 5);
    const bool testMode = MScore::testMode;
    MScore::testMode = false;
    fullSave(score);
    MScore::testMode = testMode;
}

TEST_F(Engraving_StaffTypeChangeRepairCommandTests, RestFirstBarTargetKeepsTheRestsEntry)
{
    // S-d of Fable's check of #495: Target::RestFirstBar (the wizard's "Move it to the rest's first bar")
    for (int minEmpty : { 2, 1 }) {
        SCOPED_TRACE("rests of at least " + std::to_string(minEmpty) + " bar(s)");
        Setup st = minEmpty == 2 ? create({ 1, 5 }, 5, 2, 2, 0.7) : create({ 1, 3, 5 }, 5, 1, 2, 0.7);
        ASSERT_TRUE(st.mmRest);
        ASSERT_TRUE(st.noteAfter);
        ASSERT_TRUE(st.insideRest);
        MasterScore* score = st.score.get();
        Staff* staff = st.part->staff(0);
        StaffTypeChange* held = staffTypeChanges(st.mmRest).front();
        const Snapshot before = snapshot(st);
        const StaffType* entry = staff->staffType(st.first->tick());

        // [WHEN] Moved to the rest's first bar
        st.part->startCmd(TranslatableString::untranslatable("Staff type change repair tests"));
        st.part->undo(new MoveHeldStaffTypeChange(held, st.mmRest, Target::RestFirstBar));
        st.part->endCmd();

        // [THEN] On the first bar, at the rest's entry (kept, not erased); nothing else changed
        EXPECT_TRUE(staffTypeChanges(st.mmRest).empty());
        EXPECT_EQ(staffTypeChanges(st.first), (std::vector<StaffTypeChange*> { held }));
        EXPECT_TRUE(staff->isStaffTypeStartFrom(st.first->tick()));
        EXPECT_EQ(held->staffType(), staff->staffType(st.first->tick()));
        EXPECT_EQ(staff->staffType(st.first->tick()), entry) << "the same entry";
        EXPECT_DOUBLE_EQ(staff->staffType(st.first->tick())->userMag(), 0.7);
        if (st.last != st.first) {
            EXPECT_TRUE(staffTypeChanges(st.last).empty());
            EXPECT_FALSE(staff->isStaffTypeStartFrom(st.last->tick()));
        }
        expectSame(before, snapshot(st), 0.0, "after redo: entries, scales and offsets as before");

        // [WHEN] Undone, then redone
        undo(score);
        expectHeldOnRest(st, held, 0.7, "after undo");
        expectSame(before, snapshot(st), 0.0, "after undo");
        redo(score);
        EXPECT_EQ(staffTypeChanges(st.first), (std::vector<StaffTypeChange*> { held }));
        EXPECT_EQ(held->staffType(), staff->staffType(st.first->tick()));
        EXPECT_TRUE(staffTypeChanges(st.mmRest).empty());

        const bool testMode = MScore::testMode;
        MScore::testMode = false;
        fullSave(score);
        MScore::testMode = testMode;
    }
}
