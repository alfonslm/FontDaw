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

// FontDaw (FD-308 dividers-unlaid-part): the user's system dividers are saved whether or not they are attached to a
// laid out system.

#include <gtest/gtest.h>

#include <memory>

#include "global/io/buffer.h"

#include "engraving/compat/scoreaccess.h"
#include "engraving/dom/excerpt.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/mscore.h"
#include "engraving/dom/system.h"
#include "engraving/dom/systemdivider.h"
#include "engraving/editing/transaction/transaction.h"
#include "engraving/infrastructure/localfileinfoprovider.h"
#include "engraving/infrastructure/mscreader.h"
#include "engraving/infrastructure/mscwriter.h"
#include "engraving/rw/mscloader.h"
#include "engraving/rw/mscsaver.h"
#include "engraving/rw/rwregister.h"

#include "utils/scorerw.h"

using namespace mu::engraving;
using namespace muse;
using namespace muse::io;

static const String DIVIDERS_SCORE(u"system_dividers_data/systemDividers-1.mscx");
static const PointF USER_OFFSET(100.0, 50.0);

class Engraving_SystemDividersSaveTests : public ::testing::Test
{
public:
    // Save as the app does: in test mode the main score's file also holds the parts and the style
    void SetUp() override
    {
        m_testMode = MScore::testMode;
        MScore::testMode = false;
    }

    void TearDown() override
    {
        MScore::testMode = m_testMode;
    }

    ByteArray saveMscz(MasterScore* score)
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

    // Lays out the main score only, as opening a project does with its closed parts
    std::unique_ptr<MasterScore> loadMscz(ByteArray data)
    {
        Buffer buffer(&data);

        MscReader::Params params;
        params.device = &buffer;

        MscReader reader(params);
        EXPECT_TRUE(reader.open());

        std::unique_ptr<MasterScore> score(compat::ScoreAccess::createMasterScore(nullptr));
        score->setFileInfoProvider(std::make_shared<LocalFileInfoProvider>(path_t()));
        EXPECT_TRUE(MscLoader().loadMscz(score.get(), reader, nullptr, /*ignoreVersionError*/ true));
        score->doLayout();

        return score;
    }

    // The <Score> file alone, without the style (which is a file of its own)
    std::string scoreXml(Score* score)
    {
        Buffer buffer;
        EXPECT_TRUE(buffer.open(IODevice::WriteOnly));
        EXPECT_TRUE(rw::RWRegister::writer()->writeScore(score, &buffer));
        buffer.close();
        return std::string(buffer.data().constChar(), buffer.data().size());
    }

    void showDividers(Score* score, bool show)
    {
        score->startCmd(TranslatableString::untranslatable("System dividers save tests"));
        score->undoChangeStyleValues({ { Sid::dividerLeft, show }, { Sid::dividerRight, show } });
        score->endCmd();
        score->doLayout();
    }

    // Hides the left divider and moves the right one, below the second system
    void editDividers(Score* score)
    {
        ASSERT_GT(score->systems().size(), 2);
        System* system = score->systems().at(1);
        ASSERT_TRUE(system->systemDividerLeft() && system->systemDividerRight());

        score->startCmd(TranslatableString::untranslatable("System dividers save tests"));
        system->systemDividerLeft()->undoChangeProperty(Pid::VISIBLE, false);
        system->systemDividerRight()->undoChangeProperty(Pid::OFFSET, USER_OFFSET);
        score->endCmd();
    }

    void expectEditedDividers(const Score* score)
    {
        const SystemDivider* left = score->systemDivider(1, SystemDividerType::LEFT);
        ASSERT_TRUE(left);
        EXPECT_FALSE(left->generated());
        EXPECT_FALSE(left->visible());

        const SystemDivider* right = score->systemDivider(1, SystemDividerType::RIGHT);
        ASSERT_TRUE(right);
        EXPECT_FALSE(right->generated());
        EXPECT_NEAR(right->offset().x(), USER_OFFSET.x(), 0.01);
        EXPECT_NEAR(right->offset().y(), USER_OFFSET.y(), 0.01);
    }

    void setLayoutMode(Score* score, LayoutMode mode)
    {
        score->setLayoutMode(mode);
        score->doLayout();
    }

private:
    bool m_testMode = true;
};

TEST_F(Engraving_SystemDividersSaveTests, PartNeverOpenedKeepsItsDividers)
{
    // [GIVEN] A saved score with a closed part, which has dividers changed by the user
    std::unique_ptr<MasterScore> score(ScoreRW::readScore(DIVIDERS_SCORE));
    ASSERT_TRUE(score);
    Excerpt* excerpt = Excerpt::createExcerptsFromParts({ score->parts().front() }, score.get()).front();
    score->startCmd(TranslatableString::untranslatable("System dividers save tests"));
    score->initAndAddExcerpt(excerpt, false);
    score->endCmd();
    Score* part = excerpt->excerptScore();
    score->startCmd(TranslatableString::untranslatable("System dividers save tests"));
    part->undoChangeStyleVal(Sid::createMultiMeasureRests, false); // enough bars for a third system
    score->endCmd();
    showDividers(part, true);
    ASSERT_NO_FATAL_FAILURE(editDividers(part));
    part->setIsOpen(false);
    const ByteArray firstSave = saveMscz(score.get());

    // [GIVEN] The score is opened, but not the part, which is therefore not laid out: also not by an edit
    std::unique_ptr<MasterScore> reopened = loadMscz(firstSave);
    ASSERT_EQ(reopened->excerpts().size(), 1);
    showDividers(reopened.get(), true);
    Score* closedPart = reopened->excerpts().front()->excerptScore();
    ASSERT_FALSE(closedPart->isOpen());
    ASSERT_TRUE(closedPart->systems().empty());
    ASSERT_NO_FATAL_FAILURE(expectEditedDividers(closedPart));

    // [WHEN] It is saved and opened again
    std::unique_ptr<MasterScore> result = loadMscz(saveMscz(reopened.get()));

    // [THEN] The dividers are still there
    ASSERT_EQ(result->excerpts().size(), 1);
    ASSERT_NO_FATAL_FAILURE(expectEditedDividers(result->excerpts().front()->excerptScore()));
}

