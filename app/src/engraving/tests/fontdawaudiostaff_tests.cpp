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

// Batch 2 S2 step 2: an audio part made from the "Audio track" template gets its staff settings
// (EditPart::appendStaves -> applyAudioStaffSettings); the template, family and order group are
// registered once; a score's saved library order gets the family when it is read.

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <functional>

#include "engraving/compat/scoreaccess.h"
#include "engraving/dom/fontdawaudiostaff.h"
#include "engraving/dom/fontdawaudiotemplate.h"
#include "engraving/dom/instrtemplate.h"
#include "engraving/dom/instrument.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/part.h"
#include "engraving/dom/scoreorder.h"
#include "engraving/dom/staff.h"
#include "engraving/dom/stafftype.h"
#include "engraving/editing/editpart.h"
#include "engraving/editing/editstavesharing.h"
#include "engraving/editing/transaction/transaction.h"
#include "engraving/tests/utils/scorerw.h"

using namespace mu::engraving;
using namespace muse;

class Engraving_FontDawAudioStaffTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        // Other suites may have loaded orders already, though not necessarily the library's
        const bool haveOrchestra = std::any_of(instrumentOrders.begin(), instrumentOrders.end(),
                                               [](const ScoreOrder& o) { return o.id == u"orchestra"; });
        if (!haveOrchestra) {
            ASSERT_TRUE(loadInstrumentTemplates(":/engraving/instruments/orders.xml"));
        }

        registerAudioTrackTemplate();
        addAudioFamilyToScoreOrders();
    }

    void TearDown() override
    {
        // The library orders as upstream's suites expect them (they compare saved <Order>s with
        // reference files). The template stays registered: every test environment registers it,
        // as the app does (environment.cpp)
        for (ScoreOrder& order : instrumentOrders) {
            order.groups.erase(std::remove_if(order.groups.begin(), order.groups.end(),
                                              [](const ScoreGroup& g) { return g.family == u"audio"; }),
                               order.groups.end());
        }
    }

    static size_t audioGroupCount(const ScoreOrder& order)
    {
        return std::count_if(order.groups.begin(), order.groups.end(), [](const ScoreGroup& g) { return g.family == u"audio"; });
    }

    //! The library order as it was before the audio family was added to it
    static ScoreOrder pristineOrder(const String& id)
    {
        for (const ScoreOrder& order : instrumentOrders) {
            if (order.id == id) {
                ScoreOrder copy = order.clone();
                copy.groups.erase(std::remove_if(copy.groups.begin(), copy.groups.end(),
                                                 [](const ScoreGroup& g) { return g.family == u"audio"; }),
                                  copy.groups.end());
                return copy;
            }
        }
        return ScoreOrder();
    }

    void edit(MasterScore* score, const std::function<void()>& func)
    {
        score->startCmd(TranslatableString::untranslatable("audio staff tests"));
        func();
        score->endCmd();
    }

    Part* insert(MasterScore* score, const String& templateId)
    {
        const size_t before = score->parts().size();
        edit(score, [&]() {
            EditPart::insertPart(score->transactionManager()->currentOrDummyTransaction(), score, searchTemplate(templateId), before);
        });
        return score->parts().size() == before + 1 ? score->parts().back() : nullptr;
    }
};

TEST_F(Engraving_FontDawAudioStaffTests, TemplateIsRegisteredOnce)
{
    registerAudioTrackTemplate();
    registerAudioTrackTemplate();

    EXPECT_EQ(std::count_if(instrumentGroups.begin(), instrumentGroups.end(),
                            [](const InstrumentGroup* g) { return g->id == u"audio"; }), 1);
    EXPECT_EQ(std::count_if(instrumentFamilies.begin(), instrumentFamilies.end(),
                            [](const InstrumentFamily* f) { return f->id == u"audio"; }), 1);
    ASSERT_FALSE(instrumentGroups.empty());
    EXPECT_EQ(instrumentGroups.front()->id, u"audio");
    ASSERT_EQ(instrumentGroups.front()->instrumentTemplates.size(), 1u);

    size_t found = 0;
    for (const InstrumentGroup* g : instrumentGroups) {
        for (const InstrumentTemplate* t : g->instrumentTemplates) {
            found += (t->id == FONTDAW_AUDIO_INSTRUMENT_ID);
        }
    }
    EXPECT_EQ(found, 1u);

    const InstrumentTemplate* templ = searchTemplate(FONTDAW_AUDIO_INSTRUMENT_ID);
    ASSERT_TRUE(templ);
    EXPECT_EQ(templ->musicXmlId, FONTDAW_AUDIO_INSTRUMENT_ID);
    EXPECT_EQ(templ->trackName, u"Audio track");
    EXPECT_EQ(templ->staffCount, 1u);
    ASSERT_TRUE(templ->family);
    EXPECT_EQ(templ->family->id, u"audio");
}

