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

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "global/io/buffer.h"

#include "engraving/compat/scoreaccess.h"
#include "engraving/dom/chord.h"
#include "engraving/dom/excerpt.h"
#include "engraving/dom/factory.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/note.h"
#include "engraving/dom/part.h"
#include "engraving/dom/rest.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/staff.h"
#include "engraving/editing/editpart.h"
#include "engraving/editing/transaction/transaction.h"
#include "engraving/editing/transaction/undostack.h"
#include "engraving/infrastructure/localfileinfoprovider.h"
#include "engraving/infrastructure/mscreader.h"
#include "engraving/infrastructure/mscwriter.h"
#include "engraving/rw/mscloader.h"
#include "engraving/rw/mscsaver.h"

#include "utils/scorerw.h"

using namespace mu::engraving;
using namespace muse;
using namespace muse::io;

static const String PARTS_DATA_DIR(u"parts_data/");

// FontDaw (FD-314 load-rest-over-note): reading a project never changes the notes of the main score.
// The reader fills the holes in a bar's voices with rests. Those rests belong to the score that is read; they used to
// be added to the linked staves of the main score as well, on top of the notes there.
class LoadGapRestSteps
{
public:
    static constexpr int BARS = 2;
    static constexpr int ADDED_BARS = 3;

    using Score_ptr = std::unique_ptr<MasterScore>;

    // as the app: in test mode the ids are numbered, and those made while reading collide with the ones in the file
    LoadGapRestSteps()
        : m_testMode(MScore::testMode)
    {
        MScore::testMode = false;
    }

    ~LoadGapRestSteps()
    {
        MScore::testMode = m_testMode;
    }

    // A second staff in the same instrument, linked to the first one
    void addLinkedStaff(MasterScore* score)
    {
        edit(score, [score](Transaction&) {
            Staff* original = score->staves().back();
            Staff* staff = Factory::createStaff(original->part());
            staff->setPart(original->part());
            score->undoInsertStaff(staff, 1, false);
            Excerpt::cloneStaff(original, staff);
        });
    }

    void edit(MasterScore* score, const std::function<void(Transaction&)>& func)
    {
        score->startCmd(TranslatableString::untranslatable("Load gap rest tests"));
        func(score->transactionManager()->currentOrDummyTransaction());
        score->endCmd();
    }

    Score* addPart(MasterScore* score, const std::vector<int>& hiddenVoices = {}, staff_idx_t staffIdx = 0)
    {
        Excerpt* excerpt = Excerpt::createExcerptsFromParts({ score->parts().back() }, score).front();
        excerpt->setName(u"Part " + String::number(score->excerpts().size() + 1));
        edit(score, [score, excerpt](Transaction&) {
            score->initAndAddExcerpt(excerpt, false);
            excerpt->excerptScore()->undoChangeStyleVal(Sid::createMultiMeasureRests, false);
        });
        for (int voice : hiddenVoices) {
            edit(score, [excerpt, voice, staffIdx](Transaction& tx) {
                Score* part = excerpt->excerptScore();
                EXPECT_TRUE(EditPart::setVoiceVisible(tx, part, part->staff(staffIdx), voice, false));
            });
        }
        excerpt->excerptScore()->setIsOpen(true);
        return excerpt->excerptScore();
    }

    // Bars at the end, with notes in the voice
    void addBarsWithNotes(MasterScore* score, track_idx_t track, const Fraction& duration = Fraction(1, 8))
    {
        edit(score, [score, track, duration](Transaction&) {
            const Fraction start = score->endTick();
            score->appendMeasures(ADDED_BARS);
            int pitch = 60;
            for (Fraction tick = start; tick < score->endTick(); tick += duration) {
                enterNote(score, track, tick, duration, pitch);
                pitch = pitch == 67 ? 60 : pitch + 1;
            }
        });
        removeRestsOfAddedBars(score);
    }

