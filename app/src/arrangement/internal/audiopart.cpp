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

#include "audiopart.h"

#include <algorithm>

#include "engraving/dom/factory.h"
#include "engraving/dom/fontdawaudiostaff.h"
#include "engraving/dom/instrument.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/part.h"
#include "engraving/dom/rest.h"
#include "engraving/dom/score.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/staff.h"
#include "engraving/dom/stafftype.h"

using namespace mu::engraving;

namespace mu::arrangement {
muse::String audioPartShortName(const muse::String& trackName)
{
    muse::String name = trackName.trimmed();
    const size_t space = name.indexOf(u' ');
    if (space != muse::nidx && space > 0) {
        name = name.left(space);
    }
    if (name.size() <= MAX_SHORT_NAME) {
        return name;
    }
    return name.left(MAX_SHORT_NAME - 1) + u".";
}

Part* addAudioPart(Score* score, const muse::String& trackName)
{
    if (!score || !score->firstMeasure()) {
        return nullptr;
    }

    const muse::String shortName = audioPartShortName(trackName);

    Instrument instrument(FONTDAW_AUDIO_INSTRUMENT_ID);
    instrument.setMusicXmlId(FONTDAW_AUDIO_INSTRUMENT_ID);
    instrument.setTrackName(trackName);
    instrument.setLongName(trackName);
    instrument.setShortName(shortName);

    Part* part = new Part(score);
    part->setInstrument(instrument);
    part->setLongName(trackName);
    part->setShortName(shortName);

    score->undoInsertPart(part, score->parts().size());

    Staff* staff = Factory::createStaff(part);
    score->undoInsertStaff(staff, 0, /*createRests*/ true);
    applyAudioStaffSettings(score, part); // the one code path, shared with EditPart::appendStaves

    return part;
}

const Part* findAudioPart(const Score* score, const Track& track)
{
    if (!score || !track.partId.isValid()) {
        return nullptr;
    }
    const Part* part = score->partById(track.partId);
    return isAudioPart(part) ? part : nullptr;
}

std::vector<const Part*> resolveAudioParts(const Score* score, const TrackList& tracks)
{
    std::vector<const Part*> result;
    result.reserve(tracks.size());
    std::vector<const Part*> taken;
    for (const Track& track : tracks) {
        const Part* part = findAudioPart(score, track);
        if (part && std::find(taken.begin(), taken.end(), part) != taken.end()) {
            part = nullptr; // already shown by an earlier track
        }
        if (part) {
            taken.push_back(part);
        }
        result.push_back(part);
    }
    return result;
}

std::vector<const Part*> audioPartsWithoutTrack(const Score* score, const TrackList& tracks)
{
    std::vector<const Part*> result;
    if (!score) {
        return result;
    }
    const std::vector<const Part*> shown = resolveAudioParts(score, tracks);
    for (const Part* part : score->parts()) {
        if (isAudioPart(part) && std::find(shown.begin(), shown.end(), part) == shown.end()) {
            result.push_back(part);
        }
    }
    return result;
}
}