TEST_F(Engraving_FontDawAudioStaffTests, AudioFamilyIsFirstInEveryOrderOnce)
{
    addAudioFamilyToScoreOrders();
    addAudioFamilyToScoreOrders();

    ASSERT_FALSE(instrumentOrders.empty());
    for (const ScoreOrder& order : instrumentOrders) {
        EXPECT_EQ(audioGroupCount(order), 1u) << order.id.toStdString();
        ASSERT_FALSE(order.groups.empty());
        EXPECT_EQ(order.groups.front().family, u"audio") << order.id.toStdString();
        EXPECT_FALSE(order.groups.front().bracket);
    }
}

TEST_F(Engraving_FontDawAudioStaffTests, InsertPartFromTemplateGivesAudioStaffSettings)
{
    MasterScore* score = compat::ScoreAccess::createMasterScore(nullptr);
    Part* part = insert(score, FONTDAW_AUDIO_INSTRUMENT_ID);
    ASSERT_TRUE(part);
    EXPECT_TRUE(isAudioPart(part));
    ASSERT_EQ(part->nstaves(), 1u);

    const Staff* staff = part->staff(0);
    const StaffType* type = staff->staffType(Fraction(0, 1));
    EXPECT_FALSE(type->genClef());
    EXPECT_FALSE(type->genKeysig());
    EXPECT_FALSE(type->genTimesig());
    EXPECT_TRUE(type->invisible());
    EXPECT_EQ(staff->hideWhenEmpty(), AutoOnOff::OFF);

    score->undoRedo(true, nullptr);
    EXPECT_TRUE(score->parts().empty());
    delete score;
}

TEST_F(Engraving_FontDawAudioStaffTests, InsertPartOfOrdinaryInstrumentIsUnchanged)
{
    MasterScore* score = compat::ScoreAccess::createMasterScore(nullptr);
    Part* part = insert(score, u"violin");
    ASSERT_TRUE(part);
    EXPECT_FALSE(isAudioPart(part));

    const Staff* staff = part->staff(0);
    const StaffType* type = staff->staffType(Fraction(0, 1));
    EXPECT_TRUE(type->genClef());
    EXPECT_TRUE(type->genKeysig());
    EXPECT_TRUE(type->genTimesig());
    EXPECT_FALSE(type->invisible());
    delete score;
}

// Coordinating session, 19 November 2026 (option B): a built-in order saved without the Audio
// family gets it first when the score is read, so audio tracks go first everywhere. "Customised"
// shows only where the parts' positions really differ from it.
TEST_F(Engraving_FontDawAudioStaffTests, ASavedLibraryOrderGetsTheAudioFamilyFirst)
{
    const ScoreOrder saved = pristineOrder(u"orchestra");
    ASSERT_TRUE(saved.isValid());

    MasterScore* score = compat::ScoreAccess::createMasterScore(nullptr);
    score->setScoreOrder(saved);
    insert(score, u"flute");
    insert(score, u"violin");
    addAudioFamilyToScoreOrder(score);
    EXPECT_EQ(audioGroupCount(score->scoreOrder()), 1u);
    EXPECT_EQ(score->scoreOrder().groups.front().family, String(u"audio"));
    EXPECT_FALSE(score->scoreOrder().customized); // no audio part: nothing out of place

    // A second call adds nothing
    addAudioFamilyToScoreOrder(score);
    EXPECT_EQ(audioGroupCount(score->scoreOrder()), 1u);
    delete score;
}