    // As in the files saved before FD-328 (added-bar-part-voice): the added bars of a part that does not show voice 1 of a
    // staff have nothing in the part's voice 1, and the reader has to fill it. Now adding a bar gives such a part a rest,
    // which is linked to nothing.
    void removeRestsOfAddedBars(MasterScore* score)
    {
        edit(score, [score](Transaction&) {
            const Fraction start = score->firstMeasure()->ticks() * BARS;
            for (Excerpt* excerpt : score->excerpts()) {
                Score* part = excerpt->excerptScore();
                for (Measure* m = part->tick2measure(start); m; m = m->nextMeasure()) {
                    Segment* segment = m->first(SegmentType::ChordRest);
                    for (track_idx_t track = 0; segment && track < part->ntracks(); track += VOICES) {
                        EngravingItem* item = segment->element(track);
                        if (item && item->isRest() && !item->links()) {
                            part->doUndoRemoveElement(item);
                        }
                    }
                }
            }
        });
    }

    static void enterNote(Score* score, track_idx_t track, const Fraction& tick, const Fraction& duration, int pitch)
    {
        Segment* segment = score->tick2measure(tick)->undoGetSegment(SegmentType::ChordRest, tick);
        if (!segment->element(track)) {
            score->expandVoice(segment, track);
        }
        score->setNoteRest(segment, track, NoteVal(pitch), duration);
    }

    ByteArray save(MasterScore* score)
    {
        ByteArray data;
        Buffer buffer(&data);
        MscWriter::Params params;
        params.device = &buffer;
        MscWriter writer(params);
        EXPECT_TRUE(writer.open());
        EXPECT_TRUE(MscSaver(score->iocContext()).writeMscz(score, writer, /*createThumbnail*/ false));
        writer.close();
        return data;
    }

    Score_ptr load(ByteArray data)
    {
        Buffer buffer(&data);
        MscReader::Params params;
        params.device = &buffer;
        MscReader reader(params);
        EXPECT_TRUE(reader.open());

        Score_ptr score(compat::ScoreAccess::createMasterScore(nullptr));
        score->setFileInfoProvider(std::make_shared<LocalFileInfoProvider>(path_t()));
        ScoreLoad sl;
        EXPECT_TRUE(MscLoader().loadMscz(score.get(), reader, nullptr, /*ignoreVersionError*/ true));
        return score;
    }

    // Everything the bar holds in its voices, one line per bar: "track@position:content"
    static std::vector<std::string> bars(const Score* score, track_idx_t firstTrack = 0)
    {
        std::vector<std::string> result;
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            std::string bar;
            for (track_idx_t track = firstTrack; track < score->ntracks(); ++track) {
                for (const Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
                    const EngravingItem* item = s->element(track);
                    if (!item) {
                        continue;
                    }
                    bar += std::to_string(track - firstTrack) + "@" + s->rtick().reduced().toString().toStdString() + ":";
                    if (item->isChord()) {
                        for (const Note* note : toChord(item)->notes()) {
                            bar += std::to_string(note->pitch()) + ",";
                        }
                    } else {
                        bar += toRest(item)->isGap() ? "gap," : "rest,";
                    }
                    bar += toChordRest(item)->ticks().reduced().toString().toStdString() + " ";
                }
            }
            result.push_back(bar);
        }
        return result;
    }

    static void expectSound(MasterScore* score)
    {
        for (Score* s : score->scoreList()) {
            const Ret ret = s->sanityCheckLocal();
            EXPECT_TRUE(ret) << ret.text();
        }
    }

    // Saves, opens and saves again: the notes of the main score stay what they were
    Score_ptr expectSameAfterReopening(MasterScore* score)
    {
        const std::vector<std::string> before = bars(score);
        Score_ptr reopened = load(save(score));
        EXPECT_EQ(bars(reopened.get()), before) << "after opening";
        EXPECT_EQ(reopened->excerpts().size(), score->excerpts().size());
        if (bars(reopened.get()) != before) {
            return reopened;
        }

        // the part shows the same, but that its empty bars got their rest
        Score_ptr again = load(save(reopened.get()));
        EXPECT_EQ(bars(again.get()), before) << "after opening the second time";
        for (size_t i = 0; i < reopened->excerpts().size() && i < again->excerpts().size(); ++i) {
            EXPECT_EQ(bars(again->excerpts().at(i)->excerptScore()), bars(reopened->excerpts().at(i)->excerptScore()));
        }
        expectSound(reopened.get());
        return reopened;
    }

    static Rest* restAt(const Score* score, int bar, track_idx_t track)
    {
        const Measure* m = score->firstMeasure();
        while (m && bar--) {
            m = m->nextMeasure();
        }
        EngravingItem* item = m ? m->first(SegmentType::ChordRest)->element(track) : nullptr;
        return item && item->isRest() ? toRest(item) : nullptr;
    }

