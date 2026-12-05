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

#include <filesystem>
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>

#include "global/io/buffer.h"
#include "global/io/file.h"

#include "engraving/dom/chordrest.h"
#include "engraving/dom/linkedobjects.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/spanner.h"
#include "engraving/dom/mscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/score.h"
#include "engraving/dom/segment.h"
#include "engraving/editing/editdata.h"
#include "engraving/infrastructure/mscwriter.h"
#include "engraving/rw/mscsaver.h"
#include "engraving/tests/utils/scorerw.h"

#include "core/partalignment.h"
#include "core/scorerepairs.h"

#include "scorerepairfixture.h"

using namespace mu::engraving;
using namespace mu::scorerepair;
using namespace mu::scorerepair::tests;
using namespace muse;

class ScoreRepair_RemoveBarsFromPartOnlyTests : public ::testing::Test, public ScoreRepairFixture
{
protected:
    static constexpr int BARS = 8;

    //! The number of chords in each bar (rests do not count).
    static std::vector<int> chordsPerBar(const Score* score)
    {
        std::vector<int> result;
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            int n = 0;
            for (const Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
                for (track_idx_t track = 0; track < score->nstaves() * VOICES; ++track) {
                    const EngravingItem* e = s->element(track);
                    if (e && e->isChord()) {
                        ++n;
                    }
                }
            }
            result.push_back(n);
        }
        return result;
    }

    //! Every chord and rest in the part's bars is linked to a chord or rest of the full score at the
    //! same bar index.
    static void expectLinkedToTheSameBars(const MasterScore* fullScore, const Score* part)
    {
        int partBarIdx = 0;
        for (const Measure* m = part->firstMeasure(); m; m = m->nextMeasure(), ++partBarIdx) {
            SCOPED_TRACE("part bar " + std::to_string(partBarIdx));
            for (const Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
                for (track_idx_t track = 0; track < part->nstaves() * VOICES; ++track) {
                    const EngravingItem* e = s->element(track);
                    if (!e || !e->isChordRest()) {
                        continue;
                    }
                    bool found = false;
                    if (const LinkedObjects* links = e->links()) {
                        for (const EngravingObject* o : *links) {
                            if (o != e && o->score() == fullScore && o->isChordRest()) {
                                const Measure* twinBar = toChordRest(o)->measure();
                                found = twinBar && twinBar->measureIndex() == partBarIdx;
                            }
                        }
                    }
                    EXPECT_TRUE(found);
                }
            }
        }
    }

    //! The part is as long as the full score, in step, with no extra bars, and linked bar by bar.
    static void expectPartIsRepaired(MasterScore* fullScore, const Score* part)
    {
        EXPECT_EQ(bars(fullScore), BARS);
        EXPECT_EQ(bars(part), BARS);
        const PartAlignment a = PartAligner::align(fullScore, part);
        EXPECT_TRUE(a.inStep);
        EXPECT_TRUE(a.extraBars.empty());
        expectLinkedToTheSameBars(fullScore, part);
    }

    static muse::Ret removeBars(Score* part, int first, int last)
    {
        muse::Ret ret;
        cmd(part, [&]() {
            ret = ScoreRepairs::removeBarsFromPartOnly(part, first, last);
        });
        return ret;
    }

    struct TempFile {
        std::filesystem::path path;
        explicit TempFile(const std::string& name)
            : path(std::filesystem::temp_directory_path() / ("fontdaw-" + name + "-" + std::to_string(::getpid()) + ".mscz")) {}
        ~TempFile() { std::error_code ec; std::filesystem::remove(path, ec); }
    };

    static void fullSave(MasterScore* score, const std::filesystem::path& toFile)
    {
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
        ASSERT_TRUE(muse::io::File::writeFile(String::fromStdString(toFile.string()), data));
    }
};

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, RemovesEmptyExtraBarsAtTheEnd)
{
    // [GIVEN] A part with 3 empty bars at the end
    auto score = createScore(BARS);
    addNote(score.get(), 2);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);
    const std::vector<int> before = chordsPerBar(score.get());

    // [WHEN] They are removed from the part only
    const muse::Ret ret = removeBars(part, 8, 10);

    // [THEN] The part is in step again and the full score is untouched
    EXPECT_TRUE(ret.success());
    expectPartIsRepaired(score.get(), part);
    EXPECT_EQ(chordsPerBar(score.get()), before);
}

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, RemovesEmptyExtraBarsInBetween)
{
    // [GIVEN] A note in bar 6 (so there is linked content after the range), and a part with 2 empty
    // bars inserted before its bar 4
    auto score = createScore(BARS);
    addNote(score.get(), 6);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    ASSERT_EQ(bars(part), 10);
    const std::vector<int> before = chordsPerBar(score.get());

    // [WHEN] The two bars are removed from the part only
    const muse::Ret ret = removeBars(part, 4, 5);

    // [THEN] The part is in step again, its bar 6 holds the chord, linked to the full score's bar 6
    EXPECT_TRUE(ret.success());
    expectPartIsRepaired(score.get(), part);
    EXPECT_EQ(chordsPerBar(score.get()), before);
    EXPECT_EQ(chordsPerBar(part), before);
}

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, RefusesABarThatMatchesTheFullScore)
{
    // [GIVEN] A well-formed part
    auto score = createScore(BARS);
    Score* part = addPart(score.get());

    // [WHEN] Two of its bars that match the full score are asked to be removed
    const muse::Ret ret = removeBars(part, 2, 3);

    // [THEN] It is refused, and nothing changed
    EXPECT_FALSE(ret.success());
    EXPECT_EQ(bars(score.get()), BARS);
    EXPECT_EQ(bars(part), BARS);
    expectPartIsRepaired(score.get(), part);
}

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, RefusesABarWithContent)
{
    // [GIVEN] A part with 3 extra bars, one holding a note
    auto score = createScore(BARS);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);
    putUnlinkedNote(part, 9);

    // [WHEN] All three are asked to be removed
    const muse::Ret ret = removeBars(part, 8, 10);

    // [THEN] It is refused, and the part still has its 11 bars
    EXPECT_FALSE(ret.success());
    EXPECT_EQ(bars(part), 11);
    EXPECT_EQ(bars(score.get()), BARS);
    const PartAlignment a = PartAligner::align(score.get(), part);
    EXPECT_EQ(a.extraBarsWithContent, (std::vector<int> { 9 }));
}

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, UndoRestoresAndRedoRemovesAgain)
{
    // [GIVEN] The empty extra bars at the end removed
    auto score = createScore(BARS);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);
    ASSERT_TRUE(removeBars(part, 8, 10).success());
    ASSERT_EQ(bars(part), BARS);

    // [WHEN] The removal is undone
    EditData ed;
    score->undoRedo(true, &ed);

    // [THEN] The part has its 11 bars again, the full score never changed
    EXPECT_EQ(bars(part), 11);
    EXPECT_EQ(bars(score.get()), BARS);
    PartAlignment a = PartAligner::align(score.get(), part);
    EXPECT_EQ(a.extraBars, (std::vector<int> { 8, 9, 10 }));

    // [WHEN] It is redone
    score->undoRedo(false, &ed);

    // [THEN] The part has 8 bars again
    EXPECT_EQ(bars(part), BARS);
    EXPECT_EQ(bars(score.get()), BARS);
    a = PartAligner::align(score.get(), part);
    EXPECT_TRUE(a.inStep);
    EXPECT_TRUE(a.extraBars.empty());
}

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, SaveAndReloadAfterTheRemoval)
{
    // [GIVEN] The empty bars in between removed from the part
    auto score = createScore(BARS);
    addNote(score.get(), 6);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    ASSERT_TRUE(removeBars(part, 4, 5).success());

    // [WHEN] The score is saved with its parts and read back, with test mode off as in the app (and as
    // #489's full-save tests do): in test mode the element IDs of the full score and the part clash on reading
    TempFile tempFile("scorerepair-removebars");
    const bool testMode = MScore::testMode;
    MScore::testMode = false;
    fullSave(score.get(), tempFile.path);
    std::unique_ptr<MasterScore> loaded(ScoreRW::readScore(String::fromStdString(tempFile.path.string()), /*isAbsolutePath*/ true));
    MScore::testMode = testMode;
    ASSERT_TRUE(loaded);

    // [THEN] The reloaded part has 8 bars and is in step
    ASSERT_EQ(loaded->excerpts().size(), 1u);
    Score* loadedPart = loaded->excerpts().front()->excerptScore();
    ASSERT_TRUE(loadedPart);
    EXPECT_EQ(bars(loaded.get()), BARS);
    EXPECT_EQ(bars(loadedPart), BARS);
    const PartAlignment a = PartAligner::align(loaded.get(), loadedPart);
    EXPECT_TRUE(a.inStep);
    EXPECT_TRUE(a.extraBars.empty());
}

