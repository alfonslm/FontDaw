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

// Batch 2 S2, rule 1: an audio part that no track shows gets an empty Musical track named after
// it, in the same transaction as the part (AudioPartRule, src/arrangement/internal/audiopartrule.*,
// registered on the score's transactions by ArrangementUndo). Undo and redo restore what it
// recorded and never run it again. Plan: docs/fontdaw/batches/batch-02/s2-audio-part.md, step 1.

#include <gtest/gtest.h>

#include <QTemporaryDir>

#include "engraving/dom/excerpt.h"
#include "engraving/dom/fontdawaudiostaff.h"
#include "engraving/dom/fontdawaudiotemplate.h"
#include "engraving/dom/instrtemplate.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/part.h"
#include "engraving/editing/editpart.h"
#include "engraving/editing/transaction/transaction.h"
#include "engraving/editing/transaction/undostack.h"
#include "engraving/tests/utils/scorerw.h"

#include "global/types/translatablestring.h"

#include "internal/arrangement.h"
#include "internal/arrangementundo.h"
#include "internal/audioassetstore.h"
#include "internal/audiopart.h"

#include "mocks/arrangementconfigurationmock.h"
#include "testutils.h"

using ::testing::NiceMock;
using ::testing::Return;

using namespace mu::arrangement;
using namespace mu::arrangement::tests;
using namespace mu::engraving;
using namespace muse;

static const std::string TEST_MODULE("arrangement_audiopartrule_utests");
static const modularity::IoCID TEST_CONTEXT_ID = 7; // 6 is barshifttests.cpp's

class Arrangement_AudioPartRuleTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_TRUE(m_dir.isValid());
        m_configuration = std::make_shared<NiceMock<ArrangementConfigurationMock> >();
        ON_CALL(*m_configuration, defaultAssetStorage()).WillByDefault(Return(AssetStorage::Embedded));
        ON_CALL(*m_configuration, audioSessionsPath()).WillByDefault(Return(io::path_t(m_dir.filePath("sessions"))));
        modularity::globalIoc()->registerExport<IArrangementConfiguration>(TEST_MODULE, m_configuration);

        m_iocCtx = std::make_shared<modularity::Context>(TEST_CONTEXT_ID);
        m_store = std::make_shared<AudioAssetStore>(m_iocCtx);
        modularity::ioc(m_iocCtx)->registerExport<IAudioAssetStore>(TEST_MODULE, m_store);
        m_arrangement = std::make_shared<Arrangement>(m_iocCtx);
        m_arrangement->setTimeMap(TimeMap::constantTempo(120.0));
        modularity::ioc(m_iocCtx)->registerExport<IArrangement>(TEST_MODULE, m_arrangement);
        m_undo = std::make_shared<ArrangementUndo>(m_iocCtx);

        m_score = ScoreRW::readScore(u"data/systems_breaks.mscx"); // one violin part
        ASSERT_TRUE(m_score);
        m_undo->setScoreForTests(m_score);
    }

    void TearDown() override
    {
        m_undo->setScoreForTests(nullptr);
        delete m_score;
        m_undo = nullptr;
        m_arrangement = nullptr;
        m_store = nullptr;
        modularity::globalIoc()->unregister<IArrangementConfiguration>(TEST_MODULE);
        modularity::removeIoC(m_iocCtx);
    }

    void undo() { m_score->transactionManager()->undoRedo(true, nullptr); }
    void redo() { m_score->transactionManager()->undoRedo(false, nullptr); }

    //! An audio part added in a transaction of its own, as the Layout tab's Add menu will
    Part* addAudioPartCmd(const String& name)
    {
        m_score->startCmd(TranslatableString::untranslatable("add audio part"));
        Part* part = addAudioPart(m_score, name);
        m_score->endCmd();
        return part;
    }

    const Track* trackOf(const ID& partId) const
    {
        for (const Track& t : m_arrangement->tracks()) {
            if (t.partId == partId) {
                return &t;
            }
        }
        return nullptr;
    }

    //! A clip of one second at the start of bar 3 on track
    ClipId addClip(ArrTrackId track)
    {
        const io::path_t file(m_dir.filePath("one.wav"));
        if (!writeFile(file, makeSineWav(1.0, 8000, 1))) {
            return INVALID_CLIP;
        }
        RetVal<AudioAsset> a = m_store->importFileSync(file, AssetStorage::Embedded);
        if (!a.ret) {
            return INVALID_CLIP;
        }
        AudioClip c;
        c.asset = a.val.id;
        c.startTick = Fraction(2, 1);
        c.length = 1.0;
        RetVal<ClipId> id = m_arrangement->addClip(track, c);
        return id.ret ? id.val : INVALID_CLIP;
    }

    QTemporaryDir m_dir;
    std::shared_ptr<NiceMock<ArrangementConfigurationMock> > m_configuration;
    modularity::ContextPtr m_iocCtx;
    std::shared_ptr<AudioAssetStore> m_store;
    std::shared_ptr<Arrangement> m_arrangement;
    std::shared_ptr<ArrangementUndo> m_undo;
    MasterScore* m_score = nullptr;
};