private:
    const bool m_testMode;
};

// Each test runs with the instrument as the first and as the second one of the score.
class Engraving_LoadGapRestTests : public LoadGapRestSteps, public ::testing::TestWithParam<int>
{
public:
    // The first voice of the instrument that the test is about, in the main score
    track_idx_t voiceOne() const { return GetParam() * VOICES; }

    // Instruments with one staff each; the last one is the one that the test is about
    Score_ptr createScore()
    {
        MasterScore* score = compat::ScoreAccess::createMasterScore(nullptr);
        for (int i = 0; i <= GetParam(); ++i) {
            Part* part = new Part(score);
            score->appendPart(part);
            score->appendStaff(Factory::createStaff(part));
        }
        score->appendMeasures(BARS);
        return Score_ptr(score);
    }
};

INSTANTIATE_TEST_SUITE_P(FirstAndSecondInstrument, Engraving_LoadGapRestTests, ::testing::Values(0, 1));

class Engraving_LoadGapRestScoreTests : public LoadGapRestSteps, public ::testing::Test
{
};

//---------------------------------------------------------
//   A part that does not show voice 1
//---------------------------------------------------------

TEST_P(Engraving_LoadGapRestTests, PartWithoutVoiceOne)
{
    Score_ptr score = createScore();
    addPart(score.get(), { 0 });
    addBarsWithNotes(score.get(), voiceOne());
    expectSameAfterReopening(score.get());
}

// A rest in place of a whole note leaves a bar that adds up: nothing would tell that the note is lost
TEST_P(Engraving_LoadGapRestTests, PartWithoutVoiceOneAndWholeNotes)
{
    Score_ptr score = createScore();
    addPart(score.get(), { 0 });
    addBarsWithNotes(score.get(), voiceOne(), Fraction(4, 4));
    expectSameAfterReopening(score.get());
}

TEST_P(Engraving_LoadGapRestTests, ClosedPartWithoutVoiceOne)
{
    Score_ptr score = createScore();
    Score* part = addPart(score.get(), { 0 });
    addBarsWithNotes(score.get(), voiceOne());
    part->setIsOpen(false);
    expectSameAfterReopening(score.get());
}

TEST_P(Engraving_LoadGapRestTests, TwoPartsWithoutVoiceOne)
{
    Score_ptr score = createScore();
    addPart(score.get(), { 0 });
    addPart(score.get(), { 0, 1 });
    addBarsWithNotes(score.get(), voiceOne());
    expectSameAfterReopening(score.get());
}

// An instrument with two staves, not linked to each other (a piano): the part does not show voice 1 of the second one
TEST_P(Engraving_LoadGapRestTests, PartWithoutVoiceOneOfTheSecondStaff)
{
    Score_ptr score = createScore();
    edit(score.get(), [&score](Transaction&) {
        Staff* staff = Factory::createStaff(score->parts().back());
        staff->setPart(score->parts().back());
        score->undoInsertStaff(staff, 1);
    });
    addPart(score.get(), { 0 }, 1);
    addBarsWithNotes(score.get(), voiceOne());
    edit(score.get(), [this, &score](Transaction&) {
        enterNote(score.get(), voiceOne() + VOICES, score->firstMeasure()->ticks() * BARS, Fraction(1, 4), 48);
    });
    expectSameAfterReopening(score.get());
}