// Lines linked to the full score (the header of removeBarsFromPartOnly): undoInsertTime writes the
// shifted tick to every linked twin, so a line after the bars must land where its twin already is,
// and a line across the bars is refused.
TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, KeepsTheFullScoresLinesAfterARemovalInTheMiddle)
{
    // [GIVEN] A hairpin over bars 6-7 of the full score (linked in the part), and two bars inserted
    // in the part before its bar 4, so the part's hairpin is over its bars 8-9
    auto score = createScore(BARS);
    addHairpin(score.get(), 5, 7);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    const Fraction fullTick = score->crMeasure(5)->tick();
    const Fraction fullTick2 = score->crMeasure(7)->tick();
    for (Score* s : score->scoreList()) {
        s->doLayout();
    }
    const EngravingItem* fullStart = score->spanner().begin()->second->startElement();
    const EngravingItem* fullEnd = score->spanner().begin()->second->endElement();
    ASSERT_TRUE(fullStart && fullEnd);

    // [WHEN] The two bars are removed from the part
    ASSERT_TRUE(removeBars(part, 4, 5).success());

    // [THEN] The full score's hairpin has not moved, and the part's is over the same bars again
    ASSERT_EQ(score->spanner().size(), 1u);
    const Spanner* full = score->spanner().begin()->second;
    EXPECT_EQ(full->tick(), fullTick);
    EXPECT_EQ(full->tick2(), fullTick2);
    // undoInsertTime re-derives the start and end elements of the twin (case A): still the same
    EXPECT_EQ(full->startElement(), fullStart);
    EXPECT_EQ(full->endElement(), fullEnd);
    ASSERT_EQ(part->spanner().size(), 1u);
    const Spanner* inPart = part->spanner().begin()->second;
    EXPECT_EQ(inPart->tick(), fullTick);
    EXPECT_EQ(inPart->tick2(), fullTick2);
    EXPECT_TRUE(inPart->links() && inPart->links()->contains(full));

    // [THEN] Undo puts the part back as it was, and leaves the full score's hairpin where it is
    EditData ed;
    score->undoRedo(true, &ed);
    EXPECT_EQ(bars(part), BARS + 2);
    EXPECT_EQ(full->tick(), fullTick);
    EXPECT_EQ(full->tick2(), fullTick2);
    EXPECT_EQ(full->startElement(), fullStart);
    EXPECT_EQ(full->endElement(), fullEnd);
}

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, RefusesALinkedLineAcrossTheBars)
{
    // [GIVEN] A hairpin over bars 3-6 of the full score; the part's runs across its inserted bars
    auto score = createScore(BARS);
    addHairpin(score.get(), 2, 6);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    const Spanner* full = score->spanner().begin()->second;
    const Fraction fullTick = full->tick();
    const Fraction fullTick2 = full->tick2();

    // [WHEN] Removing the bars under it
    const muse::Ret ret = removeBars(part, 4, 5);

    // [THEN] Refused, nothing changed
    EXPECT_FALSE(ret.success());
    EXPECT_EQ(bars(part), BARS + 2);
    EXPECT_EQ(bars(score.get()), BARS);
    EXPECT_EQ(full->tick(), fullTick);
    EXPECT_EQ(full->tick2(), fullTick2);
}