TEST_F(Arrangement_AudioPartRuleTests, NewAudioPartGetsAnEmptyTrack)
{
    Part* part = addAudioPartCmd(u"Strings");
    ASSERT_TRUE(part);
    const ID partId = part->id();

    ASSERT_EQ(m_arrangement->tracks().size(), 1u);
    const Track& track = m_arrangement->tracks().front();
    EXPECT_EQ(track.partId, partId);
    EXPECT_EQ(track.name, part->partName());
    EXPECT_EQ(track.timeBase, TimeBase::Musical);
    EXPECT_TRUE(track.clips.empty());
}

TEST_F(Arrangement_AudioPartRuleTests, UndoAndRedoRestoreWithoutRunningTheRuleAgain)
{
    Part* part = addAudioPartCmd(u"Strings");
    ASSERT_TRUE(part);
    const ID partId = part->id();
    ASSERT_EQ(m_arrangement->tracks().size(), 1u);
    const ArrTrackId trackId = m_arrangement->tracks().front().id;

    // One undo step for the part and its track
    undo();
    EXPECT_EQ(m_score->parts().size(), 1u);
    EXPECT_TRUE(m_arrangement->tracks().empty());

    redo();
    ASSERT_EQ(m_score->parts().size(), 2u);
    ASSERT_EQ(m_arrangement->tracks().size(), 1u); // the recorded track, not a second one
    EXPECT_EQ(m_arrangement->tracks().front().id, trackId);
    EXPECT_EQ(m_arrangement->tracks().front().partId, partId);
}

TEST_F(Arrangement_AudioPartRuleTests, OtherPartsGetNoTrack)
{
    m_score->startCmd(TranslatableString::untranslatable("add a violin"));
    Part* part = new Part(m_score);
    m_score->undoInsertPart(part, m_score->parts().size());
    m_score->endCmd();
    EXPECT_FALSE(isAudioPart(part));
    EXPECT_TRUE(m_arrangement->tracks().empty());
}

TEST_F(Arrangement_AudioPartRuleTests, ScoreEditsWithoutPartsDoNothing)
{
    addAudioPartCmd(u"Strings");
    ASSERT_EQ(m_arrangement->tracks().size(), 1u);
    const size_t steps = m_score->undoStack()->currentIndex();

    m_score->startCmd(TranslatableString::untranslatable("insert a bar"));
    m_score->insertMeasure(m_score->firstMeasure());
    m_score->endCmd();
    EXPECT_EQ(m_score->undoStack()->currentIndex(), steps + 1);
    EXPECT_EQ(m_arrangement->tracks().size(), 1u);
}

// Import (S1) adds the part and links its own track in one transaction: no second track
TEST_F(Arrangement_AudioPartRuleTests, ATrackLinkedInTheSameEditKeepsThePart)
{
    RetVal<ArrTrackId> t = m_arrangement->addAudioTrack(u"Imported", -1, TimeBase::Musical);
    ASSERT_TRUE(t.ret);

    m_score->startCmd(TranslatableString::untranslatable("import"));
    Part* part = addAudioPart(m_score, u"Imported");
    ASSERT_TRUE(part);
    ASSERT_TRUE(m_arrangement->setTrackPart(t.val, part->id()));
    m_score->endCmd();

    ASSERT_EQ(m_arrangement->tracks().size(), 1u);
    EXPECT_EQ(m_arrangement->tracks().front().id, t.val);
    EXPECT_EQ(m_arrangement->tracks().front().partId, part->id());
}

