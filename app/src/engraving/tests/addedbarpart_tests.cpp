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

#include <array>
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
#include "engraving/dom/timesig.h"
#include "engraving/editing/editpart.h"
#include "engraving/editing/edittimesig.h"
#include "engraving/editing/splitjoinmeasure.h"
#include "engraving/editing/transaction/transaction.h"
#include "engraving/editing/transaction/undostack.h"
#include "engraving/infrastructure/localfileinfoprovider.h"
#include "engraving/infrastructure/mscreader.h"
#include "engraving/infrastructure/mscwriter.h"
#include "engraving/rw/mscloader.h"
#include "engraving/rw/mscsaver.h"

using namespace mu::engraving;
using namespace muse;
using namespace muse::io;

// FontDaw (FD-328 added-bar-part-voice): a bar added to the score is complete in every part, also in a part that does not
// show the voice in which the main score gets its rest. The app checks this when it saves (Score::sanityCheckLocal) and
// calls the score corrupted otherwise.
// Each test runs with the instrument as the first and as the second one of the score.
class Engraving_AddedBarPartTests : public ::testing::TestWithParam<int>
{
public:
    static constexpr int BARS = 4;

    // as the app: in test mode the ids are numbered, and those made while reading collide with the ones in the file
    Engraving_AddedBarPartTests()
        : m_testMode(MScore::testMode)
    {
        MScore::testMode = false;
    }

    ~Engraving_AddedBarPartTests() override
    {
        MScore::testMode = m_testMode;
    }

    void SetUp() override
    {
        m_score.reset(compat::ScoreAccess::createMasterScore(nullptr));
        for (int i = 0; i <= GetParam(); ++i) {
            Part* part = new Part(m_score.get());
            m_score->appendPart(part);
            m_score->appendStaff(Factory::createStaff(part));
        }
        m_score->appendMeasures(BARS);
    }

    MasterScore* score() const { return m_score.get(); }

    // The first voice of the instrument that the test is about, in the main score
    track_idx_t voiceOne() const { return GetParam() * VOICES; }

    void edit(const std::function<void(Transaction&)>& func)
    {
        score()->startCmd(TranslatableString::untranslatable("Added bar part tests"));
        func(score()->transactionManager()->currentOrDummyTransaction());
        score()->endCmd();
    }

    Score* addPart(const std::vector<int>& hiddenVoices = {})
    {
        Excerpt* excerpt = Excerpt::createExcerptsFromParts({ score()->parts().back() }, score()).front();
        excerpt->setName(u"Part " + String::number(score()->excerpts().size() + 1));
        edit([this, excerpt](Transaction&) {
            score()->initAndAddExcerpt(excerpt, false);
            excerpt->excerptScore()->undoChangeStyleVal(Sid::createMultiMeasureRests, false);
        });
        for (int voice : hiddenVoices) {
            edit([excerpt, voice](Transaction& tx) {
                Score* part = excerpt->excerptScore();
                EXPECT_TRUE(EditPart::setVoiceVisible(tx, part, part->staff(0), voice, false));
            });
        }
        return excerpt->excerptScore();
    }

    // before the bar with this number, or at the end
    void insertBar(int before = -1)
    {
        edit([this, before](Transaction&) {
            score()->insertMeasure(before < 0 ? nullptr : bar(score(), before));
        });
    }

    void enterNote(track_idx_t track, const Fraction& tick, const Fraction& duration = Fraction(1, 4))
    {
        edit([this, track, tick, duration](Transaction&) {
            Segment* segment = score()->tick2measure(tick)->undoGetSegment(SegmentType::ChordRest, tick);
            if (!segment->element(track)) {
                score()->expandVoice(segment, track);
            }
            score()->setNoteRest(segment, track, NoteVal(60), duration);
        });
    }

    // from the bar with this number
    void changeTimeSig(Transaction& tx, const Fraction& timeSig, int number = 0)
    {
        TimeSig* ts = Factory::createTimeSig(score()->dummy());
        ts->setSig(timeSig, TimeSigType::NORMAL);
        EditTimeSig::addTimeSig(tx, score(), bar(score(), number), 0, ts, false);
    }

