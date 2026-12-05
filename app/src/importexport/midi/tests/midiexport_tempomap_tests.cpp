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
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

// The MIDI export of the tempo map only (FD-194): the conductor events of a normal export, and nothing else.

#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <QBuffer>

#include "global/types/string.h"

#include "engraving/compat/midi/midicoreevent.h"
#include "engraving/dom/masterscore.h"

#include "engraving/tests/utils/scorerw.h"

#include "importexport/midi/internal/midiexport/exportmidi.h"
#include "importexport/midi/internal/midishared/midifile.h"

using namespace muse;
using namespace mu::engraving;
using namespace mu::iex::midi;

namespace {
const String MIDI_EXPORT_DATA_DIR(u"midiexport_data");

/// A meta event of the conductor track: tick, meta type, data
using ConductorEvent = std::tuple<int, int, std::vector<unsigned char> >;

bool isConductorEvent(const MidiEvent& ev)
{
    if (ev.type() != ME_META) {
        return false;
    }

    switch (ev.metaType()) {
    case META_TEMPO:
    case META_TIME_SIGNATURE:
    case META_KEY_SIGNATURE:
    case META_MARKER:
        return true;
    default:
        return false;
    }
}

struct ReadBack {
    bool ok = false;
    int division = 0;
    size_t trackCount = 0;
    std::vector<ConductorEvent> conductorEvents;   // of the first track, in file order
    std::vector<std::pair<int, int> > otherEvents; // anywhere in the file: type, meta type
};

ReadBack exportAndRead(MasterScore* score, bool tempoMapOnly, bool expandRepeats)
{
    ReadBack result;

    QBuffer buffer;
    EXPECT_TRUE(buffer.open(QIODevice::WriteOnly));
    ExportMidi exportMidi(score);
    exportMidi.setTempoMapOnly(tempoMapOnly);
    EXPECT_TRUE(exportMidi.write(&buffer, expandRepeats, /*exportRPNs*/ true));
    buffer.close();
    EXPECT_TRUE(buffer.open(QIODevice::ReadOnly));

    MidiFile file;
    try {
        if (!file.read(&buffer)) {
            ADD_FAILURE() << "cannot read back the exported MIDI file";
            return result;
        }
    } catch (const QString& error) {
        ADD_FAILURE() << "cannot read back the exported MIDI file: " << error.toStdString();
        return result;
    }

    result.ok = true;
    result.division = file.division();
    result.trackCount = file.tracks().size();

    for (size_t trackIdx = 0; trackIdx < file.tracks().size(); ++trackIdx) {
        for (const auto& [tick, ev] : file.tracks().at(trackIdx).events()) {
            if (trackIdx == 0 && isConductorEvent(ev)) {
                const unsigned char* data = ev.edata();
                std::vector<unsigned char> bytes;
                if (data) {
                    bytes.assign(data, data + ev.len());
                }
                result.conductorEvents.emplace_back(tick, ev.metaType(), std::move(bytes));
            } else {
                result.otherEvents.emplace_back(ev.type(), ev.type() == ME_META ? ev.metaType() : -1);
            }
        }
    }

    return result;
}

size_t countOf(const std::vector<ConductorEvent>& events, int metaType)
{
    size_t count = 0;
    for (const ConductorEvent& ev : events) {
        if (std::get<1>(ev) == metaType) {
            ++count;
        }
    }
    return count;
}
}

class MidiExportTempoMapTests : public ::testing::TestWithParam<std::tuple<std::string, bool> >
{
};

TEST_P(MidiExportTempoMapTests, sameConductorTrackAsANormalExport_andNothingElse)
{
    const auto& [name, expandRepeats] = GetParam();

    std::unique_ptr<MasterScore> score(ScoreRW::readScore(MIDI_EXPORT_DATA_DIR + u'/' + String::fromUtf8(name.c_str()) + u".mscx"));
    ASSERT_TRUE(score);
    score->doLayout();
    score->rebuildMidiMapping();

    const ReadBack normal = exportAndRead(score.get(), /*tempoMapOnly*/ false, expandRepeats);
    const ReadBack tempoMap = exportAndRead(score.get(), /*tempoMapOnly*/ true, expandRepeats);
    ASSERT_TRUE(normal.ok);
    ASSERT_TRUE(tempoMap.ok);

    // the test scores have something to compare
    EXPECT_GT(countOf(normal.conductorEvents, META_TEMPO), 0u);
    EXPECT_GT(countOf(normal.conductorEvents, META_TIME_SIGNATURE), 0u);
    EXPECT_GT(countOf(normal.conductorEvents, META_KEY_SIGNATURE), 0u);

    // the same tempo map: tempo, time signatures, key signatures and markers, at the same ticks
    EXPECT_EQ(tempoMap.division, normal.division);
    EXPECT_EQ(tempoMap.conductorEvents, normal.conductorEvents);

    // one track, and nothing in it but the conductor events
    EXPECT_EQ(tempoMap.trackCount, 1u);
    for (const auto& [type, metaType] : tempoMap.otherEvents) {
        ADD_FAILURE() << "an event that is not part of the tempo map: type " << type << ", meta type " << metaType;
    }

    // and the normal export does have notes
    bool normalHasNotes = false;
    for (const auto& [type, metaType] : normal.otherEvents) {
        normalHasNotes = normalHasNotes || type == ME_NOTEON;
    }
    EXPECT_TRUE(normalHasNotes);
}

INSTANTIATE_TEST_SUITE_P(Scores, MidiExportTempoMapTests, ::testing::Values(
                             // tempo and time signature changes, with pauses (the hidden beat)
                             std::make_tuple(std::string("testPausesTempoTimesigChange"), true),
                             std::make_tuple(std::string("testPausesRepeats"), true),
                             std::make_tuple(std::string("testPausesRepeats"), false),
                             std::make_tuple(std::string("testHiddenBeat"), true),
                             // key signature changes through repeats
                             std::make_tuple(std::string("testRepeatsWithKeySigs"), true),
                             // rehearsal marks as markers
                             std::make_tuple(std::string("testBaroqueOrnaments"), true)
                             ));