// Bars added to a part without voice 1, and left empty: the rest that the reader gives the part has nothing to do with
// the rest in voice 1 of the main score. Notes entered there afterwards don't reach the part.
TEST_P(Engraving_LoadGapRestTests, EmptyBarsOfAPartWithoutVoiceOne)
{
    Score_ptr score = createScore();
    addPart(score.get(), { 0 });
    edit(score.get(), [&score](Transaction&) { score->appendMeasures(ADDED_BARS); });
    removeRestsOfAddedBars(score.get());

    Score_ptr reopened = expectSameAfterReopening(score.get());
    ASSERT_EQ(reopened->excerpts().size(), 1u);
    Score* part = reopened->excerpts().front()->excerptScore();
    ASSERT_TRUE(restAt(part, BARS, 0));
    ASSERT_TRUE(restAt(reopened.get(), BARS, voiceOne()));
    EXPECT_FALSE(restAt(part, BARS, 0)->findLinkedInScore(reopened.get()));

    if (GetParam() > 0) {
        return; // after reopening, this part's voices are not the ones it had (FD-323 part-ids-late)
    }

    const std::vector<std::string> partBefore = bars(part);
    edit(reopened.get(), [this, &reopened](Transaction&) {
        enterNote(reopened.get(), voiceOne(), reopened->firstMeasure()->ticks() * BARS, Fraction(1, 4), 60);
    });
    EXPECT_EQ(bars(part), partBefore);
    expectSound(reopened.get());

    // [WHEN] a note is entered in the voice that the part shows, in the middle of the bar
    edit(reopened.get(), [this, &reopened](Transaction&) {
        enterNote(reopened.get(), voiceOne() + 1, reopened->firstMeasure()->ticks() * BARS + Fraction(1, 4), Fraction(1, 4), 48);
    });
    EXPECT_NE(bars(part), partBefore);
    expectSound(reopened.get());
}

// Reopen, edit, save, reopen: a note is entered in the main score's voice 2, or in the part, which shows it as its voice
// 1, and deleted again. The part's own rest, which filled the added bar, is linked to nothing and has to make way for the
// note.
struct NoteAfterOpening
{
    bool enteredInThePart = false;
    Fraction position;
};

class Engraving_LoadGapRestEditTests : public LoadGapRestSteps, public ::testing::TestWithParam<NoteAfterOpening>
{
};

INSTANTIATE_TEST_SUITE_P(ScoreAndPart, Engraving_LoadGapRestEditTests, ::testing::Values(
                             NoteAfterOpening { false, Fraction(0, 1) },
                             NoteAfterOpening { false, Fraction(1, 4) },
                             NoteAfterOpening { false, Fraction(3, 4) },
                             NoteAfterOpening { true, Fraction(0, 1) },
                             NoteAfterOpening { true, Fraction(1, 4) },
                             NoteAfterOpening { true, Fraction(3, 4) }));

TEST_P(Engraving_LoadGapRestEditTests, NoteInTheShownVoiceAndDeletedAgain)
{
    constexpr track_idx_t VOICE_TWO = 1;
    Score_ptr score(compat::ScoreAccess::createMasterScore(nullptr));
    Part* instrument = new Part(score.get());
    score->appendPart(instrument);
    score->appendStaff(Factory::createStaff(instrument));
    score->appendMeasures(BARS);
    addPart(score.get(), { 0 });
    addBarsWithNotes(score.get(), 0);

    Score_ptr reopened = expectSameAfterReopening(score.get());
    ASSERT_EQ(reopened->excerpts().size(), 1u);
    Score* part = reopened->excerpts().front()->excerptScore();
    ASSERT_TRUE(restAt(part, BARS, 0));
    EXPECT_FALSE(restAt(part, BARS, 0)->links());
    EXPECT_FALSE(restAt(part, BARS, 0)->isGap());

    // [WHEN] a quarter note is entered in voice 2 of the main score, or in voice 1 of the part
    const Fraction tick = reopened->firstMeasure()->ticks() * BARS + GetParam().position;
    edit(reopened.get(), [this, &reopened, part, &tick](Transaction&) {
        if (GetParam().enteredInThePart) {
            // up to the note with rests, as in note input
            const Fraction barStart = tick - GetParam().position;
            for (Fraction t = barStart; t < tick; t += Fraction(1, 4)) {
                part->setNoteRest(part->tick2segment(t, true, SegmentType::ChordRest), 0, NoteVal(), Fraction(1, 4));
            }
            enterNote(part, 0, tick, Fraction(1, 4), 48);
        } else {
            enterNote(reopened.get(), VOICE_TWO, tick, Fraction(1, 4), 48);
        }
    });

    // [THEN] the part shows voice 2 of the main score in this bar, and nothing else
    auto voice = [](const Score* s, track_idx_t track) {
        std::string result;
        const Measure* m = s->tick2measure(s->firstMeasure()->ticks() * BARS);
        for (const Segment* seg = m->first(SegmentType::ChordRest); seg; seg = seg->next(SegmentType::ChordRest)) {
            const EngravingItem* item = seg->element(track);
            if (item) {
                result += seg->rtick().reduced().toString().toStdString() + (item->isChord() ? ":note," : ":rest,")
                          + toChordRest(item)->ticks().reduced().toString().toStdString() + " ";
            }
        }
        return result;
    };
    EXPECT_NE(voice(part, 0).find("note"), std::string::npos);
    EXPECT_EQ(voice(part, 0), voice(reopened.get(), VOICE_TWO));
    expectSound(reopened.get());
    const std::string partWithNote = voice(part, 0);

    // [THEN] saving and opening keeps it
    // Not for a note entered in the main score after the start of the bar: a debug build can't save it (FD-327 link-to-gap,
    // which needs no reading). The rest before the note is an invisible one in the main score, which is not written, and
    // a visible one in the part, linked to it.
    const bool canSave = GetParam().enteredInThePart || GetParam().position.isZero();
    Score_ptr withNote = canSave ? expectSameAfterReopening(reopened.get()) : std::move(reopened);
    EXPECT_EQ(voice(withNote->excerpts().front()->excerptScore(), 0), partWithNote);

    // [WHEN] the note is deleted again
    edit(withNote.get(), [&withNote, &tick](Transaction&) {
        EngravingItem* chord = withNote->tick2segment(tick, true, SegmentType::ChordRest)->element(VOICE_TWO);
        ASSERT_TRUE(chord && chord->isChord());
        withNote->deleteItem(chord);
    });

    // [THEN] the part has no note and still adds up, now and (see above) after saving and opening
    part = withNote->excerpts().front()->excerptScore();
    EXPECT_EQ(voice(part, 0).find("note"), std::string::npos);
    EXPECT_EQ(voice(part, 0), voice(withNote.get(), VOICE_TWO));
    expectSound(withNote.get());
    if (canSave) {
        expectSameAfterReopening(withNote.get());
    }
}