    // What a bar holds before the edit, in voice 1 or 2 of the main score
    enum class Notes {
        VoiceOne, VoiceTwo, VoiceTwoFromTheThirdBeat
    };
    static constexpr std::array ALL_NOTES { Notes::VoiceOne, Notes::VoiceTwo, Notes::VoiceTwoFromTheThirdBeat };

    // The main score fills voice 2 before a note on the third beat with an invisible rest. The part has a rest there that is
    // linked to it, and a debug build can't save that (FD-327 link-to-gap).
    static bool canSave(Notes notes) { return notes != Notes::VoiceTwoFromTheThirdBeat; }

    void enterNotes(int number, Notes notes)
    {
        const track_idx_t track = voiceOne() + (notes == Notes::VoiceOne ? 0 : 1);
        const Fraction tick = bar(score(), number)->tick();
        if (notes != Notes::VoiceTwoFromTheThirdBeat) {
            enterNote(track, tick);
            enterNote(track, tick + Fraction(1, 4));
        } else {
            enterNote(track, tick + Fraction(1, 2));
        }
    }

    static Measure* bar(const Score* score, int number)
    {
        Measure* m = score->firstMeasure();
        while (m && number--) {
            m = m->nextMeasure();
        }
        return m;
    }

    // What the voice holds, one entry per bar
    static std::vector<std::string> voice(const Score* score, track_idx_t track)
    {
        std::vector<std::string> result;
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            std::string text;
            for (const Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
                const EngravingItem* item = s->element(track);
                if (item) {
                    text += s->rtick().reduced().toString().toStdString() + (item->isChord() ? ":note," : ":rest,")
                            + toChordRest(item)->ticks().reduced().toString().toStdString() + " ";
                }
            }
            result.push_back(text);
        }
        return result;
    }

    // Voice 1 and 2 of the main score and voice 1 of the parts
    std::vector<std::vector<std::string> > voices() const
    {
        std::vector<std::vector<std::string> > result = { voice(score(), voiceOne()), voice(score(), voiceOne() + 1) };
        for (const Excerpt* excerpt : score()->excerpts()) {
            result.push_back(voice(excerpt->excerptScore(), 0));
        }
        return result;
    }

    // The check that the app makes when it saves
    static void expectSound(MasterScore* score, const std::string& when)
    {
        for (Score* s : score->scoreList()) {
            const Ret ret = s->sanityCheckLocal();
            EXPECT_TRUE(ret) << when << ": " << ret.text();
        }
    }

    void expectSound(const std::string& when) const { expectSound(score(), when); }

    // Saves and opens: every score is complete, and the main score holds what it held
    void expectSoundAfterReopening() const
    {
        ByteArray data;
        {
            Buffer buffer(&data);
            MscWriter::Params params;
            params.device = &buffer;
            MscWriter writer(params);
            ASSERT_TRUE(writer.open());
            ASSERT_TRUE(MscSaver(score()->iocContext()).writeMscz(score(), writer, /*createThumbnail*/ false));
            writer.close();
        }
        Buffer buffer(&data);
        MscReader::Params params;
        params.device = &buffer;
        MscReader reader(params);
        ASSERT_TRUE(reader.open());
        std::unique_ptr<MasterScore> reopened(compat::ScoreAccess::createMasterScore(nullptr));
        reopened->setFileInfoProvider(std::make_shared<LocalFileInfoProvider>(path_t()));
        ScoreLoad sl;
        ASSERT_TRUE(MscLoader().loadMscz(reopened.get(), reader, nullptr, /*ignoreVersionError*/ true));

        EXPECT_EQ(reopened->excerpts().size(), score()->excerpts().size());
        EXPECT_EQ(voice(reopened.get(), voiceOne()), voice(score(), voiceOne()));
        EXPECT_EQ(voice(reopened.get(), voiceOne() + 1), voice(score(), voiceOne() + 1));
        for (size_t i = 0; i < reopened->excerpts().size() && i < score()->excerpts().size(); ++i) {
            EXPECT_EQ(voice(reopened->excerpts().at(i)->excerptScore(), 0), voice(score()->excerpts().at(i)->excerptScore(), 0));
        }
        expectSound(reopened.get(), "after opening");
    }

    // [WHEN] the edit is made [THEN] every score is complete, also after undo, redo, and saving and opening
    void editAndExpectSound(const std::function<void(Transaction&)>& func, bool canSave = true)
    {
        expectSound("before");
        const auto before = voices();
        edit(func);
        const auto after = voices();
        EXPECT_NE(after, before) << "the edit did nothing";
        expectSound("after the edit");

        score()->undoRedo(true, nullptr);
        EXPECT_EQ(voices(), before);
        expectSound("after undo");

        score()->undoRedo(false, nullptr);
        EXPECT_EQ(voices(), after);
        expectSound("after redo");
        if (canSave) {
            expectSoundAfterReopening();
        }
    }

    // The part in the states that matter to an edit
    enum class PartState {
        Open, Closed, MultiMeasureRests
    };

    // Runs the test with a new score for each state of a part that does not show voice 1
    void forEachPartState(const std::function<void()>& prepare, const std::function<void()>& test)
    {
        for (PartState state : { PartState::Open, PartState::Closed, PartState::MultiMeasureRests }) {
            SCOPED_TRACE(state == PartState::Open ? "open" : state == PartState::Closed ? "closed" : "multimeasure rests");
            SetUp();
            prepare();
            Score* part = addPart({ 0 });
            part->setIsOpen(state != PartState::Closed);
            if (state == PartState::MultiMeasureRests) {
                edit([part](Transaction&) { part->undoChangeStyleVal(Sid::createMultiMeasureRests, true); });
                bool hasMMRest = false;
                for (const Measure* m = part->firstMeasureMM(); m; m = m->nextMeasureMM()) {
                    hasMMRest |= m->isMMRest();
                }
                ASSERT_TRUE(hasMMRest);
            }
            test();
        }
    }

    static Rest* fullBarRest(const Score* score, int number, track_idx_t track)
    {
        const Measure* m = bar(score, number);
        const Segment* s = m ? m->first(SegmentType::ChordRest) : nullptr;
        EngravingItem* item = s ? s->element(track) : nullptr;
        return item && item->isRest() && toRest(item)->durationType().type() == DurationType::V_MEASURE ? toRest(item) : nullptr;
    }

    // [WHEN] a bar is added [THEN] the part has a rest of its own there, also after undo and redo
    void addBarAndExpectRest(Score* part, int before)
    {
        const int number = before < 0 ? BARS : before;
        const std::vector<std::string> partBefore = voice(part, 0);
        const std::vector<std::string> scoreBefore = voice(score(), voiceOne());

        auto expectAdded = [&](const std::string& when) {
            expectSound(when);
            EXPECT_EQ(voice(part, 0).size(), partBefore.size() + 1) << when;
            Rest* rest = fullBarRest(part, number, 0);
            ASSERT_TRUE(rest) << when;
            EXPECT_FALSE(rest->isGap()) << when;
            EXPECT_EQ(rest->ticks(), bar(part, number)->ticks()) << when;
            // it is the part's own: voice 1 of the main score is not what the part shows
            EXPECT_FALSE(rest->links()) << when;
            ASSERT_TRUE(fullBarRest(score(), number, voiceOne())) << when;
        };

        insertBar(before);
        expectAdded("after adding");
        const std::vector<std::string> partAfter = voice(part, 0);
        const std::vector<std::string> scoreAfter = voice(score(), voiceOne());

        score()->undoRedo(true, nullptr);
        EXPECT_EQ(voice(part, 0), partBefore);
        EXPECT_EQ(voice(score(), voiceOne()), scoreBefore);
        expectSound("after undo");

        score()->undoRedo(false, nullptr);
        EXPECT_EQ(voice(part, 0), partAfter);
        EXPECT_EQ(voice(score(), voiceOne()), scoreAfter);
        expectAdded("after redo");
        expectSoundAfterReopening();
    }

