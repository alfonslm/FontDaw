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

// Fable's check of #493: M1 (melisma lengths in the full score) and M2 (what a multimeasure rest holds),
// for ScoreRepairs::removeBarsFromPartOnly (core/scorerepairs.h).

#include <gtest/gtest.h>

#include <filesystem>
#include <unistd.h>

#include "engraving/dom/linkedobjects.h"
#include "engraving/dom/lyrics.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/mscore.h"
#include "engraving/dom/stafftext.h"
#include "engraving/editing/editdata.h"
#include "engraving/infrastructure/mscwriter.h"
#include "engraving/rw/mscsaver.h"
#include "engraving/tests/utils/scorerw.h"
#include "global/io/buffer.h"
#include "global/io/file.h"

#include "core/partalignment.h"
#include "core/scorerepairs.h"

#include "scorerepairfixture.h"

using namespace mu::engraving;
using namespace mu::scorerepair;
using namespace mu::scorerepair::tests;
using namespace muse;

class ScoreRepair_RemoveBarsMMRestTests : public ::testing::Test, public ScoreRepairFixture
{
public:
    static constexpr int BARS = 8;

    //! As the wizard must (core/scorerepairs.h, step 6): the transaction ends laying out every part, also
    //! the ones that are not open, which MasterScore::update otherwise skips.
    static muse::Ret removeBars(Score* part, int first, int last)
    {
        part->startCmd(muse::TranslatableString::untranslatable("Score repair tests"));
        const muse::Ret ret = ScoreRepairs::removeBarsFromPartOnly(part, first, last);
        part->endCmd(/*rollback*/ false, /*layoutAllParts*/ true);
        return ret;
    }

    static void layoutAll(MasterScore* score)
    {
        for (Score* s : score->scoreList()) {
            s->doLayout();
        }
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

    //! Only the first bar of a multimeasure rest points at it; no bar inside a rest points at one; every
    //! rest ends where its last bar ends, inside the part (delta check of #493, S-c).
    //! `innerBars` false: skip the check that no bar inside a rest points at one. After a removal at the
    //! end of a rest, one layout leaves such a provisional pointer and a second layout clears it, as upstream
    //! (src/scorerepair/README.md, "Notes for b1").
    static void expectRestPointers(const Score* score, const char* step, bool innerBars = true)
    {
        SCOPED_TRACE(step);
        Fraction insideUntil(0, 1); // the end of the rest we are in
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            const Measure* rest = m->mmRest();
            if (m->tick() < insideUntil) {
                if (innerBars) {
                    EXPECT_FALSE(rest) << "bar " << m->measureIndex() + 1 << " is inside an earlier rest but points at one";
                }
                continue;
            }
            if (!rest) {
                continue;
            }
            EXPECT_EQ(rest->tick(), m->tick()) << "bar " << m->measureIndex() + 1 << " is not its rest's first bar";
            const Measure* last = rest->mmRestLast();
            ASSERT_TRUE(last) << "bar " << m->measureIndex() + 1;
            EXPECT_EQ(rest->tick() + rest->ticks(), last->endTick()) << "bar " << m->measureIndex() + 1
                                                                       << ": the rest's length is not its bars'";
            EXPECT_LE(last->endTick(), score->lastMeasure()->endTick()) << "bar " << m->measureIndex() + 1
                                                                        << ": the rest runs past the part's end";
            insideUntil = rest->tick() + rest->ticks();
        }
    }

    //! Writes the score with its parts and reads it back, with test mode off (as #489's full saves).
    static std::unique_ptr<MasterScore> saveAndReload(MasterScore* score, const std::string& name)
    {
        const std::filesystem::path path = std::filesystem::temp_directory_path()
                                           / ("fontdaw-" + name + "-" + std::to_string(::getpid()) + ".mscz");
        const bool testMode = MScore::testMode;
        MScore::testMode = false;
        ByteArray data;
        {
            muse::io::Buffer buffer(&data);
            MscWriter::Params params;
            params.device = &buffer;
            params.mode = MscIoMode::Zip;
            MscWriter writer(params);
            EXPECT_TRUE(writer.open());
            EXPECT_TRUE(MscSaver(score->iocContext()).writeMscz(score, writer, /*createThumbnail*/ false));
            writer.close();
        }
        EXPECT_TRUE(muse::io::File::writeFile(String::fromStdString(path.string()), data));
        std::unique_ptr<MasterScore> loaded(ScoreRW::readScore(String::fromStdString(path.string()), /*isAbsolutePath*/ true));
        MScore::testMode = testMode;
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return loaded;
    }