// Score::newPartId hands out a freed id again. A track still naming that id when the edit began
// holds a broken link (its part was deleted): the new part gets a new, empty track, and the old
// track (with its clips) loses the link instead of showing the new part.
TEST_F(Arrangement_AudioPartRuleTests, AReusedPartIdGetsANewEmptyTrack)
{
    // The id Score::newPartId will hand out: the highest one plus one
    ID nextId = 0;
    for (const Part* p : m_score->parts()) {
        nextId = std::max(nextId, p->id());
    }
    nextId = nextId + ID(1);
    RetVal<ArrTrackId> old = m_arrangement->addAudioTrack(u"Old", -1, TimeBase::Musical);
    ASSERT_TRUE(old.ret);
    ASSERT_TRUE(m_arrangement->setTrackPart(old.val, nextId)); // as a file whose part was deleted
    const io::path_t file(m_dir.filePath("one.wav"));
    ASSERT_TRUE(writeFile(file, makeSineWav(1.0, 8000, 1)));
    RetVal<AudioAsset> a = m_store->importFileSync(file, AssetStorage::Embedded);
    ASSERT_TRUE(a.ret) << a.ret.text();
    AudioClip c;
    c.asset = a.val.id;
    c.startTick = Fraction(0, 1);
    c.length = 1.0;
    ASSERT_TRUE(m_arrangement->addClip(old.val, c).ret);

    Part* part = addAudioPartCmd(u"New");
    ASSERT_TRUE(part);
    ASSERT_EQ(part->id(), nextId);

    ASSERT_EQ(m_arrangement->tracks().size(), 2u);
    EXPECT_FALSE(m_arrangement->track(old.val)->partId.isValid());
    EXPECT_EQ(m_arrangement->track(old.val)->clips.size(), 1u);
    const Track* shown = trackOf(nextId);
    ASSERT_TRUE(shown);
    EXPECT_NE(shown->id, old.val);
    EXPECT_TRUE(shown->clips.empty());
    EXPECT_EQ(shown->name, u"New");

    // One undo removes the part and the new track. The old track stays unlinked: partId is a
    // live field that 03a's snapshot does not restore, and the part it named is gone
    undo();
    EXPECT_FALSE(m_score->partById(nextId));
    ASSERT_EQ(m_arrangement->tracks().size(), 1u);
    EXPECT_FALSE(m_arrangement->track(old.val)->partId.isValid());
    EXPECT_EQ(m_arrangement->track(old.val)->clips.size(), 1u);
}

// On open (ArrangementController::addMissingTracks): which parts get a track
TEST_F(Arrangement_AudioPartRuleTests, AudioPartsWithoutTrack)
{
    m_undo->setScoreForTests(nullptr); // parts added here without the rule
    m_score->startCmd(TranslatableString::untranslatable("parts"));
    Part* a = addAudioPart(m_score, u"A");
    Part* b = addAudioPart(m_score, u"B");
    m_score->endCmd();
    ASSERT_TRUE(a && b);

    std::vector<const Part*> missing = audioPartsWithoutTrack(m_score, m_arrangement->tracks());
    ASSERT_EQ(missing.size(), 2u);
    EXPECT_EQ(missing[0], a);
    EXPECT_EQ(missing[1], b);

    // Two tracks naming b: the first shows it, a stays without one
    RetVal<ArrTrackId> t1 = m_arrangement->addAudioTrack(u"B1", -1, TimeBase::Musical);
    RetVal<ArrTrackId> t2 = m_arrangement->addAudioTrack(u"B2", -1, TimeBase::Musical);
    ASSERT_TRUE(m_arrangement->setTrackPart(t1.val, b->id()));
    ASSERT_TRUE(m_arrangement->setTrackPart(t2.val, b->id()));
    missing = audioPartsWithoutTrack(m_score, m_arrangement->tracks());
    ASSERT_EQ(missing.size(), 1u);
    EXPECT_EQ(missing[0], a);
}