private:
    const bool m_testMode;
    std::unique_ptr<MasterScore> m_score;
};

INSTANTIATE_TEST_SUITE_P(FirstAndSecondInstrument, Engraving_AddedBarPartTests, ::testing::Values(0, 1));

TEST_P(Engraving_AddedBarPartTests, BarAtTheEnd)
{
    addBarAndExpectRest(addPart({ 0 }), -1);
}

TEST_P(Engraving_AddedBarPartTests, BarInTheMiddle)
{
    addBarAndExpectRest(addPart({ 0 }), 2);
}

TEST_P(Engraving_AddedBarPartTests, BarAtTheStart)
{
    addBarAndExpectRest(addPart({ 0 }), 0);
}

// In 3/4 the rest is as long as the bar
TEST_P(Engraving_AddedBarPartTests, BarInAnotherTimeSignature)
{
    Score* part = addPart({ 0 });
    edit([this](Transaction& tx) { changeTimeSig(tx, Fraction(3, 4)); });
    insertBar();
    Rest* rest = fullBarRest(part, int(voice(part, 0).size()) - 1, 0);
    ASSERT_TRUE(rest);
    EXPECT_EQ(rest->ticks(), Fraction(3, 4));
}

TEST_P(Engraving_AddedBarPartTests, TwoPartsWithoutVoiceOne)
{
    Score* first = addPart({ 0 });
    Score* second = addPart({ 0, 1 });
    insertBar();
    EXPECT_TRUE(fullBarRest(first, BARS, 0));
    EXPECT_TRUE(fullBarRest(second, BARS, 0));
    expectSound("after adding");
}