TEST_F(Engraving_FontDawAudioStaffTests, CustomisedOnlyWhereTheAudioPartIsOutOfPlace)
{
    // An S1-era score: the audio part at the end
    MasterScore* atEnd = compat::ScoreAccess::createMasterScore(nullptr);
    atEnd->setScoreOrder(pristineOrder(u"orchestra"));
    insert(atEnd, u"flute");
    insert(atEnd, u"violin");
    insert(atEnd, FONTDAW_AUDIO_INSTRUMENT_ID);
    addAudioFamilyToScoreOrder(atEnd);
    EXPECT_TRUE(atEnd->scoreOrder().customized); // until the user sorts it again (FD-169)
    delete atEnd;

    // The audio part first
    MasterScore* first = compat::ScoreAccess::createMasterScore(nullptr);
    first->setScoreOrder(pristineOrder(u"orchestra"));
    insert(first, FONTDAW_AUDIO_INSTRUMENT_ID);
    insert(first, u"flute");
    insert(first, u"violin");
    addAudioFamilyToScoreOrder(first);
    EXPECT_FALSE(first->scoreOrder().customized);
    delete first;
}

TEST_F(Engraving_FontDawAudioStaffTests, CustomAndUnknownOrdersAreLeftAlone)
{
    MasterScore* score = compat::ScoreAccess::createMasterScore(nullptr);
    ScoreOrder custom = pristineOrder(u"orchestra");
    custom.id = u"custom";
    score->setScoreOrder(custom);
    addAudioFamilyToScoreOrder(score);
    EXPECT_EQ(audioGroupCount(score->scoreOrder()), 0u);

    ScoreOrder unknown = pristineOrder(u"orchestra");
    unknown.id = u"not-in-the-library";
    score->setScoreOrder(unknown);
    addAudioFamilyToScoreOrder(score);
    EXPECT_EQ(audioGroupCount(score->scoreOrder()), 0u);
    delete score;
}

// Reading a file applies it (MscLoader): copypaste_parts.mscx is saved with "orchestra" and no
// Audio family
TEST_F(Engraving_FontDawAudioStaffTests, ReadingAScoreAddsTheAudioFamilyToItsOrder)
{
    MasterScore* score = ScoreRW::readScore(u"copypaste_data/copypaste_parts.mscx");
    ASSERT_TRUE(score);
    EXPECT_EQ(score->scoreOrder().id, String(u"orchestra"));
    EXPECT_EQ(audioGroupCount(score->scoreOrder()), 1u);
    EXPECT_EQ(score->scoreOrder().groups.front().family, String(u"audio"));
    EXPECT_FALSE(score->scoreOrder().customized);
    delete score;
}

// The same instruments sorted by the library order that now has the audio family first are still
// in order (the family shifts every index by the same amount), and audio sorts before them
TEST_F(Engraving_FontDawAudioStaffTests, LibraryOrderWithAudioFamilyStillMatchesOrderedParts)
{
    const ScoreOrder* library = nullptr;
    for (const ScoreOrder& order : instrumentOrders) {
        if (order.id == u"orchestra") {
            library = &order;
        }
    }
    ASSERT_TRUE(library);
    std::vector<int> indices;
    for (const String& id : { String(u"flute"), String(u"piano"), String(u"violin"), String(u"violoncello") }) {
        indices.push_back(library->instrumentSortingIndex(id, false));
    }
    EXPECT_TRUE(library->isScoreOrder(indices));
    EXPECT_LT(library->instrumentSortingIndex(FONTDAW_AUDIO_INSTRUMENT_ID, false), indices.front());
}

// Review of #301, M1: the "Audio track" template is never a guess. Its channel is bank 0 program 0
// and its group is first, so before the fix every search by MIDI program or by name could return
// it, and an imported or old instrument became an audio part.
TEST_F(Engraving_FontDawAudioStaffTests, TheAudioTemplateIsNeverGuessedFromAMidiProgram)
{
    ASSERT_TRUE(searchTemplate(FONTDAW_AUDIO_INSTRUMENT_ID)); // registered, and found by its id
    for (int program : { 0, 1 }) {
        const InstrumentTemplate* t = searchTemplateForMidiProgram(0, program, false);
        EXPECT_FALSE(isAudioTrackTemplate(t)) << "program " << program;
    }
}