// Fable check of #301, finding 2: the last audio part removed and a new one added in one edit
// (as one setParts can). The new part takes the freed id; it is told apart by its object and gets
// a new, empty track; the old track loses the link.
TEST_F(Arrangement_AudioPartRuleTests, RemoveAndAddInOneEditGivesTheNewPartItsOwnTrack)
{
    Part* first = addAudioPartCmd(u"First");
    ASSERT_TRUE(first);
    const ID id = first->id();
    ASSERT_EQ(m_arrangement->tracks().size(), 1u);
    const ArrTrackId firstTrack = m_arrangement->tracks().front().id;

    m_score->startCmd(TranslatableString::untranslatable("replace"));
    EditPart::removeParts(m_score->transactionManager()->currentOrDummyTransaction(), m_score, { first });
    Part* second = addAudioPart(m_score, u"Second");
    m_score->endCmd();
    ASSERT_TRUE(second);
    ASSERT_EQ(second->id(), id); // the case to guard against

    const Track* shown = trackOf(id);
    ASSERT_TRUE(shown);
    EXPECT_NE(shown->id, firstTrack);
    EXPECT_EQ(shown->name, u"Second");
    EXPECT_TRUE(shown->clips.empty());
    EXPECT_FALSE(m_arrangement->track(firstTrack)); // step 6: removed with its part
    EXPECT_EQ(m_arrangement->tracks().size(), 1u);
}

// Fable check of #301, finding 2, through the real path: one EditPart::setParts removes the last
// audio part and adds one from the "Audio track" template. The new part gets its own empty track,
// named with Part::partName(); the old track goes with its part (step 6).
TEST_F(Arrangement_AudioPartRuleTests, SetPartsRemovingAndAddingAnAudioPartGivesTheNewPartItsOwnTrack)
{
    registerAudioTrackTemplate();
    const InstrumentTemplate* templ = searchTemplate(FONTDAW_AUDIO_INSTRUMENT_ID);
    ASSERT_TRUE(templ);

    Part* first = addAudioPartCmd(u"First");
    ASSERT_TRUE(first);
    ASSERT_EQ(m_arrangement->tracks().size(), 1u);
    const ArrTrackId firstTrack = m_arrangement->tracks().front().id;

    std::vector<EditPart::PartEntry> entries;
    for (Part* part : m_score->parts()) {
        if (part != first) {
            entries.push_back({ part, nullptr, false });
        }
    }
    entries.push_back({ nullptr, templ, false });

    m_score->startCmd(TranslatableString::untranslatable("set parts"));
    EditPart::SetPartsResult result = EditPart::setParts(m_score->transactionManager()->currentOrDummyTransaction(), m_score, entries, m_score->scoreOrder());
    m_score->endCmd();
    ASSERT_EQ(result.addedParts.size(), 1u);
    ASSERT_EQ(result.removedParts.size(), 1u);
    Part* added = result.addedParts.front();
    ASSERT_TRUE(isAudioPart(added));

    const Track* shown = trackOf(added->id());
    ASSERT_TRUE(shown);
    EXPECT_NE(shown->id, firstTrack);
    EXPECT_EQ(shown->name, added->partName());
    EXPECT_TRUE(shown->clips.empty());
    EXPECT_FALSE(m_arrangement->track(firstTrack));
    EXPECT_EQ(m_arrangement->tracks().size(), 1u);
}

// Fable check of #301, finding 5: a part renamed in the score renames its track in the same undo
// step, with MuseScore's number (Part::partName)
TEST_F(Arrangement_AudioPartRuleTests, RenamingThePartRenamesTheTrack)
{
    Part* part = addAudioPartCmd(u"Strings");
    ASSERT_TRUE(part);
    const ArrTrackId track = m_arrangement->tracks().front().id;

    m_score->startCmd(TranslatableString::untranslatable("rename"));
    EditPart::setInstrumentName(m_score->transactionManager()->currentOrDummyTransaction(), m_score, part, Fraction(0, 1), u"Pads");
    m_score->endCmd();
    EXPECT_EQ(m_arrangement->track(track)->name, part->partName());
    EXPECT_EQ(m_arrangement->track(track)->name, u"Pads");

    undo(); // one step: the part's name and the track's
    EXPECT_EQ(m_arrangement->track(track)->name, u"Strings");
}

