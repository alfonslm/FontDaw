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
#include <vector>

#include "engraving/compat/scoreaccess.h"
#include "engraving/dom/excerpt.h"
#include "engraving/dom/factory.h"
#include "engraving/dom/layoutbreak.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/note.h"
#include "engraving/dom/part.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/slur.h"
#include "engraving/dom/spanner.h"
#include "engraving/dom/staff.h"
#include "engraving/dom/system.h"
#include "engraving/editing/editpart.h"
#include "engraving/editing/transaction/transaction.h"
#include "engraving/editing/transaction/undostack.h"

using namespace mu::engraving;
using namespace muse;

// FontDaw (FD-316 slur-unshown-voice): a slur is added in the main score to notes in voice 1, which an open part does not
// show. The part gets the slur too, and has no notes for it to start and end on.
class Engraving_SlurUnshownVoiceTests : public ::testing::Test
{
public:
    static constexpr int BARS = 4;

    using Score_ptr = std::unique_ptr<MasterScore>;

    // One staff with eighth notes in voice 1, and an open part that shows voices 2 to 4, with a new system in its second and in
    // its third bar
    void SetUp() override
    {
        m_score.reset(compat::ScoreAccess::createMasterScore(nullptr));
        Part* instrument = new Part(score());
        score()->appendPart(instrument);
        score()->appendStaff(Factory::createStaff(instrument));
        score()->appendMeasures(BARS);
        edit([this](Transaction&) {
            for (Fraction tick(0, 1); tick < score()->endTick(); tick += Fraction(1, 8)) {
                Segment* segment = score()->tick2measure(tick)->undoGetSegment(SegmentType::ChordRest, tick);
                score()->setNoteRest(segment, 0, NoteVal(60), Fraction(1, 8));
            }
        });

        Excerpt* excerpt = Excerpt::createExcerptsFromParts({ instrument }, score()).front();
        excerpt->setName(u"Part 1");
        edit([this, excerpt](Transaction&) {
            score()->initAndAddExcerpt(excerpt, false);
            excerpt->excerptScore()->undoChangeStyleVal(Sid::createMultiMeasureRests, false);
        });
        m_part = excerpt->excerptScore();
        edit([this](Transaction& tx) { EXPECT_TRUE(EditPart::setVoiceVisible(tx, m_part, m_part->staff(0), 0, false)); });
        m_part->setIsOpen(true);
        edit([this](Transaction&) {
            for (Measure* m : { m_part->firstMeasure(), m_part->firstMeasure()->nextMeasure() }) {
                LayoutBreak* lineBreak = Factory::createLayoutBreak(m);
                lineBreak->setLayoutBreakType(LayoutBreakType::LINE);
                m_part->undoAddElement(lineBreak);
            }
        });
        m_part->doLayout();
        ASSERT_NE(m_part->firstMeasure()->system(), m_part->firstMeasure()->nextMeasure()->system());
    }

    MasterScore* score() const { return m_score.get(); }
    Score* part() const { return m_part; }

    void edit(const std::function<void(Transaction&)>& func)
    {
        score()->startCmd(TranslatableString::untranslatable("Slur unshown voice tests"));
        func(score()->transactionManager()->currentOrDummyTransaction());
        score()->endCmd();
    }

    // The part's own rests go: its voice 1 is empty, as in bars that were added before FD-328 (added-bar-part-voice), or after
    // undo of a note (FD-330 part-rest-undo)
    void emptyThePart()
    {
        edit([this](Transaction&) {
            for (Measure* m = part()->firstMeasure(); m; m = m->nextMeasure()) {
                for (Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
                    if (EngravingItem* item = s->element(0)) {
                        part()->doUndoRemoveElement(item);
                    }
                }
            }
        });
    }

    Slur* addSlurToThePart(const Fraction& from, const Fraction& to)
    {
        Slur* slur = Factory::createSlur(part()->dummy());
        edit([&](Transaction&) {
            slur->setTick(from);
            slur->setTick2(to);
            slur->setTrack(0);
            slur->setTrack2(0);
            part()->doUndoAddElement(slur);
        });
        return slur;
    }