TEST_F(Engraving_SystemDividersSaveTests, ContinuousViewKeepsDividers)
{
    // [GIVEN] A score with dividers changed by the user, in page view
    std::unique_ptr<MasterScore> score(ScoreRW::readScore(DIVIDERS_SCORE));
    ASSERT_TRUE(score);
    showDividers(score.get(), true);
    ASSERT_NO_FATAL_FAILURE(editDividers(score.get()));

    // [WHEN] It is saved in continuous view, where the systems of page view do not exist
    setLayoutMode(score.get(), LayoutMode::LINE);
    ASSERT_EQ(score->systems().size(), 1);
    std::unique_ptr<MasterScore> reopened = loadMscz(saveMscz(score.get()));

    // [THEN] The dividers are still there
    ASSERT_NO_FATAL_FAILURE(expectEditedDividers(reopened.get()));

    // [THEN] Also after another save in continuous view, by a session that never showed page view
    ASSERT_EQ(reopened->systems().size(), 1);
    std::unique_ptr<MasterScore> result = loadMscz(saveMscz(reopened.get()));
    ASSERT_NO_FATAL_FAILURE(expectEditedDividers(result.get()));

    // [THEN] Page view shows them below the same system
    setLayoutMode(result.get(), LayoutMode::PAGE);
    ASSERT_GT(result->systems().size(), 2);
    EXPECT_EQ(result->systems().at(1)->systemDividerLeft(), result->systemDivider(1, SystemDividerType::LEFT));
    EXPECT_EQ(result->systems().at(1)->systemDividerRight(), result->systemDivider(1, SystemDividerType::RIGHT));
}

TEST_F(Engraving_SystemDividersSaveTests, DividersTurnedOffInTheStyleAreKept)
{
    // [GIVEN] A score with dividers changed by the user
    std::unique_ptr<MasterScore> score(ScoreRW::readScore(DIVIDERS_SCORE));
    ASSERT_TRUE(score);
    showDividers(score.get(), true);
    ASSERT_NO_FATAL_FAILURE(editDividers(score.get()));

    // [WHEN] Dividers are turned off in the style, so that no system has one, and the score is saved
    showDividers(score.get(), false);
    ASSERT_FALSE(score->systems().at(1)->systemDividerLeft());
    std::unique_ptr<MasterScore> reopened = loadMscz(saveMscz(score.get()));

    // [THEN] The changed dividers are still there
    ASSERT_NO_FATAL_FAILURE(expectEditedDividers(reopened.get()));
}

TEST_F(Engraving_SystemDividersSaveTests, ResetDividersAreNotSaved)
{
    // [GIVEN] A score with dividers changed by the user
    std::unique_ptr<MasterScore> score(ScoreRW::readScore(DIVIDERS_SCORE));
    ASSERT_TRUE(score);
    showDividers(score.get(), true);
    ASSERT_NO_FATAL_FAILURE(editDividers(score.get()));
    ASSERT_NE(scoreXml(score.get()).find("<SystemDividers>"), std::string::npos);

    // [WHEN] The user resets them
    score->systemDivider(1, SystemDividerType::LEFT)->reset();
    score->systemDivider(1, SystemDividerType::RIGHT)->reset();

    // [THEN] They are not saved, in page view or continuous view
    EXPECT_EQ(scoreXml(score.get()).find("SystemDivider"), std::string::npos);
    setLayoutMode(score.get(), LayoutMode::LINE);
    EXPECT_EQ(scoreXml(score.get()).find("SystemDivider"), std::string::npos);
}

TEST_F(Engraving_SystemDividersSaveTests, FilesWithoutUserDividersAreUnchanged)
{
    size_t scoresWithGeneratedDividers = 0;

    for (const char* file : {
        "system_dividers_data/systemDividers-1.mscx",
        "readwriteundoreset_data/barlines.mscx",
        "readwriteundoreset_data/mmrestBarlineTextLinks.mscx",
        "readwriteundoreset_data/slurs.mscx",
        "parts_data/part-all.mscx",
    }) {
        SCOPED_TRACE(file);

        // [GIVEN] A score that has no dividers. The first save gives every item its ID
        std::unique_ptr<MasterScore> score(ScoreRW::readScore(String::fromUtf8(file)));
        ASSERT_TRUE(score);
        showDividers(score.get(), false);
        scoreXml(score.get());
        const std::string pageView = scoreXml(score.get());
        EXPECT_EQ(pageView.find("SystemDivider"), std::string::npos);

        // [WHEN] The style adds generated dividers
        showDividers(score.get(), true);
        scoresWithGeneratedDividers += score->systemDividers().empty() ? 0 : 1;

        // [THEN] The file is the same, byte for byte
        EXPECT_EQ(scoreXml(score.get()), pageView);

        // [THEN] Nor are they written in continuous view
        setLayoutMode(score.get(), LayoutMode::LINE);
        EXPECT_EQ(scoreXml(score.get()).find("SystemDivider"), std::string::npos);
    }

    EXPECT_GE(scoresWithGeneratedDividers, 1);
}