// Step 6: removing an audio part from the master score removes its track in the same undo step;
// undo brings back both, the track with its id and its clips
TEST_F(Arrangement_AudioPartRuleTests, RemovingThePartRemovesItsTrackAndUndoBringsBothBack)
{
    Part* part = addAudioPartCmd(u"Strings");
    ASSERT_TRUE(part);
    const ID partId = part->id();
    const ArrTrackId track = m_arrangement->tracks().front().id;
    const ClipId clip = addClip(track);
    ASSERT_NE(clip, INVALID_CLIP);
    const size_t steps = m_score->undoStack()->currentIndex();

    m_score->startCmd(TranslatableString::untranslatable("remove"));
    EditPart::removeParts(m_score->transactionManager()->currentOrDummyTransaction(), m_score, { part });
    m_score->endCmd();
    EXPECT_FALSE(m_score->partById(partId));
    EXPECT_TRUE(m_arrangement->tracks().empty());
    EXPECT_EQ(m_score->undoStack()->currentIndex(), steps + 1); // one step

    undo();
    ASSERT_TRUE(m_score->partById(partId));
    ASSERT_TRUE(m_arrangement->track(track));
    EXPECT_EQ(m_arrangement->track(track)->partId, partId);
    ASSERT_EQ(m_arrangement->track(track)->clips.size(), 1u);
    EXPECT_EQ(m_arrangement->track(track)->clips.front().id, clip);
    EXPECT_EQ(m_arrangement->track(track)->clips.front().startTick, Fraction(2, 1));

    redo();
    EXPECT_FALSE(m_score->partById(partId));
    EXPECT_TRUE(m_arrangement->tracks().empty());
}

// Step 6: a part removed from a part score (excerpt) leaves the track: the master score keeps it
TEST_F(Arrangement_AudioPartRuleTests, RemovingThePartFromAPartScoreKeepsTheTrack)
{
    Part* part = addAudioPartCmd(u"Strings");
    ASSERT_TRUE(part);
    ASSERT_EQ(m_arrangement->tracks().size(), 1u);

    std::vector<Part*> both = m_score->parts();
    Excerpt* excerpt = new Excerpt(m_score);
    excerpt->parts() = both;
    excerpt->setName(u"All parts");
    m_score->startCmd(TranslatableString::untranslatable("excerpt"));
    m_score->initAndAddExcerpt(excerpt, false);
    m_score->endCmd();
    Score* partScore = excerpt->excerptScore();
    ASSERT_TRUE(partScore);
    Part* excerptPart = nullptr;
    for (Part* p : partScore->parts()) {
        if (isAudioPart(p)) {
            excerptPart = p;
        }
    }
    ASSERT_TRUE(excerptPart);

    m_score->startCmd(TranslatableString::untranslatable("remove from part score"));
    EditPart::removeParts(partScore->transactionManager()->currentOrDummyTransaction(), partScore, { excerptPart });
    m_score->endCmd();
    EXPECT_TRUE(m_score->partById(part->id()));
    ASSERT_EQ(m_arrangement->tracks().size(), 1u);
    EXPECT_EQ(m_arrangement->tracks().front().partId, part->id());
}

// Fable check of #301, finding 10: BarShift snapshots a clip, then the same edit removes the clip's
// track with its part (the rule runs first). The shift skips it; nothing fails.
TEST_F(Arrangement_AudioPartRuleTests, BarShiftSkipsAClipWhoseTrackWentWithItsPart)
{
    Part* part = addAudioPartCmd(u"Strings");
    ASSERT_TRUE(part);
    const ArrTrackId track = m_arrangement->tracks().front().id;
    ASSERT_NE(addClip(track), INVALID_CLIP);

    // A second track with a clip, without a part: it still moves with its bar
    RetVal<ArrTrackId> other = m_arrangement->addAudioTrack(u"Other", -1, TimeBase::Musical);
    ASSERT_TRUE(other.ret);
    ASSERT_NE(addClip(other.val), INVALID_CLIP);

    m_score->startCmd(TranslatableString::untranslatable("remove and insert"));
    EditPart::removeParts(m_score->transactionManager()->currentOrDummyTransaction(), m_score, { part });
    m_score->insertMeasure(m_score->firstMeasure());
    m_score->endCmd();

    EXPECT_FALSE(m_arrangement->track(track));
    ASSERT_TRUE(m_arrangement->track(other.val));
    EXPECT_EQ(m_arrangement->track(other.val)->clips.front().startTick, Fraction(3, 1));

    undo();
    ASSERT_TRUE(m_arrangement->track(track));
    EXPECT_EQ(m_arrangement->track(track)->clips.front().startTick, Fraction(2, 1));
    EXPECT_EQ(m_arrangement->track(other.val)->clips.front().startTick, Fraction(2, 1));
}