TEST_F(Engraving_FontDawAudioStaffTests, TheAudioTemplateIsNeverGuessedFromAName)
{
    for (const String& name : { String(u"Audio track"), String(u"Audio"), String(u"Melody"), String(u"Part 1") }) {
        EXPECT_FALSE(isAudioTrackTemplate(searchTemplateForInstrNameList({ name }))) << name.toStdString();
    }
    EXPECT_FALSE(searchTemplateIndexForTrackName(u"Audio track").instrTemplate);
}

TEST_F(Engraving_FontDawAudioStaffTests, CombinedTemplateSearchNeverGivesTheAudioTemplate)
{
    for (const String& name : { String(u"Guitar track"), String(u"Bass track"), String(u"Audio track"), String(u"Melody") }) {
        for (int program : { 0, 1 }) {
            Instrument instrument(u"");
            instrument.setTrackName(name);
            instrument.setLongName(name);
            instrument.channel(0)->setProgram(program);
            const InstrumentTemplate* t = combinedTemplateSearch(instrument);
            EXPECT_FALSE(isAudioTrackTemplate(t)) << name.toStdString() << ", program " << program;
        }
    }
}

// MuseScore 1.x and 2.x files have no instrument id: it is guessed on reading. None of the
// compatibility test files may end up with an audio part.
TEST_F(Engraving_FontDawAudioStaffTests, OldFilesWithoutInstrumentIdsGetNoAudioParts)
{
    int files = 0;
    for (const char* dir : { "compat114_data", "compat206_data" }) {
        const std::filesystem::path root = std::filesystem::path(ScoreRW::rootPath().toStdString()) / dir;
        for (const auto& entry : std::filesystem::directory_iterator(root)) {
            const std::string name = entry.path().filename().string();
            if (entry.path().extension() != ".mscx" || name.find("-ref") != std::string::npos) {
                continue;
            }
            MasterScore* score = ScoreRW::readScore(String::fromStdString(std::string(dir) + "/" + name));
            if (!score) {
                continue;
            }
            ++files;
            for (const Part* part : score->parts()) {
                EXPECT_FALSE(isAudioPart(part)) << dir << "/" << name << ": " << part->partName().toStdString();
            }
            delete score;
        }
    }
    EXPECT_GT(files, 20);
}

// Fable check of #301, M-A: Add > Audio track hands setParts every existing part, shared-staves
// groups included. With such a list, a score with staff sharing keeps its group and the setting.
TEST_F(Engraving_FontDawAudioStaffTests, SetPartsWithTheAudioTemplateKeepsSharedStaves)
{
    MasterScore* score = compat::ScoreAccess::createMasterScore(nullptr);
    Part* first = insert(score, u"violin");
    Part* second = insert(score, u"violin");
    ASSERT_TRUE(first && second);
    edit(score, [&]() {
        Transaction& tx = score->transactionManager()->currentOrDummyTransaction();
        EditStaveSharing::createSharedPart(tx, { first, second });
        score->undoChangeStyleVal(Sid::enableStaveSharing, true);
    });
    ASSERT_TRUE(score->hasSharedParts());

    std::vector<EditPart::PartEntry> entries;
    for (Part* part : score->parts()) {
        entries.push_back({ part, nullptr, false });
    }
    entries.push_back({ nullptr, searchTemplate(FONTDAW_AUDIO_INSTRUMENT_ID), false });
    const size_t before = score->parts().size();

    edit(score, [&]() {
        EditPart::setParts(score->transactionManager()->currentOrDummyTransaction(), score, entries, score->scoreOrder());
    });

    EXPECT_EQ(score->parts().size(), before + 1);
    EXPECT_TRUE(isAudioPart(score->parts().back()));
    EXPECT_TRUE(score->hasSharedParts());
    EXPECT_TRUE(score->style().styleB(Sid::enableStaveSharing));
    delete score;
}