// A part that shows voice 1 gets the main score's rest, linked, and no second one
TEST_P(Engraving_AddedBarPartTests, PartsThatShowVoiceOne)
{
    Score* ordinary = addPart();
    Score* withoutVoiceTwo = addPart({ 1 });
    insertBar(2);
    for (Score* part : { ordinary, withoutVoiceTwo }) {
        Rest* rest = fullBarRest(part, 2, 0);
        ASSERT_TRUE(rest);
        EXPECT_EQ(rest->findLinkedInScore(score()), fullBarRest(score(), 2, voiceOne()));
    }
    expectSound("after adding");
}

// A part made after the bars were added is what it was before
TEST_P(Engraving_AddedBarPartTests, PartMadeAfterwards)
{
    insertBar();
    Score* part = addPart({ 0 });
    for (int i = 0; i <= BARS; ++i) {
        ASSERT_TRUE(bar(part, i)->first(SegmentType::ChordRest)->element(0)) << i;
    }
    expectSound("after making the part");
}

// Two linked staves in the instrument: the part does not show voice 1 of the first one
TEST_P(Engraving_AddedBarPartTests, LinkedStaves)
{
    edit([this](Transaction&) {
        Staff* original = score()->staves().back();
        Staff* staff = Factory::createStaff(original->part());
        staff->setPart(original->part());
        score()->undoInsertStaff(staff, 1, false);
        Excerpt::cloneStaff(original, staff);
    });
    Score* part = addPart({ 0 });
    insertBar(2);
    EXPECT_TRUE(fullBarRest(part, 2, 0));
    EXPECT_TRUE(fullBarRest(part, 2, VOICES));
    EXPECT_TRUE(fullBarRest(score(), 2, voiceOne()));
    EXPECT_TRUE(fullBarRest(score(), 2, voiceOne() + VOICES));
    expectSound("after adding");
}

// A note entered in the voice that the part shows as its voice 1 takes the place of the part's own rest
TEST_P(Engraving_AddedBarPartTests, NoteInTheShownVoice)
{
    for (const Fraction& position : { Fraction(0, 1), Fraction(1, 4), Fraction(3, 4) }) {
        SCOPED_TRACE(position.toString().toStdString());
        SetUp();
        Score* part = addPart({ 0 });
        insertBar(2);
        const std::vector<std::string> before = voice(part, 0);

        enterNote(voiceOne(), bar(score(), 2)->tick());
        EXPECT_EQ(voice(part, 0), before) << "voice 1 of the main score is not shown";
        expectSound("after a note in voice 1");

        enterNote(voiceOne() + 1, bar(score(), 2)->tick() + position);
        EXPECT_EQ(voice(part, 0).at(2), voice(score(), voiceOne() + 1).at(2));
        EXPECT_NE(voice(part, 0).at(2).find("note"), std::string::npos);
        expectSound("after a note in voice 2");
    }
}

// Other edits that make new bars, and write what the old ones held into them
TEST_P(Engraving_AddedBarPartTests, SplitBar)
{
    for (Notes notes : ALL_NOTES) {
        SCOPED_TRACE(int(notes));
        forEachPartState([this, notes]() {
            enterNotes(1, Notes::VoiceOne);
            enterNotes(1, notes);
        }, [this, notes]() {
            editAndExpectSound([this](Transaction& tx) {
                SplitJoinMeasure::splitMeasure(tx, score(), bar(score(), 1)->tick() + Fraction(1, 2));
            }, canSave(notes));
            EXPECT_EQ(voice(score(), voiceOne()).size(), size_t(BARS + 1));
        });
    }
}