// Fable, delta check of #492 (A): undoRemoveMeasures must move the staff type entries of later changes
// back with their bars (moveStaffTypeChanges true); with false they kept their old ticks.
TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, AStaffTypeChangeAfterARemovalInTheMiddleKeepsItsBars)
{
    // [GIVEN] A change to 3 lines at bar 7 of the full score (linked in the part), and two bars
    // inserted in the part before its bar 5, so the part's change is at its bar 9
    auto score = createScore(BARS);
    addStaffTypeChange(score.get(), 6, 3);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    ASSERT_EQ(linesAt(part, 8), 3);
    ASSERT_EQ(linesAt(part, 7), 5);

    auto expectRepaired = [this](MasterScore* full, Score* p, const char* step) {
        SCOPED_TRACE(step);
        EXPECT_EQ(bars(p), BARS);
        for (Score* s : { static_cast<Score*>(full), p }) {
            SCOPED_TRACE(s->isMaster() ? "full score" : "part");
            EXPECT_EQ(linesAt(s, 5), 5);
            EXPECT_EQ(linesAt(s, 6), 3);
            EXPECT_EQ(linesAt(s, 7), 3);
        }
    };

    // [WHEN] The two bars are removed from the part
    ASSERT_TRUE(removeBars(part, 4, 5).success());
    expectRepaired(score.get(), part, "removed");

    // [THEN] Undo restores the part's own layout of types, redo repairs it again
    EditData ed;
    score->undoRedo(true, &ed);
    EXPECT_EQ(bars(part), BARS + 2);
    EXPECT_EQ(linesAt(part, 7), 5);
    EXPECT_EQ(linesAt(part, 8), 3);
    EXPECT_EQ(linesAt(score.get(), 5), 5);
    EXPECT_EQ(linesAt(score.get(), 6), 3);
    score->undoRedo(false, &ed);
    expectRepaired(score.get(), part, "redo");

    // [THEN] And it survives a save and reload, with test mode off as in SaveAndReloadAfterTheRemoval
    TempFile tempFile("scorerepair-stc");
    const bool testMode = MScore::testMode;
    MScore::testMode = false;
    fullSave(score.get(), tempFile.path);
    std::unique_ptr<MasterScore> loaded(ScoreRW::readScore(String::fromStdString(tempFile.path.string()), /*isAbsolutePath*/ true));
    MScore::testMode = testMode;
    ASSERT_TRUE(loaded);
    ASSERT_EQ(loaded->excerpts().size(), 1u);
    expectRepaired(loaded.get(), loaded->excerpts().front()->excerptScore(), "reloaded");
}