// The same hole in voice 1 of the main score and of an ordinary part: a file that was incomplete already. Each score gets
// a rest there, and the two are not linked. An edit across the rest then leaves the other score's bar too long.
// Disabled until FD-323 part-ids-late: the rests can only be linked once the part's voices are known while it is read.
TEST_F(Engraving_LoadGapRestScoreTests, DISABLED_SameHoleInVoiceOneOfScoreAndPart_FD323)
{
    Score_ptr score(compat::ScoreAccess::createMasterScore(nullptr));
    Part* instrument = new Part(score.get());
    score->appendPart(instrument);
    score->appendStaff(Factory::createStaff(instrument));
    score->appendMeasures(BARS);
    addPart(score.get());
    edit(score.get(), [&score](Transaction&) {
        enterNote(score.get(), 0, Fraction(0, 1), Fraction(1, 4), 60);
        EngravingItem* rest = score->firstMeasure()->findSegment(SegmentType::ChordRest, Fraction(1, 4))->element(0);
        ASSERT_TRUE(rest && rest->isRest());
        score->undoRemoveElement(rest); // in the part too
    });

    Score_ptr reopened = load(save(score.get()));
    ASSERT_EQ(reopened->excerpts().size(), 1u);
    Score* part = reopened->excerpts().front()->excerptScore();
    expectSound(reopened.get());

    edit(reopened.get(), [&reopened](Transaction&) {
        enterNote(reopened.get(), 0, Fraction(0, 1), Fraction(1, 2), 62);
    });
    EXPECT_EQ(bars(part), bars(reopened.get()));
    expectSound(reopened.get());
    expectSameAfterReopening(reopened.get());
}

//---------------------------------------------------------
//   Holes in a voice that is shown everywhere
//   The rests that fill them are linked, so that an edit next to the hole reaches every staff.
//---------------------------------------------------------

// A half note at the start of the first bar, and a hole after it
static void makeHole(MasterScore* score, track_idx_t track)
{
    LoadGapRestSteps::enterNote(score, track, Fraction(0, 1), Fraction(1, 2), 48);
    EngravingItem* item = score->firstMeasure()->findSegment(SegmentType::ChordRest, Fraction(1, 2))->element(track);
    ASSERT_TRUE(item && item->isRest());
    score->deleteItem(item);
    ASSERT_TRUE(toRest(item)->isGap());
}