TEST_P(Engraving_AddedBarPartTests, JoinBars)
{
    for (Notes notes : ALL_NOTES) {
        SCOPED_TRACE(int(notes));
        forEachPartState([this, notes]() {
            enterNotes(2, notes);
        }, [this, notes]() {
            editAndExpectSound([this](Transaction& tx) {
                SplitJoinMeasure::joinMeasures(tx, score(), bar(score(), 1)->tick(), bar(score(), 2)->tick());
            }, canSave(notes));
            EXPECT_EQ(voice(score(), voiceOne()).size(), size_t(BARS - 1));
        });
    }
}

TEST_P(Engraving_AddedBarPartTests, ChangedTimeSignature)
{
    for (const Fraction& timeSig : { Fraction(3, 4), Fraction(2, 4), Fraction(5, 4) }) {
        SCOPED_TRACE(timeSig.toString().toStdString());
        forEachPartState([]() {}, [this, &timeSig]() {
            editAndExpectSound([this, &timeSig](Transaction& tx) { changeTimeSig(tx, timeSig); });
            EXPECT_EQ(bar(score(), 0)->ticks(), timeSig);
        });
    }
}

TEST_P(Engraving_AddedBarPartTests, ChangedTimeSignatureOfBarsWithNotes)
{
    for (Notes notes : ALL_NOTES) {
        SCOPED_TRACE(int(notes));
        forEachPartState([this, notes]() {
            enterNotes(3, notes);
        }, [this, notes]() {
            editAndExpectSound([this](Transaction& tx) { changeTimeSig(tx, Fraction(3, 4)); }, canSave(notes));
        });
    }
}

TEST_P(Engraving_AddedBarPartTests, ChangedTimeSignatureAndPickupBar)
{
    for (int from : { 0, 1 }) {
        SCOPED_TRACE(from);
        forEachPartState([this]() {
            edit([this](Transaction&) { score()->firstMeasure()->adjustToLen(Fraction(1, 4)); });
            ASSERT_EQ(score()->firstMeasure()->ticks(), Fraction(1, 4));
        }, [this, from]() {
            editAndExpectSound([this, from](Transaction& tx) { changeTimeSig(tx, Fraction(3, 4), from); });
            EXPECT_EQ(bar(score(), 1)->ticks(), Fraction(3, 4));
        });
    }
}

// 4/4, then 3/4: the first one is changed, and then the second one is deleted, which writes its bars anew
TEST_P(Engraving_AddedBarPartTests, SeveralTimeSignatures)
{
    forEachPartState([this]() {
        edit([this](Transaction& tx) { changeTimeSig(tx, Fraction(3, 4), 2); });
    }, [this]() {
        editAndExpectSound([this](Transaction& tx) { changeTimeSig(tx, Fraction(2, 4)); });
        ASSERT_EQ(bar(score(), 3)->ticks(), Fraction(2, 4));
        ASSERT_EQ(bar(score(), 4)->ticks(), Fraction(3, 4));

        editAndExpectSound([this](Transaction& tx) {
            Segment* segment = bar(score(), 4)->findSegmentR(SegmentType::TimeSig, Fraction(0, 1));
            ASSERT_TRUE(segment);
            EditTimeSig::removeTimeSig(tx, score(), toTimeSig(segment->element(0)));
        });
        EXPECT_EQ(bar(score(), 4)->ticks(), Fraction(2, 4));
    });
}

// A time signature for one staff only does not write new bars: it changes the length of the rests. The part's own rests are
// linked to nothing and keep their length, if the part is closed or has multimeasure rests.
// Disabled: not fixed yet, see "Left" in FD-328.
TEST_P(Engraving_AddedBarPartTests, DISABLED_TimeSignatureOfOneStaff)
{
    forEachPartState([]() {}, [this]() {
        editAndExpectSound([this](Transaction& tx) {
            TimeSig* ts = Factory::createTimeSig(score()->dummy());
            ts->setSig(Fraction(3, 4), TimeSigType::NORMAL);
            EditTimeSig::addTimeSig(tx, score(), score()->firstMeasure(), voiceOne() / VOICES, ts, true);
        });
    });
}