    static void expectNotDrawn(const Slur* slur)
    {
        for (const SpannerSegment* segment : slur->spannerSegments()) {
            EXPECT_TRUE(toSlurSegment(segment)->ldata()->path().isEmpty());
        }
    }

private:
    Score_ptr m_score;
    Score* m_part = nullptr;
};

// Where the slur starts and ends. The part has one bar in its first system, one in the second and the rest in the third.
struct SlurRange
{
    Fraction from;
    Fraction to;
};

static const std::vector<SlurRange> SLUR_RANGES {
    { Fraction(1, 8), Fraction(3, 8) },   // inside the first system
    { Fraction(1, 8), Fraction(9, 8) },   // to the second system
    { Fraction(0, 1), Fraction(1, 1) },   // from the start of a bar to the start of a bar
    { Fraction(1, 8), Fraction(17, 8) },  // over the second system
    { Fraction(9, 8), Fraction(11, 8) },  // inside the second system
};

class Engraving_SlurUnshownVoiceRangeTests : public Engraving_SlurUnshownVoiceTests, public ::testing::WithParamInterface<SlurRange>
{
};

INSTANTIATE_TEST_SUITE_P(Ranges, Engraving_SlurUnshownVoiceRangeTests, ::testing::ValuesIn(SLUR_RANGES));

// Slurs without a start or an end, in a part whose voice 1 is empty: the layout of the part leaves them out.
// They are put into the part directly, so that the tests do not depend on what adding a slur to the main score does.
TEST_P(Engraving_SlurUnshownVoiceRangeTests, LayoutOfASlurWithoutEnds)
{
    emptyThePart();
    Slur* slur = addSlurToThePart(GetParam().from, GetParam().to);
    part()->doLayout();
    ASSERT_TRUE(part()->lastMeasure()->system());
    EXPECT_FALSE(slur->startCR());
    EXPECT_FALSE(slur->endCR());
    expectNotDrawn(slur);
}

// Two of them in the same systems: the layout compares slurs with each other
TEST_P(Engraving_SlurUnshownVoiceRangeTests, LayoutOfTwoSlursWithoutEnds)
{
    emptyThePart();
    Slur* first = addSlurToThePart(GetParam().from, GetParam().to);
    Slur* second = addSlurToThePart(GetParam().from + Fraction(1, 8), GetParam().to + Fraction(1, 8));
    part()->doLayout();
    ASSERT_TRUE(part()->lastMeasure()->system());
    expectNotDrawn(first);
    expectNotDrawn(second);
}

// The part has a note where the slur ends, in the second or the third system, and nothing where it starts
TEST_F(Engraving_SlurUnshownVoiceTests, LayoutOfASlurWithoutAStart)
{
    for (int endBar : { 1, 2 }) {
        SCOPED_TRACE(endBar);
        SetUp();
        emptyThePart();
        const Fraction to = Fraction(endBar, 1) + Fraction(1, 8);
        edit([this, endBar](Transaction&) {
            // voice 2 of the main score is voice 1 of the part
            for (Fraction tick(endBar, 1); tick < Fraction(endBar + 1, 1); tick += Fraction(1, 8)) {
                Segment* segment = score()->tick2segment(tick, true, SegmentType::ChordRest);
                if (!segment->element(1)) {
                    score()->expandVoice(segment, 1);
                }
                score()->setNoteRest(segment, 1, NoteVal(48), Fraction(1, 8));
            }
        });
        Slur* slur = addSlurToThePart(Fraction(1, 8), to);
        part()->doLayout();
        EXPECT_FALSE(slur->startCR());
        ASSERT_TRUE(slur->endCR());
        EXPECT_TRUE(slur->endCR()->isChord());
        EXPECT_EQ(slur->endCR()->tick(), to);
        expectNotDrawn(slur);
    }
}