static Rest* hole(const Score* score, track_idx_t track)
{
    const Segment* segment = score->firstMeasure()->findSegment(SegmentType::ChordRest, Fraction(1, 2));
    EngravingItem* item = segment ? segment->element(track) : nullptr;
    return item && item->isRest() && toRest(item)->isGap() ? toRest(item) : nullptr;
}

// The note goes, and the hole with it
static void deleteTheNote(MasterScore* score, track_idx_t track)
{
    EngravingItem* chord = score->firstMeasure()->first(SegmentType::ChordRest)->element(track);
    ASSERT_TRUE(chord && chord->isChord());
    score->deleteItem(chord);
    EngravingItem* rest = score->firstMeasure()->first(SegmentType::ChordRest)->element(track);
    ASSERT_TRUE(rest && rest->isRest());
    score->deleteItem(rest);
    ASSERT_FALSE(score->firstMeasure()->first(SegmentType::ChordRest)->element(track));
    ASSERT_FALSE(hole(score, track));
}

TEST_P(Engraving_LoadGapRestTests, HoleInAPart)
{
    Score_ptr score = createScore();
    addPart(score.get());
    edit(score.get(), [this, &score](Transaction&) { makeHole(score.get(), voiceOne() + 1); });

    Score_ptr reopened = expectSameAfterReopening(score.get());
    ASSERT_EQ(reopened->excerpts().size(), 1u);
    Score* part = reopened->excerpts().front()->excerptScore();
    ASSERT_TRUE(hole(reopened.get(), voiceOne() + 1));
    ASSERT_TRUE(hole(part, 1));
    if (GetParam() > 0) {
        return; // after reopening, the hole in this part is not linked (FD-323 part-ids-late)
    }

    EXPECT_EQ(hole(reopened.get(), voiceOne() + 1)->findLinkedInScore(part), hole(part, 1));

    edit(reopened.get(), [this, &reopened](Transaction&) { deleteTheNote(reopened.get(), voiceOne() + 1); });
    EXPECT_EQ(bars(part), bars(reopened.get(), voiceOne()));
    expectSound(reopened.get());
}

TEST_P(Engraving_LoadGapRestTests, HoleInALinkedStaffAndItsParts)
{
    Score_ptr score = createScore();
    addLinkedStaff(score.get());
    addPart(score.get());
    addPart(score.get());
    edit(score.get(), [this, &score](Transaction&) { makeHole(score.get(), voiceOne() + 1); });

    Score_ptr reopened = expectSameAfterReopening(score.get());
    ASSERT_TRUE(hole(reopened.get(), voiceOne() + 1));
    // two staves in the main score and in each of the two parts
    EXPECT_EQ(hole(reopened.get(), voiceOne() + 1)->linkList().size(), 6u);

    edit(reopened.get(), [this, &reopened](Transaction&) { deleteTheNote(reopened.get(), voiceOne() + 1); });
    for (Excerpt* excerpt : reopened->excerpts()) {
        EXPECT_EQ(bars(excerpt->excerptScore()), bars(reopened.get(), voiceOne()));
    }
    expectSound(reopened.get());
}

// A part that shows voices 2 to 4 as its voices 1 to 3: the hole is in voice 3 of the main score, voice 2 of the part.
// It is not linked (FD-323 part-ids-late), but nothing is added to voice 2 of the main score.
TEST_P(Engraving_LoadGapRestTests, HoleInAPartWithOtherVoices)
{
    Score_ptr score = createScore();
    addPart(score.get(), { 0 });
    edit(score.get(), [this, &score](Transaction&) { makeHole(score.get(), voiceOne() + 2); });

    Score_ptr reopened = expectSameAfterReopening(score.get());
    ASSERT_EQ(reopened->excerpts().size(), 1u);
    EXPECT_TRUE(hole(reopened.get(), voiceOne() + 2));
    EXPECT_TRUE(hole(reopened->excerpts().front()->excerptScore(), 1));
}

// The score of the report: two linked staves, and a part that does not show voice 1 of the second one
TEST_F(Engraving_LoadGapRestScoreTests, PartWithoutVoiceOneOfALinkedStaff)
{
    Score_ptr score(ScoreRW::readScore(PARTS_DATA_DIR + u"part-visible-tracks.mscx"));
    ASSERT_TRUE(score);
    addBarsWithNotes(score.get(), 0);
    expectSameAfterReopening(score.get());
}
