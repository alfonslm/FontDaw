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
#include "engraving/dom/segment.h"
#include "engraving/dom/staff.h"
#include "engraving/infrastructure/mscreader.h"
#include "engraving/infrastructure/mscwriter.h"
#include "engraving/rw/mscsaver.h"

using namespace mu::engraving;
using namespace muse;
using namespace muse::io;

// FontDaw (FD-213): saving must not change the layout mode or lay the score out again
class Engraving_SaveThumbnailTests : public ::testing::Test
{
public:
    static constexpr int NUM_MEASURES = 40;

    std::unique_ptr<MasterScore> createScore()
    {
        MasterScore* score = compat::ScoreAccess::createMasterScore(nullptr);
        for (int i = 0; i < 2; ++i) {
            Part* part = new Part(score);
            score->appendPart(part);
            score->appendStaff(Factory::createStaff(part));
        }
        score->appendMeasures(NUM_MEASURES);

        score->startCmd(TranslatableString::untranslatable("Save thumbnail tests"));
        auto addNote = [score](int measureNumber, staff_idx_t staffIdx) {
            Segment* segment = score->crMeasure(measureNumber - 1)->first(SegmentType::ChordRest);
            score->setNoteRest(segment, staffIdx * VOICES, NoteVal(60), Fraction(1, 4));
        };
        addNote(1, 0);
        addNote(NUM_MEASURES, 0);
        addNote(1, 1);
        addNote(NUM_MEASURES, 1);
        score->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
        score->endCmd();

        return std::unique_ptr<MasterScore>(score);
    }

    std::vector<const Measure*> mmRests(const Score* score)
    {
        std::vector<const Measure*> result;
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            result.push_back(m->mmRest());
        }
        return result;
    }

    // Saves with a thumbnail, returns whether that worked and whether the file holds a thumbnail
    void saveWithThumbnail(MasterScore* score, bool& saved, bool& hasThumbnail)
    {
        ByteArray data;
        {
            Buffer buffer(&data);

            MscWriter::Params params;
            params.device = &buffer;

            MscWriter writer(params);
            ASSERT_TRUE(writer.open());
            saved = MscSaver(score->iocContext()).writeMscz(score, writer, /*createThumbnail*/ true);
            writer.close();
        }

        Buffer buffer(&data);

        MscReader::Params params;
        params.device = &buffer;

        MscReader reader(params);
        ASSERT_TRUE(reader.open());
        hasThumbnail = !reader.readThumbnailFile().empty();
    }
};

TEST_F(Engraving_SaveThumbnailTests, SavingInContinuousViewLeavesTheLayoutUntouched)
{
    // [GIVEN] A score with MM rests, in continuous view
    std::unique_ptr<MasterScore> score = createScore();
    score->setLayoutMode(LayoutMode::LINE);
    score->doLayout();

    const std::vector<const Measure*> mmRestsBefore = mmRests(score.get());
    const std::vector<System*> systemsBefore = score->systems();
    const std::vector<Page*> pagesBefore = score->pages();

    // [WHEN] The score is saved with a thumbnail
    bool saved = false;
    bool hasThumbnail = false;
    saveWithThumbnail(score.get(), saved, hasThumbnail);

    // [THEN] Nothing was laid out again (a re-layout recreates MM rests and systems)
    EXPECT_TRUE(saved);
    EXPECT_EQ(score->layoutMode(), LayoutMode::LINE);
    EXPECT_EQ(mmRests(score.get()), mmRestsBefore);
    EXPECT_EQ(score->systems(), systemsBefore);
    EXPECT_EQ(score->pages(), pagesBefore);

    // [THEN] The file still has a thumbnail
    EXPECT_TRUE(hasThumbnail);
}

TEST_F(Engraving_SaveThumbnailTests, SavingInPageViewStillWritesAThumbnail)
{
    // [GIVEN] The same score in page view
    std::unique_ptr<MasterScore> score = createScore();
    score->setLayoutMode(LayoutMode::PAGE);
    score->doLayout();

    // [WHEN] The score is saved with a thumbnail
    bool saved = false;
    bool hasThumbnail = false;
    saveWithThumbnail(score.get(), saved, hasThumbnail);

    // [THEN] It is saved, the view is unchanged and the file has a thumbnail
    EXPECT_TRUE(saved);
    EXPECT_EQ(score->layoutMode(), LayoutMode::PAGE);
    EXPECT_TRUE(hasThumbnail);
}

TEST_F(Engraving_SaveThumbnailTests, SavingInContinuousViewWithPartsLeavesTheLayoutUntouched)
{
    // [GIVEN] A score with two parts, one excerpt of the first part and one of both ("a second full score")
    std::unique_ptr<MasterScore> score = createScore();

    auto addExcerpt = [&score](Excerpt* excerpt) {
        score->startCmd(TranslatableString::untranslatable("Save thumbnail tests"));
        score->initAndAddExcerpt(excerpt, false);
        score->endCmd();
    };
    addExcerpt(Excerpt::createExcerptsFromParts({ score->parts().front() }, score.get()).front());

    Excerpt* fullScore = new Excerpt(score.get());
    fullScore->parts() = score->parts();
    fullScore->setName(u"Full score");
    addExcerpt(fullScore);

    ASSERT_EQ(score->excerpts().size(), 2u);

    // [GIVEN] All of them in continuous view
    std::vector<Score*> scores = { score.get() };
    for (Excerpt* excerpt : score->excerpts()) {
        ASSERT_TRUE(excerpt->excerptScore());
        scores.push_back(excerpt->excerptScore());
    }
    for (Score* s : scores) {
        s->setLayoutMode(LayoutMode::LINE);
        s->doLayout();
    }

    std::vector<std::vector<const Measure*> > mmRestsBefore;
    std::vector<std::vector<System*> > systemsBefore;
    std::vector<std::vector<Page*> > pagesBefore;
    for (Score* s : scores) {
        mmRestsBefore.push_back(mmRests(s));
        systemsBefore.push_back(s->systems());
        pagesBefore.push_back(s->pages());
    }

    // [WHEN] The score is saved with a thumbnail
    ByteArray data;
    bool saved = false;
    {
        Buffer buffer(&data);

        MscWriter::Params params;
        params.device = &buffer;

        MscWriter writer(params);
        ASSERT_TRUE(writer.open());
        saved = MscSaver(score->iocContext()).writeMscz(score.get(), writer, /*createThumbnail*/ true);
        writer.close();
    }

    // [THEN] Nothing was laid out again, in any of the scores
    EXPECT_TRUE(saved);
    for (size_t i = 0; i < scores.size(); ++i) {
        EXPECT_EQ(scores[i]->layoutMode(), LayoutMode::LINE) << "score " << i;
        EXPECT_EQ(mmRests(scores[i]), mmRestsBefore[i]) << "score " << i;
        EXPECT_EQ(scores[i]->systems(), systemsBefore[i]) << "score " << i;
        EXPECT_EQ(scores[i]->pages(), pagesBefore[i]) << "score " << i;
    }

    // [THEN] The file has a thumbnail and one non-empty file per excerpt
    Buffer readBuffer(&data);

    MscReader::Params readParams;
    readParams.device = &readBuffer;

    MscReader reader(readParams);
    ASSERT_TRUE(reader.open());
    EXPECT_FALSE(reader.readThumbnailFile().empty());

    const std::vector<String> names = reader.excerptFileNames();
    EXPECT_EQ(names.size(), 2u);
    for (const String& name : names) {
        EXPECT_FALSE(reader.readExcerptFile(name).empty());
    }
}
