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

#include "fontdawaudiotemplate.h"

#include <algorithm>

#include "translation.h"

#include "fontdawaudiostaff.h"
#include "instrtemplate.h"
#include "score.h"
#include "scoreorder.h"
#include "stafftype.h"

namespace mu::engraving {
static const String AUDIO_ID(u"audio");

// instrtemplate.cpp: how the loader translates an instrument's names (context
// "engraving/instruments", disambiguated by the instrument id and the kind of name)
String translateInstrumentName(const String& instrumentId, const String& nameType, const String& text);

bool isAudioTrackTemplate(const InstrumentTemplate* templ)
{
    return templ && templ->id == FONTDAW_AUDIO_INSTRUMENT_ID;
}

//! The Audio family's place in a score order. No section: ScoreOrder::read gives a family inside a
//! <section> brackets, whatever the section's attributes say, so a saved and reopened score would
//! bracket its audio tracks.
static ScoreGroup audioScoreGroup()
{
    ScoreGroup group;
    group.family = AUDIO_ID;
    group.section = String();
    group.bracket = false;
    group.barLineSpan = false;
    group.thinBracket = false;
    return group;
}

void registerAudioTrackTemplate()
{
    const bool known = std::any_of(instrumentGroups.begin(), instrumentGroups.end(), [](const InstrumentGroup* g) {
        return g->id == AUDIO_ID;
    });
    if (known) {
        return;
    }

    // Everything is new'd as the loader new's it, so clearInstrumentTemplates() frees it
    const InstrumentFamily* family = nullptr;
    for (const InstrumentFamily* f : instrumentFamilies) {
        if (f->id == AUDIO_ID) {
            family = f;
        }
    }
    if (!family) {
        InstrumentFamily* f = new InstrumentFamily;
        f->id = AUDIO_ID;
        f->name = muse::mtrc("engraving/instruments/family", "Audio");
        instrumentFamilies.push_back(f);
        family = f;
    }

    InstrumentTemplate* templ = new InstrumentTemplate;
    templ->id = FONTDAW_AUDIO_INSTRUMENT_ID;
    templ->musicXmlId = FONTDAW_AUDIO_INSTRUMENT_ID;
    templ->trackName = translateInstrumentName(templ->id, u"trackName", u"Audio track");
    templ->instrumentName.setLongName(translateInstrumentName(templ->id, u"longName", u"Audio track"));
    templ->instrumentName.setShortName(translateInstrumentName(templ->id, u"shortName", u"Audio"));
    // The description line under the New score dialog's lists (picture 1, approved 18 November 2026)
    templ->description = muse::mtrc("engraving/instruments", "An empty audio track. Import or record audio onto its staff later.");
    templ->staffCount = 1;
    templ->staffGroup = StaffGroup::STANDARD;
    templ->staffTypePreset = StaffType::preset(StaffTypes::STANDARD);
    templ->useDrumset = false;
    templ->family = family;
    templ->groupId = AUDIO_ID;
    templ->sequenceOrder = 0;
    if (const InstrumentGenre* common = searchInstrumentGenre(u"common")) {
        templ->genres.push_back(common);
    }
    // The default channel the loader gives every template (no sound of its own is set up here)
    InstrChannel channel;
    channel.setChorus(0);
    channel.setReverb(0);
    channel.setName(String::fromUtf8(InstrChannel::DEFAULT_NAME));
    channel.setProgram(0);
    channel.setBank(0);
    channel.setVolume(90);
    channel.setPan(0);
    templ->channel.push_back(channel);

    InstrumentGroup* group = new InstrumentGroup;
    group->id = AUDIO_ID;
    group->name = muse::mtrc("engraving/instruments/group", "Audio");
    group->instrumentTemplates.push_back(templ);
    instrumentGroups.insert(instrumentGroups.begin(), group);
}

void addAudioFamilyToScoreOrders()
{
    // The library orders. A score's own saved order gets the family when it is read
    // (addAudioFamilyToScoreOrder). When a score is saved, ScoreOrder::write writes the family into
    // its <Order>; upstream MuseScore and FontDaw 0.1 read it as an unknown family, harmlessly.
    for (ScoreOrder& order : instrumentOrders) {
        if (!order.hasGroup(AUDIO_ID)) {
            order.groups.insert(order.groups.begin(), audioScoreGroup());
        }
    }
}

void addAudioFamilyToScoreOrder(Score* score)
{
    if (!score) {
        return;
    }
    ScoreOrder order = score->scoreOrder();
    if (!order.isValid() || order.isCustom() || order.hasGroup(AUDIO_ID)) {
        return;
    }
    // Only when the library's order of that id has the family (FontDaw registered it): without
    // FontDaw's registration (upstream's own tests) a score's order is left as it is
    const bool fromLibrary = std::any_of(instrumentOrders.begin(), instrumentOrders.end(), [&order](const ScoreOrder& o) {
        return o.id == order.id && o.hasGroup(AUDIO_ID);
    });
    if (!fromLibrary) {
        return;
    }
    order.groups.insert(order.groups.begin(), audioScoreGroup());
    score->setScoreOrder(order);
}
}
