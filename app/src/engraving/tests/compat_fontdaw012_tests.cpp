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

// Files of FontDaw 0.1.0 to 0.1.2 (MSC_VERSION 500, written before upstream's merge of 4 December
// 2026) keep what they say when read and saved again: the fermata types, which they write as a
// <subtype> symbol name (upstream's a99e7fc0ce changed that to <fermataType>), and the slur and tie
// masks, which they write as <maskSlurTie> and the style tags maskSlurs / maskTies (upstream's
// 7b2fc5928b renamed them). Without the compat reading, a fermata becomes Normal with no hold in
// playback, and the next save makes that permanent.

#include <gtest/gtest.h>

#include <vector>

#include "engraving/dom/chord.h"
#include "engraving/dom/fermata.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/slur.h"
#include "engraving/dom/spanner.h"

#include "utils/scorerw.h"

using namespace mu::engraving;
using namespace muse;

static const String DATA_DIR("compat_fontdaw012_data/");

namespace {
std::vector<Fermata*> fermatas(MasterScore* score)
{
    std::vector<Fermata*> result;
    for (Segment* s = score->firstSegment(SegmentType::ChordRest); s; s = s->next1(SegmentType::ChordRest)) {
        for (EngravingItem* e : s->annotations()) {
            if (e->isFermata()) {
                result.push_back(toFermata(e));
            }
        }
    }
    return result;
}

Slur* firstSlur(MasterScore* score)
{
    for (const auto& item : score->spanner()) {
        if (item.second->isSlur()) {
            return toSlur(item.second);
        }
    }
    return nullptr;
}

//! What 0.1.2 wrote: a long fermata, a short one, a normal one with an explicit stretch of 3,
//! a slur not masked over signatures, and the style's masks off
void expectAsWritten(MasterScore* score, const char* when)
{
    SCOPED_TRACE(when);
    ASSERT_TRUE(score);

    const std::vector<Fermata*> f = fermatas(score);
    ASSERT_EQ(f.size(), 3u);

    EXPECT_EQ(f[0]->fermataType(), FermataType::Long);
    EXPECT_DOUBLE_EQ(f[0]->timeStretch(), f[0]->propertyDefault(Pid::TIME_STRETCH).toDouble());
    EXPECT_GT(f[0]->timeStretch(), 1.0);

    EXPECT_EQ(f[1]->fermataType(), FermataType::Short);
    EXPECT_DOUBLE_EQ(f[1]->timeStretch(), f[1]->propertyDefault(Pid::TIME_STRETCH).toDouble());
    EXPECT_GT(f[1]->timeStretch(), 1.0);
    EXPECT_LT(f[1]->timeStretch(), f[0]->timeStretch());

    //! A <timeStretch> after the <subtype> wins
    EXPECT_EQ(f[2]->fermataType(), FermataType::Normal);
    EXPECT_DOUBLE_EQ(f[2]->timeStretch(), 3.0);

    Slur* slur = firstSlur(score);
    ASSERT_TRUE(slur);
    EXPECT_EQ(slur->getProperty(Pid::MASK_SLURTIE_SIGNATURES).value<AutoOnOff>(), AutoOnOff::OFF);

    EXPECT_FALSE(score->style().styleB(Sid::maskSlursOverSignatures));
    EXPECT_FALSE(score->style().styleB(Sid::maskTiesOverSignatures));
}
}

class Engraving_CompatFontDaw012Tests : public ::testing::Test
{
};

TEST_F(Engraving_CompatFontDaw012Tests, ReadAndSaveAgain)
{
    MasterScore* score = ScoreRW::readScore(DATA_DIR + u"fontdaw012.mscx");
    expectAsWritten(score, "read");
    if (!score) {
        return;
    }

    const String saved(u"fontdaw012-saved.mscx");
    ASSERT_TRUE(ScoreRW::saveScore(score, saved));
    delete score;

    MasterScore* reread = ScoreRW::readScore(saved, true);
    expectAsWritten(reread, "saved and read again");
    delete reread;
}