    static std::vector<Fraction> lyricTicks(const Score* score)
    {
        std::vector<Fraction> result;
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            for (const Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
                const EngravingItem* e = s->element(0);
                if (e && e->isChordRest()) {
                    for (const Lyrics* l : toChordRest(e)->lyrics()) {
                        result.push_back(l->ticks());
                    }
                }
            }
        }
        return result;
    }

    static void setLyricTicks(MasterScore* score, int bar, const Fraction& ticks)
    {
        cmd(score, [score, bar, ticks]() {
            ChordRest* cr = toChordRest(score->crMeasure(bar)->first(SegmentType::ChordRest)->element(0));
            cr->lyrics().front()->undoChangeProperty(Pid::LYRIC_TICKS, ticks);
        });
    }
};

// --- M1: melismas --------------------------------------------------------------------------------

TEST_F(ScoreRepair_RemoveBarsMMRestTests, AMelismaInTheFullScoreOverTheBarsIsRefused)
{
    // [GIVEN] A melisma in the full score from bar 4 into bar 6, and a part with two empty bars inserted
    // before its bar 5: in the part's numbering the inserted bars are at the ticks of the full score's bars
    // 5-6, which the melisma runs over
    auto score = createScore(BARS);
    for (int bar : { 3, 4, 5 }) {
        addNote(score.get(), bar); // chords under the melisma, so the layout draws its line
    }
    addLyric(score.get(), 3, "ah", LyricsSyllabic::SINGLE);
    setLyricTicks(score.get(), 3, Fraction(2, 1));
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    layoutAll(score.get());
    const std::vector<Fraction> before = lyricTicks(score.get());
    ASSERT_EQ(before.size(), 1u);
    ASSERT_EQ(before.front(), Fraction(2, 1));
    ASSERT_FALSE(score->unmanagedSpanners().empty()) << "the melisma line is laid out";

    // [WHEN] / [THEN] Removing the bars is refused, for the melisma; the lyric keeps its length
    const muse::Ret ret = removeBars(part, 4, 5);
    EXPECT_FALSE(ret.success());
    EXPECT_NE(ret.text().find("melisma"), std::string::npos) << ret.text();
    layoutAll(score.get());
    EXPECT_EQ(bars(part), BARS + 2);
    EXPECT_EQ(lyricTicks(score.get()), before);
}

TEST_F(ScoreRepair_RemoveBarsMMRestTests, AMelismaAfterTheBarsKeepsItsLengthThroughUndoAndRedo)
{
    // [GIVEN] A melisma in the full score over bars 7-8, after the part's inserted bars
    auto score = createScore(BARS);
    addNote(score.get(), 6);
    addNote(score.get(), 7);
    addLyric(score.get(), 6, "ah", LyricsSyllabic::SINGLE);
    setLyricTicks(score.get(), 6, Fraction(1, 1));
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, 4, 2);
    layoutAll(score.get());
    const std::vector<Fraction> fullBefore = lyricTicks(score.get());
    ASSERT_EQ(fullBefore.size(), 1u);

    // [WHEN] The bars are removed, then undone and redone
    ASSERT_TRUE(removeBars(part, 4, 5).success());
    layoutAll(score.get());

    // [THEN] The full score's lyric keeps its length (Lyrics::ticks) each time, and so does the part's
    EXPECT_EQ(lyricTicks(score.get()), fullBefore);
    EXPECT_EQ(lyricTicks(part), fullBefore);
    undo(score.get());
    layoutAll(score.get());
    EXPECT_EQ(lyricTicks(score.get()), fullBefore);
    EXPECT_EQ(lyricTicks(part), fullBefore);
    redo(score.get());
    layoutAll(score.get());
    EXPECT_EQ(lyricTicks(score.get()), fullBefore);
    EXPECT_EQ(lyricTicks(part), fullBefore);
}

// --- M2: what a multimeasure rest holds ---------------------------------------------------------

TEST_F(ScoreRepair_RemoveBarsMMRestTests, ARestWhollyInTheBars)
{
    // [GIVEN] Notes in every bar of the full score; a part with three empty bars appended, laid out with
    // multimeasure rests: one rest covers exactly the appended bars
    auto score = createScore(BARS);
    for (int bar = 0; bar < BARS; ++bar) {
        addNote(score.get(), bar);
    }
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);
    multimeasureRests(part, 2);
    ASSERT_TRUE(part->crMeasure(8)->mmRest()) << "a rest over bars 9-11";
    expectRestPointers(part, "before");

    // [WHEN] The three bars are removed, then undone, redone, saved and reloaded
    ASSERT_TRUE(removeBars(part, 8, 10).success());
    // checked after the removal's own transaction and its layout, not after another one (S-c)
    EXPECT_EQ(bars(part), BARS);
    EXPECT_EQ(bars(score.get()), BARS);
    expectRestPointers(part, "removed, after its own layout");

    undo(score.get());
    layoutAll(score.get());
    EXPECT_EQ(bars(part), BARS + 3);
    EXPECT_TRUE(part->crMeasure(8)->mmRest()) << "the rest is back";
    expectRestPointers(part, "undo");

    redo(score.get());
    layoutAll(score.get());
    EXPECT_EQ(bars(part), BARS);
    expectRestPointers(part, "redo");

    std::unique_ptr<MasterScore> loaded = saveAndReload(score.get(), "scorerepair-rest-inside");
    ASSERT_TRUE(loaded);
    ASSERT_EQ(loaded->excerpts().size(), 1u);
    Score* loadedPart = loaded->excerpts().front()->excerptScore();
    layoutAll(loaded.get());
    EXPECT_EQ(bars(loadedPart), BARS);
    EXPECT_TRUE(PartAligner::align(loaded.get(), loadedPart).inStep);
    expectRestPointers(loadedPart, "reloaded");
}