// Fable, delta check of #492 (should 1): the part's undoInsertTime ends with InsertTimeUnmanagedSpanner over
// every score, which shifts the full score's lines of lyrics too; the full layout after the removal must
// draw them from their lyrics again.
TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, TheFullScoresLyricsLinesStayAfterARemovalInTheMiddle)
{
    // [GIVEN] "la-la" over bars 6-7 of the full score (a dash between them),
    // a part made from it, two bars inserted in the part before its bar 5, everything laid out
    auto score = createScore(BARS);
    addNote(score.get(), 5);
    addNote(score.get(), 6);
    addLyric(score.get(), 5, "la", LyricsSyllabic::BEGIN);
    addLyric(score.get(), 6, "la", LyricsSyllabic::END);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    auto layoutAll = [&score]() {
        for (Score* s : score->scoreList()) {
            s->doLayout();
        }
    };
    auto lyricsLines = [](const Score* s) {
        std::vector<std::pair<int, int> > result;
        for (const Spanner* sp : s->unmanagedSpanners()) {
            result.push_back({ sp->tick().ticks(), sp->tick2().ticks() });
        }
        std::sort(result.begin(), result.end());
        return result;
    };
    layoutAll();
    const auto before = lyricsLines(score.get());
    ASSERT_FALSE(before.empty()) << "the dash between the two syllables is laid out";

    // [WHEN] The two bars are removed from the part, and everything is laid out
    ASSERT_TRUE(removeBars(part, 4, 5).success());
    layoutAll();

    // [THEN] The full score's lines of lyrics are where they were; the part's are at the same bars
    EXPECT_EQ(lyricsLines(score.get()), before);
    EXPECT_EQ(lyricsLines(part), before);

    // [THEN] Through undo and redo too
    EditData ed;
    score->undoRedo(true, &ed);
    layoutAll();
    EXPECT_EQ(lyricsLines(score.get()), before);
    score->undoRedo(false, &ed);
    layoutAll();
    EXPECT_EQ(lyricsLines(score.get()), before);
    EXPECT_EQ(lyricsLines(part), before);
}

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, RefusesAStaffTypeEntryWithoutAChangeInTheBars)
{
    // [GIVEN] A part with two empty bars inserted before its bar 5, and a staff type entry at the first
    // of them with no change element (as older files can hold, FD-213)
    auto score = createScore(BARS);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    const Fraction tick = part->crMeasure(4)->tick();
    part->staff(0)->setStaffType(tick, *part->staff(0)->staffType(tick));
    ASSERT_TRUE(part->staff(0)->isStaffTypeStartFrom(tick));

    // [WHEN] / [THEN] Removing the bars is refused, nothing changed
    EXPECT_FALSE(removeBars(part, 4, 5).success());
    EXPECT_EQ(bars(part), BARS + 2);
}

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, RefusesALinkedLineAfterTheBarsThatWouldMove)
{
    // [GIVEN] A hairpin over bars 6-7 of the full score, two bars inserted in the part before its bar 5,
    // and then the full score's hairpin moved one bar later with a direct setter, so the part's hairpin
    // after the removal would not land on its twin
    auto score = createScore(BARS);
    addHairpin(score.get(), 5, 7);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    ASSERT_EQ(score->spanner().size(), 1u);
    Spanner* full = score->spanner().begin()->second;
    const Fraction barLength = score->crMeasure(0)->ticks();
    const Fraction fullTick = full->tick() + barLength;
    const Fraction fullTick2 = full->tick2() + barLength;
    score->removeSpanner(full);
    full->setTick(fullTick);
    full->setTick2(fullTick2);
    score->addSpanner(full);

    // [WHEN] Removing the bars
    const muse::Ret ret = removeBars(part, 4, 5);

    // [THEN] Refused, nothing changed
    EXPECT_FALSE(ret.success());
    EXPECT_EQ(bars(part), BARS + 2);
    EXPECT_EQ(bars(score.get()), BARS);
    EXPECT_EQ(full->tick(), fullTick);
    EXPECT_EQ(full->tick2(), fullTick2);
}

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, ALinkedLineEndingAtTheBarsIsLeftAlone)
{
    // [GIVEN] A hairpin over bars 3-4 of the full score; it ends exactly where the part's inserted bars begin
    auto score = createScore(BARS);
    addHairpin(score.get(), 2, 4);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    ASSERT_EQ(score->spanner().size(), 1u);
    const Spanner* full = score->spanner().begin()->second;
    const Fraction fullTick = full->tick();
    const Fraction fullTick2 = full->tick2();

    // [WHEN] The two bars are removed from the part
    const muse::Ret ret = removeBars(part, 4, 5);

    // [THEN] It succeeds, the full score's hairpin has not moved, the part's is where its twin is
    EXPECT_TRUE(ret.success());
    EXPECT_EQ(bars(part), BARS);
    EXPECT_EQ(full->tick(), fullTick);
    EXPECT_EQ(full->tick2(), fullTick2);
    ASSERT_EQ(part->spanner().size(), 1u);
    const Spanner* inPart = part->spanner().begin()->second;
    EXPECT_EQ(inPart->tick(), full->tick());
    EXPECT_EQ(inPart->tick2(), full->tick2());
}

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, AsLoadedOutOfStepPartIsRepaired)
{
    // [GIVEN] A part with two bars in between that the full score does not have, saved and reloaded
    auto score = createScore(BARS);
    addNote(score.get(), 6);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    const std::vector<int> before = chordsPerBar(score.get());

    TempFile tempFile("scorerepair-removebars-asloaded");
    const bool testMode = MScore::testMode;
    MScore::testMode = false;
    fullSave(score.get(), tempFile.path);
    std::unique_ptr<MasterScore> loaded(ScoreRW::readScore(String::fromStdString(tempFile.path.string()), /*isAbsolutePath*/ true));
    MScore::testMode = testMode;
    ASSERT_TRUE(loaded);
    ASSERT_EQ(loaded->excerpts().size(), 1u);
    Score* loadedPart = loaded->excerpts().front()->excerptScore();
    ASSERT_TRUE(loadedPart);
    EXPECT_EQ(bars(loadedPart), BARS + 2);
    const PartAlignment a = PartAligner::align(loaded.get(), loadedPart);
    EXPECT_EQ(a.extraBars, (std::vector<int> { 4, 5 }));

    // [WHEN] The bars are removed from the reloaded part
    const muse::Ret ret = removeBars(loadedPart, 4, 5);

    // [THEN] It succeeds, the full score is unchanged and the part is in step
    EXPECT_TRUE(ret.success());
    EXPECT_EQ(chordsPerBar(loaded.get()), before);
    EXPECT_EQ(chordsPerBar(loadedPart), before);
    expectPartIsRepaired(loaded.get(), loadedPart);
}

