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

// Review of #301 (Batch 2 S2), M1: a MusicXML part without sound information is guessed from its
// name and MIDI program. FontDaw's "Audio track" template must never be that guess, or the part
// would become an audio part: its notes neither drawn nor played. The template is registered in
// this suite's environment, as the app does.

#include <gtest/gtest.h>

#include "engraving/compat/scoreaccess.h"
#include "engraving/dom/fontdawaudiostaff.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/part.h"
#include "importexport/musicxml/internal/import/importmusicxml.h"

using namespace mu;
using namespace muse;
using namespace mu::engraving;
using namespace mu::iex::musicxml;

static ByteArray partWithoutSound(const char* partName)
{
    const std::string xml = std::string()
                            + "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                            + "<score-partwise version=\"4.0\">\n"
                            + "  <part-list><score-part id=\"P1\"><part-name>" + partName + "</part-name></score-part></part-list>\n"
                            + "  <part id=\"P1\">\n"
                            + "    <measure number=\"1\">\n"
                            + "      <attributes><divisions>1</divisions></attributes>\n"
                            + "      <note><pitch><step>C</step><octave>4</octave></pitch><duration>4</duration><type>whole</type></note>\n"
                            + "    </measure>\n"
                            + "  </part>\n"
                            + "</score-partwise>\n";
    return ByteArray(xml.data(), xml.size());
}

TEST(MusicXml_FontDawAudioTemplateTests, APartWithoutSoundInformationStaysAnInstrument)
{
    for (const char* name : { "Melody", "Part 1", "Guitar track", "Audio track", "" }) {
        MasterScore* score = compat::ScoreAccess::createMasterScoreWithBaseStyle(muse::modularity::globalCtx());
        const Ret ret = importMusicXmlfromBuffer(score, u"part.xml", partWithoutSound(name), false);
        ASSERT_TRUE(ret) << name;
        ASSERT_EQ(score->parts().size(), 1u) << name;
        EXPECT_FALSE(isAudioPart(score->parts().front())) << name << ": " << score->parts().front()->instrumentId().toStdString();
        delete score;
    }
}