TEST_F(ScoreRepair_RemoveBarsMMRestTests, ARestStartingBeforeTheBarsToThePartsEnd)
{
    // [GIVEN] Notes in bars 1-6 only; a part with three empty bars appended, laid out with multimeasure
    // rests: one rest covers bars 7-11, starting before the appended bars
    auto score = createScore(BARS);
    for (int bar = 0; bar < 6; ++bar) {
        addNote(score.get(), bar);
    }
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);
    multimeasureRests(part, 2);
    Measure* restFirst = part->crMeasure(6);
    ASSERT_TRUE(restFirst->mmRest()) << "a rest from bar 7";
    ASSERT_EQ(restFirst->mmRest()->mmRestLast(), part->crMeasure(10)) << "to the part's end";

    // [WHEN] The appended bars are removed
    ASSERT_TRUE(removeBars(part, 8, 10).success());

    // [THEN] After the removal's own transaction and layout (S-c): the rest covers bars 7-8, the part's
    // end, and does not run past it; after a second layout no bar inside it points at a rest either
    EXPECT_EQ(bars(part), BARS);
    expectRestPointers(part, "removed, after its own layout", /*innerBars*/ false);
    part->doLayout();
    expectRestPointers(part, "removed, laid out again");
    if (Measure* rest = part->crMeasure(6)->mmRest()) {
        EXPECT_EQ(rest->mmRestLast(), part->crMeasure(7));
    }

    undo(score.get());
    layoutAll(score.get());
    EXPECT_EQ(bars(part), BARS + 3);
    expectRestPointers(part, "undo");
    redo(score.get());
    layoutAll(score.get());
    EXPECT_EQ(bars(part), BARS);
    expectRestPointers(part, "redo", /*innerBars*/ false);
    part->doLayout();
    expectRestPointers(part, "redo, laid out again");

    std::unique_ptr<MasterScore> loaded = saveAndReload(score.get(), "scorerepair-rest-before");
    ASSERT_TRUE(loaded);
    Score* loadedPart = loaded->excerpts().front()->excerptScore();
    layoutAll(loaded.get());
    EXPECT_EQ(bars(loadedPart), BARS);
    expectRestPointers(loadedPart, "reloaded");
}

TEST_F(ScoreRepair_RemoveBarsMMRestTests, ARestHoldingTextOrAChangeIsRefused)
{
    for (const char* what : { "text", "staff type change" }) {
        SCOPED_TRACE(what);
        // [GIVEN] The rest over the part's three appended bars holds staff text (on its first segment) or
        // a staff type change (in its el()), as a 5.0 file loads them
        auto score = createScore(BARS);
        for (int bar = 0; bar < BARS; ++bar) {
            addNote(score.get(), bar);
        }
        Score* part = addPart(score.get());
        insertBarsInOneScoreOnly(part, -1, 3);
        multimeasureRests(part, 2);
        Measure* rest = part->crMeasure(8)->mmRest();
        ASSERT_TRUE(rest);
        if (std::string(what) == "text") {
            Segment* seg = rest->first(SegmentType::ChordRest);
            ASSERT_TRUE(seg);
            StaffText* text = Factory::createStaffText(seg);
            text->setTrack(0);
            text->setPlainText(u"held by the rest");
            seg->add(text);
        } else {
            ASSERT_TRUE(holdChangeOnRest(part, 8));
        }

        // [WHEN] / [THEN] Removing the bars is refused, nothing changed
        EXPECT_FALSE(removeBars(part, 8, 10).success());
        EXPECT_EQ(bars(part), BARS + 3);
        EXPECT_EQ(bars(score.get()), BARS);
    }
}

// --- Delta check of #493 (S-a, S-b, S-d) ------------------------------------------------------------