// Delta check of #493 (S-d, for S1): every linked twin counts, not only the full score's.
TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, RefusesWhenATwinInAnotherPartWouldMove)
{
    // [GIVEN] A hairpin over bars 6-7, two parts of the same instrument (both with it, linked); two bars
    // inserted in the first part before its bar 5; the second part's hairpin moved a bar later, directly
    auto score = createScore(BARS);
    addHairpin(score.get(), 5, 7);
    Score* partA = addPart(score.get());
    Score* partB = addPart(score.get());
    insertBarsInOneScoreOnly(partA, 4, 2);
    ASSERT_EQ(partB->spanner().size(), 1u);
    Spanner* inB = partB->spanner().begin()->second;
    const Fraction bar = score->crMeasure(1)->tick();
    const Fraction t = inB->tick() + bar;
    const Fraction t2 = inB->tick2() + bar;
    partB->removeSpanner(inB);
    inB->setTick(t);
    inB->setTick2(t2);
    partB->addSpanner(inB);

    // [WHEN] / [THEN] Removing the first part's bars is refused: its hairpin would land where the full
    // score's twin is, but not where the second part's is, and undoInsertTime writes to both
    const muse::Ret ret = removeBars(partA, 4, 5);
    EXPECT_FALSE(ret.success());
    EXPECT_NE(ret.text().find("would move"), std::string::npos) << ret.text();
    EXPECT_EQ(bars(partA), BARS + 2);
    EXPECT_EQ(inB->tick(), t);
}

TEST_F(ScoreRepair_RemoveBarsFromPartOnlyTests, RefusesALineLinkedIntoAPartButNotTheFullScore)
{
    // [GIVEN] As above, but the full score's hairpin is taken out of the links (the two parts' hairpins
    // stay linked to each other only)
    auto score = createScore(BARS);
    addHairpin(score.get(), 5, 7);
    Score* partA = addPart(score.get());
    addPart(score.get());
    insertBarsInOneScoreOnly(partA, 4, 2);
    Spanner* full = score->spanner().begin()->second;
    full->unlink();
    ASSERT_TRUE(partA->spanner().begin()->second->links());

    // [WHEN] / [THEN] Refused, with that reason
    const muse::Ret ret = removeBars(partA, 4, 5);
    EXPECT_FALSE(ret.success());
    EXPECT_NE(ret.text().find("not into the full score"), std::string::npos) << ret.text();
    EXPECT_EQ(bars(partA), BARS + 2);
}
