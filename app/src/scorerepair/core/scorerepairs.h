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

#include <vector>

#include "global/types/ret.h"

#include "scorerepairtypes.h"

namespace mu::engraving {
class MasterScore;
class Score;
}

namespace mu::scorerepair {
//! The repairs, as undoable edits after opening (design README, "Undo").
//!
//! **Transactions (Fable's must 1).** Every function here runs inside a transaction the caller has
//! opened; none of them calls startCmd/endCmd. The wizard opens one per step through
//! masterNotation()->undoStack()->transaction(name, …), so repaint, "needs saving", autosave, the
//! undo state and playback follow as for any edit. One transaction per repaired bar; one for "Do
//! all" and one for "Cut N parts" (owner). The caller re-checks the finding first
//! (ScoreChecker::recheck) and skips it when it is gone.
//!
//! The result of each staff-type repair equals what the silent load repair does today
//! (CompatUtils::removeDuplicateStaffTypeChanges, #489's moveStaffTypeChangesOutOfMMRests), which
//! the load stops doing in PR d.
class ScoreRepairs
{
public:
    //! One finding, one chosen option (panels 4, 5, 5b).
    static muse::Ret apply(mu::engraving::MasterScore* score, const Finding& finding, RepairOptionId option);

    //! "Do all" for a group of panel 3, or "Cut N parts" in panel 2, inside one transaction.
    static muse::Ret applyGroup(mu::engraving::MasterScore* score, const Findings& group);

    // --- The repair steps --------------------------------------------------------------------

    //! TODO(FontDaw FD-240 b1, must 6): the two staff-type repairs go through a dedicated undoable
    //! engraving command, a new FontDaw file in src/engraving/editing/ (e.g. repairstafftypechange.h),
    //! that replays #489's raw-mutation repair (take the change off the rest's list, add it at the
    //! last bar, erase the rest's entry, undo the rescaling of the bars inside the rest) and its exact
    //! inverse. The ordinary remove/add path (Measure::remove, undoRemoveElement) rescales manual
    //! offsets when the change alters the scale, and adding it again never scales back.
    static muse::Ret moveStaffTypeChangeOffMMRest(mu::engraving::MasterScore* score, const Finding& f, bool toRestEnd);
    static muse::Ret keepOneStaffTypeChange(mu::engraving::MasterScore* score, const Finding& f);

    //! Its own PR (b2) with tests for ties, fingerings, linked parts and tablature (owner).
    //! Possibly deferred from 0.1.2 (Fable's cut list; owner to decide).
    static muse::Ret removeDoubledNotes(mu::engraving::MasterScore* score, const Finding& f, RepairOptionId keep);

    //! An in-step part whose extra bars hold only rests: removeBarsFromPartOnly on them.
    static muse::Ret cutEmptyExtraBars(mu::engraving::MasterScore* score, const Finding& f);

    // Cut for 0.1.2 by the owner (2 December 2026): lining up an out-of-step part and adding the bars to
    // the full score. Those parts are reported only; the user lines them up with cut and paste.