TEST_F(ScoreRepair_RemoveBarsMMRestTests, ARestFromBarOneKeepsTheOpeningLinked)
{
    // [GIVEN] A part with nothing in it (one rest from bar 1 to its end, holding the opening time and key
    // signature that MMRestLayout moved onto it), three bars appended in the part only
    auto score = createScore(BARS);
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);
    multimeasureRests(part, 2);
    Measure* rest = part->crMeasure(0)->mmRest();
    ASSERT_TRUE(rest) << "one rest from bar 1";
    auto linkedOpening = [](const Score* s) {
        std::vector<const EngravingObject*> result;
        for (const Score* sc : { s }) {
            const Measure* first = sc->firstMeasure();
            for (const Measure* holder : { first, static_cast<const Measure*>(first->mmRest()) }) {
                if (!holder) {
                    continue;
                }
                for (const Segment* seg = holder->first(); seg; seg = seg->next()) {
                    if (!seg->isTimeSigType() && !seg->isKeySigType()) {
                        continue;
                    }
                    for (const EngravingItem* e : seg->elist()) {
                        if (e && e->links()) {
                            result.push_back(e);
                        }
                    }
                }
            }
        }
        return result;
    };
    const auto before = linkedOpening(part);
    ASSERT_FALSE(before.empty()) << "the part's opening signatures are linked to the full score's";

    // [WHEN] The appended bars are removed
    ASSERT_TRUE(removeBars(part, 8, 10).success());

    // [THEN] The opening signatures are still linked: the rest that starts at bar 1 was not unlinked (S-a)
    for (const EngravingObject* o : before) {
        EXPECT_TRUE(o->links() && o->links()->size() > 1) << "an opening signature lost its link to the full score";
    }
    EXPECT_EQ(bars(score.get()), BARS);
}

TEST_F(ScoreRepair_RemoveBarsMMRestTests, ARestStartingBeforeTheBarsHoldingAChangeIsRefused)
{
    // [GIVEN] Notes in bars 1-6; a part with three bars appended; a rest from bar 7 to the part's end
    // holds a staff type change (S-d)
    auto score = createScore(BARS);
    for (int bar = 0; bar < 6; ++bar) {
        addNote(score.get(), bar);
    }
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);
    multimeasureRests(part, 2);
    ASSERT_TRUE(holdChangeOnRest(part, 6));

    // [WHEN] / [THEN] Removing the appended bars, which that rest covers, is refused
    EXPECT_FALSE(removeBars(part, 8, 10).success());
    EXPECT_EQ(bars(part), BARS + 3);
}

TEST_F(ScoreRepair_RemoveBarsMMRestTests, AsLoadedWithMultimeasureRests)
{
    // [GIVEN] Notes in bars 1-6; a part with three bars appended and multimeasure rests on, saved and
    // read back, and the part NOT laid out (a part that is not open): read500 leaves a rest's next unset,
    // so mmRestLast() reaches to the part's last bar (S-b)
    auto score = createScore(BARS);
    for (int bar = 0; bar < 6; ++bar) {
        addNote(score.get(), bar);
    }
    Score* part = addPart(score.get());
    insertBarsInOneScoreOnly(part, -1, 3);
    multimeasureRests(part, 2);
    std::unique_ptr<MasterScore> loaded = saveAndReload(score.get(), "scorerepair-asloaded-rests");
    ASSERT_TRUE(loaded);
    ASSERT_EQ(loaded->excerpts().size(), 1u);
    Score* loadedPart = loaded->excerpts().front()->excerptScore();
    ASSERT_EQ(bars(loadedPart), BARS + 3);

    // [THEN] The bars before the rest are not "under" it, and the part's alignment is as before
    for (int bar = 0; bar < 6; ++bar) {
        EXPECT_FALSE(PartAligner::restOver(loadedPart->crMeasure(bar))) << "bar " << bar + 1;
    }
    const PartAlignment a = PartAligner::align(loaded.get(), loadedPart);
    EXPECT_TRUE(a.inStep);
    EXPECT_EQ(a.extraBars, std::vector<int>({ 8, 9, 10 }));
    EXPECT_TRUE(a.extraBarsWithContent.empty());

    // [WHEN] The appended bars are removed from the part as loaded
    ASSERT_TRUE(removeBars(loadedPart, 8, 10).success());

    // [THEN] Repaired; the full score keeps its bars
    EXPECT_EQ(bars(loadedPart), BARS);
    EXPECT_EQ(bars(loaded.get()), BARS);
    EXPECT_TRUE(PartAligner::align(loaded.get(), loadedPart).inStep);
    expectRestPointers(loadedPart, "removed, as loaded", /*innerBars*/ false);
    loadedPart->doLayout();
    expectRestPointers(loadedPart, "removed, as loaded, laid out again");
}
