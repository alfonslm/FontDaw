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

#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "engraving/editing/transaction/transaction.h"
#include "engraving/types/types.h"
#include "global/types/string.h"

#include "../arrangementtypes.h"

namespace mu::engraving {
class MasterScore;
class Part;
}

namespace mu::arrangement {
class IArrangement;
class IArrangementUndo;

//! Batch 2 S2: an audio part and its track are made, renamed and deleted together, as one undo
//! step (docs/fontdaw/batches/batch-02/s2-audio-part.md, scope 1, 5 and 6). One observer of the
//! master score's transactions, beside FD-151's BarShift and owned the same way by
//! ArrangementUndo, which registers it first.
//!
//! - began: records the score's audio parts (id, object and numbered name, Part::partName) and
//!   each track's partId.
//! - about to commit: compares them with the audio parts now in the score.
//!   - A part is new when its (id, object) pair was not there: a part removed and another added
//!     with the same id in one edit (Score::newPartId is the highest id plus one) is new.
//!   - A track that named a new part's id when the edit began holds a stale link (its part was
//!     deleted): the link is cleared. A track linked during the edit (S1's import,
//!     addMissingAudioParts) is the part's track and is kept.
//!   - A new part that no track shows then (audioPartsWithoutTrack, the same test as on open)
//!     gets an empty Musical track named after it (rule 1).
//!   - An audio part whose numbered name changed in the edit gives its track that name.
//!   - A part that was an audio part when the edit began and is not one now (removed; or its
//!     instrument replaced through the plug-in API) takes the track that named it then with it.
//!     The controller parks the track's mixer settings, so one undo brings back the part, the
//!     track with its clips and the strip as it was. It runs before BarShift, which skips the
//!     clips that went with it.
//!   All of it is one arrangement edit recorded in the same transaction. Nothing for a part
//!   removed from a part score: only the master score is observed.
//! - closed: drops the record.
//! Never runs on undo or redo: those restore the edit it recorded and open no transaction.
//!
//! What it does not see:
//! - an edit made while the undo stack is locked (a new score being built, some plug-ins) opens
//!   no transaction: such a part gets its track the next time the project opens
//!   (ArrangementController::addMissingTracks, the same audioPartsWithoutTrack test);
//! - "Replace instrument" through the plug-in API can turn a part into an audio part or back
//!   without appendStaves. The rule follows the instrument id (isAudioPart): a part that became
//!   an audio part is new, one that stopped being one is removed. Its staff settings are not
//!   applied then. The app's own Replace and Change instrument lists leave the audio track out
//!   (InstrumentListModel).
//! - a plug-in that adds a part by naming the audio instrument (appendPart("fontdaw-audio-track"),
//!   appendPartByMusicXmlId) makes an audio part through Score::appendPart, without appendStaves:
//!   the rule gives it a track, but its staff settings (clef and key off, invisible lines, hide
//!   when empty never) are not applied. It is an explicit id, not a guess (Fable check of #301, N-A).
class AudioPartRule : public mu::engraving::ITransactionObserver
{
public:
    //! `undo` records the edit (it joins the open transaction); it outlives this object.
    AudioPartRule(std::function<std::shared_ptr<IArrangement>()> arrangement, IArrangementUndo* undo);

    //! The score whose transactions are watched; null: none. Not owned.
    void setScore(mu::engraving::MasterScore* score);

    void transactionBegan() override;
    void transactionAboutToCommit(mu::engraving::Transaction& transaction) override;
    void transactionClosed(bool committed) override;

private:
    std::function<std::shared_ptr<IArrangement>()> m_arrangement;
    IArrangementUndo* m_undo = nullptr;
    mu::engraving::MasterScore* m_score = nullptr;
    struct PartRecord {
        mu::engraving::ID id;
        const mu::engraving::Part* part = nullptr; // compared only, never dereferenced
        muse::String name;                         // Part::partName when the edit began
    };
    std::vector<PartRecord> m_audioPartsBefore;                       // the score's audio parts when it began
    std::vector<std::pair<ArrTrackId, mu::engraving::ID> > m_linksBefore; // each track's partId when it began
    bool m_began = false;
    bool m_applying = false; // its own edit is running
};
}