    //! Removes bars [firstBar, lastBar] (0-based, the part's own numbering) from one part's score
    //! only, inside the caller's transaction. **Never Score::deleteMeasures**: it removes the same
    //! time range from the full score and every part, and past the full score's end tick2measure
    //! finds no bar (README, "Removing bars from a part"). Specified in full before PR a (Fable's
    //! must 2), because the pieces it is made of reach the full score through links:
    //!
    //! 1. **Refuse first**, changing nothing, when
    //!    - the range is not wholly extra bars (PartAligner: no bar in it matches the full score);
    //!    - a bar in the range holds anything but rests (PartAligner::barHoldsOnlyRests): this also
    //!      refuses a staff type change in the range, every spanner that starts or ends inside the
    //!      range, and anything held by a multimeasure rest over a bar of the range (its own, or one
    //!      that starts earlier): what MMRestLayout::changeMeasureElParents moved onto the rest measure
    //!      (time and key signatures, ambitus and annotations of the first bar; el(), end barline, clef
    //!      and breath of the last), as 5.0 files load it;
    //!    - a staff type entry starts inside the range without a change element there (older files,
    //!      FD-213: Staff::isStaffTypeStartFrom at a bar of the range);
    //!    - a **linked spanner that the part's undoInsertTime would adjust** (tick2 >= the range's
    //!      start) would get a tick or length different from its twin's in the full score.
    //!      SPANNER_TICK and SPANNER_TICKS are always linked, so the value written in the part lands
    //!      on **every** twin, in the full score and in other parts. A spanner after the range moves
    //!      back by the range's length, which must be where each twin already is; one across the range
    //!      would be shortened and is refused; one that ends exactly where the range starts is left as
    //!      it is. A line linked into another part but not into the full score is refused;
    //!    - a **melisma line in any score** (the full score, any part) overlaps the range. The part's
    //!      undoInsertTime ends with InsertTimeUnmanagedSpanner over every score, and a melisma line
    //!      whose length changes writes its lyric's LYRIC_TICKS (LyricsLine::setProperty), which the
    //!      layout does not restore. The lines exist once the score has been laid out.
    //! 2. **Clear the part's selection**, which may point into the bars.
    //! 3. **Unlink first, undoably** (EngravingObject::undoUnlink, which also unlinks what an element
    //!    carries, such as a rest's lyrics): the bars themselves (linked by counting on load), a
    //!    multimeasure rest over them, and every element in them that has links. Score::
    //!    undoRemoveMeasures would otherwise delete their twins in the full score: annotations, ties
    //!    and note-anchored spanners go through undoRemoveElement, staff type changes through
    //!    deleteItem, and both act on linked elements.
    //! 4. **Remove the bars and shift time in the part only:** undoRemoveMeasures on the part's score
    //!    with **moveStaffTypeChanges = true** (preserveTies = false), then the part's own
    //!    undoInsertTime for the removed length. The flag also moves the staff type entries of every
    //!    later change back with their bars (InsertRemoveMeasures::removeMeasures); with false, each
    //!    later change would keep its entry at the old tick (Fable, delta check of #492). Its other
    //!    half, deleting the changes inside the range, finds none (step 1).
    //!    undoInsertTime ends with InsertTimeUnmanagedSpanner, which shifts the unmanaged spanners
    //!    (lines of lyrics) of every score in scoreList(), not only the part's. With melismas over the
    //!    range refused (step 1), what moves elsewhere are dashes and lines after the range; every score
    //!    is laid out in full afterwards (setLayoutAll), which draws them from their lyrics again.
    //! 5. **Invalidate the part's note-input position**, which may point into the removed bars.
    //! 6. **The caller ends its transaction laying out every part** (endCmd(…, layoutAllParts = true), or
    //!    the notation layer's equivalent), also a part that is not open: MasterScore::update skips parts
    //!    that are not open, and saving does not lay them out, so the part's multimeasure rests would stay
    //!    as they were (a rest longer than its remaining bars) and be written so. After a removal at the
    //!    end of a rest, one layout still leaves a bar inside the rest pointing at a rest, which a second
    //!    layout clears, as upstream; recorded for b1 (README).
    //!
    //! Tests (PR a, tests/removebarstests.cpp, tests/removebarsmmresttests.cpp): removal at the end
    //! and in between; refusals (a matching bar, content, a linked line across the range, a linked line
    //! after it that would move, a line ending at the range's start left alone, an orphan staff type
    //! entry, a melisma over the range); the full score's linked line keeps its ticks and start/end
    //! elements; a staff type change after a removal in the middle keeps its bars; the full score's
    //! lyrics (dashes and a melisma's length) through undo and redo; multimeasure rests over the range
    //! (wholly inside, starting before it to the part's end, holding text or a change: refused, also
    //! when it starts before the range; one from bar 1 keeps the opening linked; as loaded, not laid
    //! out); twins in another part (one that would move: refused; a line linked into parts but not the
    //! full score: refused); a file saved out of step and reloaded; undo, redo, save and reload.
    static muse::Ret removeBarsFromPartOnly(mu::engraving::Score* part, int firstBar, int lastBar);
};
}
