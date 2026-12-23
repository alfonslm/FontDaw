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

#pragma once

// FontDaw: the "Audio track" entry of the instruments list and its family "Audio" (Batch 2 S2,
// docs/fontdaw/batches/batch-02/s2-audio-part.md, scope 2). Added when the instruments are
// loaded, not written into upstream's instruments.xml and orders.xml.

namespace mu::engraving {
class InstrumentTemplate;

//! The "Audio track" template (Batch 2 S2). It is never a guess: upstream's searches that guess an
//! instrument, or its clef, from a name, a MIDI program or a mix of both (combinedTemplateSearch,
//! searchTemplateForInstrNameList, searchTemplateForMidiProgram, searchTemplateIndexForTrackName,
//! defaultClef, the MIDI importer's guessing loops; used when importing MusicXML, MIDI, Guitar Pro,
//! MEI, TablEdit and reading MuseScore 1.x-3.5 files) skip it, so an ordinary instrument can never
//! become an audio part. Only an exact id (the dialogs, a FontDaw file, a plug-in naming it) gives
//! it. One predicate, checked by each of those searches (review of #301, M1; Fable check, S-A).
bool isAudioTrackTemplate(const InstrumentTemplate* templ);

//! Adds the group and family "Audio" and the "Audio track" template (instrument id
//! FONTDAW_AUDIO_INSTRUMENT_ID, one staff, no sound of its own) to the loaded instrument
//! templates. Called once after the instrument files are loaded; a second call adds nothing.
void registerAudioTrackTemplate();

//! Puts the family "Audio" first in every loaded score order (owner, 18 November 2026: audio
//! tracks sort first by default; the user can move them afterwards). An order that a score
//! saved unmodified stays unmodified: the addition is part of the order, not a customisation.
void addAudioFamilyToScoreOrders();

class Score;

//! A score whose saved order is one of the library's (same id, and the library's has the family)
//! without the Audio family gets the
//! family first, as the library order has it (coordinating session, 19 November 2026: one rule
//! everywhere, audio first). Called when a score is read (MscLoader). A custom order, an order the
//! library does not know, and one that has the family already are left as they are. The score's
//! "customised" mark is computed from the parts as usual: a score made before S2 whose audio part
//! is at the end shows "customised" until it is sorted again (FD-169).
void addAudioFamilyToScoreOrder(Score* score);
}
