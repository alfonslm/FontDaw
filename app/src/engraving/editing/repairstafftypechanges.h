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

#include <memory>
#include <vector>

#include "global/allocator.h"

#include "transaction/undoablecommand.h"

namespace mu::engraving {
class Measure;
class StaffType;
class StaffTypeChange;

// FontDaw (FD-240, score repair b1): the undoable repairs of staff type changes, used by the score
// repair wizard (src/scorerepair, core/scorerepairs.h). Must 6 of the architecture check of #492; the
// contract was revised after Fable's check of the b1 structure at df1e907 (M1-M7, S1-S3) and its delta
// check at a7dc417 (N1-N7).
//
// Why commands of their own: a staff type change shares its staff's StaffTypeList entry with its bar
// (and, when held, with the bar's multimeasure rest, #489). The ordinary paths (Measure::remove and
// Measure::add through undoRemoveElement/undoAddElement, Staff::removeStaffType) erase or create that
// entry and **rescale** the manual offsets of everything on the staff from that tick on when the type
// alters the scale (small staff, user scale); adding it again never scales back (Fable's check of #489,
// M1). These commands never rescale: they erase entries raw (Staff::eraseStaffTypeEntryRaw) and insert
// them with Staff::setStaffType, and undo restores the exact state before redo (offsets, entries, the
// changes' pointers and their order in el()). Compared with the load repairs (#489's
// CompatUtils::moveStaffTypeChangesOutOfMMRests with #490's follow-up, FD-213's
// removeDuplicateStaffTypeChanges), the result is equal up to floating-point rounding of offsets (#490
// rescales and scales back; these do neither).
//
// **Rules for the caller** (core/scorerepairs.cpp, inside the transaction the wizard opens):
// - One command per element in one score. Linked twins (the same change in a part and the full score,
//   where the full score can hold a change on a rest too) each get a command of their own, in the same
//   transaction; their order does not matter.
// - Check MoveHeldStaffTypeChange::canMove first (N5); when it is false the finding is gone (the checker
//   uses the same predicate, so it reports such a change ReportOnly and the wizard never gets here).
// - **Links are changed only with the existing commands, around these** (M4): push Unlink(held) before
//   a MoveHeldStaffTypeChange that will drop the held change, and, after it, Link(own, twin) if #490's
//   guard holds when evaluated after the unlink: `twin && twin != own && !own->links()`. A removed
//   duplicate is unlinked the same way, with Unlink pushed before it. **Push Unlink only when the change
//   has links** (N7: Unlink's constructor asserts a link set; in a score without parts there is none).
//   The commands themselves never call unlink() or linkTo().
// - Several held changes of one staff on one rest (M5): one command each, in the rest's el() order;
//   only the command that leaves no other change of that staff on the first bar or on the rest erases
//   the rest's entry (as Measure::remove's shared-entry check), so it is the last one that erases.
// - Clear the selection in every affected score before pushing (S3).

//! Moves a staff type change held by a multimeasure rest (on the rest measure's el(), as a 5.0 file
//! loads it) back to a bar under the rest: the rest's last bar (where the layout puts it and where the
//! full score's twin is; recommended) or its first bar.
class MoveHeldStaffTypeChange : public UndoableCommand
{
    OBJECT_ALLOCATOR(engraving, MoveHeldStaffTypeChange)

public:
    enum class Target {
        RestLastBar,    // #489's load repair
        RestFirstBar,   // the change keeps the rest's own entry. Option: a part's change then sits at a
                        // different tick from its twin in the full score; the checker must not report that
                        // again, or this target is dropped for 0.1.2 (decided in b1, README "b1 structure")
    };

    //! **The one predicate** for the checker and this command (N5), #490's guard: the rest has a first bar
    //! that points at it; its last bar resolves to an ordinary bar (not null, not the rest, not a rest
    //! measure) ending where the rest ends and starting at or after the rest; the rest starts at its first
    //! bar's tick (n2 of Fable's check of #495); and the rest does not start
    //! at bar 1 (reading the held change there already replaced the staff's first type, kept outside the
    //! list). When false, the checker reports the change ReportOnly (with a hint) and the caller returns
    //! "gone" instead of pushing.
    static bool canMove(const StaffTypeChange* held, const Measure* rest);

    MoveHeldStaffTypeChange(StaffTypeChange* held, Measure* rest, Target target);

    //! **State: m_applied, "the effect is in the score"** (N1). Redo acts only when !m_applied and its
    //! precondition holds; undo acts only when m_applied. The target and the branch (moved or dropped) are
    //! fixed at the first redo that acts.
    //!
    //! **redo**:
    //!  0. Precondition: the held change is where the constructor or the last undo left it (m_home: the
    //!     rest's el(), or the first bar's el() after an undo that found the rest gone, see 1'), and
    //!     canMove still holds for the rest the first bar points at now. Otherwise do nothing: m_applied
    //!     stays false, so the matching undo does nothing either, and the caller's Unlink/Link commands
    //!     stay balanced around a no-op.
    //!  1. Remember the change's index in its holder's el() (N4), and take it off raw (MeasureBase::
    //!     remove). The entry at the rest's tick stays.
    //!  2a. **Dropped**, when the target has its own change of that staff: the held change leaves the
    //!      score. It gets a copy of its type, as a change off a measure must (FD-296 dangling-staff-types, editmeasures.cpp's
    //!      detachStaffTypeChanges: setStaffType(new StaffType(*st), true)), and the command owns it (S1).
    //!      (The caller pushed Unlink before, and Link to the own change after, as above.)
    //!  2b. **Moved**: parent it to the target and add it there with Measure::add, which points it at the
    //!      target's entry, creating that entry if there is none. If the target had an entry without a
    //!      change element, Measure::add overwrites it: save a copy of that entry first (M3).
    //!  3. If the target is not the rest's first bar, and no other change of that staff remains on the
    //!     first bar or on the rest (M5): erase the entry at the rest's tick with Staff::
    //!     eraseStaffTypeEntryRaw (no rescale), keeping a copy of the erased StaffType.
    //!  4. triggerLayout on both bars; staffTypeListChanged at each changed tick (S3). m_applied = true.
    //! **undo** (only when m_applied), the exact inverse, in reverse order:
    //!  N3. First give the change an owned copy of its type (the M2 rule also applies when it leaves the
    //!      target), so nothing below reads an entry that is being erased.
    //!  3'. Re-insert the erased entry from its copy with Staff::setStaffType (no rescale).
    //!  2b'. Take the change off the target raw (MeasureBase::remove). Put the target's entry back as it was:
    //!       the saved entry without a change element, if there was one; otherwise erase the entry step 2b
    //!       created with Staff::eraseStaffTypeEntryRaw (N2: plain removeStaffType would rescale whenever
    //!       another entry lies between the rest's tick and the target, e.g. a change on a middle bar).
    //!  2a'. The command gives up ownership of the dropped change.
    //!  1'. **Never skipped** (N1): put the change back on the rest's el(), at its saved index (N4), when
    //!      the first bar still points at that rest (m_rest; reuseExistingMMRest keeps the same Measure
    //!      when a rest is re-spanned, so a re-spanned rest counts as the same); otherwise, when layout
    //!      has detached the rest meanwhile, put it raw onto the first bar's el() instead: same tick, same
    //!      entry, no rescale. Record where it went (m_home), so the next redo takes it from there. Then
    //!      re-point it at the rest's entry, which 3' re-inserted (FD-296, attachStaffTypeChanges:
    //!      entry = staff->setStaffType(tick, *copy); stc->setStaffType(entry, false)) (M2, N3).
    //!  4'. As 4. m_applied = false.
    //! Reachable: step 1 moves a change; step 2 cuts bars under minEmptyMeasures; undoing step 2 makes a new
    //! rest; undoing step 1 meets it (Fable N1).
    void redo() override;
    void undo() override;

    //! S1, N1: the command owns the held change exactly when wasDone && m_applied && m_dropped
    //! (cleanup(true) deletes it then); never otherwise: after a redo that did nothing, the change is a
    //! live element that layout moved.
    void cleanup(bool wasDone) override;

    UNDO_TYPE(CommandType::MoveHeldStaffTypeChange)
    UNDO_NAME("MoveHeldStaffTypeChange")
    UNDO_CHANGED_OBJECTS({ m_held, m_rest, m_target })

private:
    StaffTypeChange* m_held = nullptr;
    Measure* m_rest = nullptr;
    Measure* m_firstBar = nullptr;   // the rest's first bar
    Measure* m_home = nullptr;       // where the held change is between applications: m_rest, or m_firstBar
    Measure* m_target = nullptr;     // fixed at the first redo that acts
    Target m_targetKind = Target::RestLastBar;

    bool m_decided = false;          // m_target and m_dropped are fixed
    bool m_dropped = false;
    bool m_applied = false;          // N1: the effect is in the score

    // saved by redo for undo
    size_t m_homeIndex = 0;                              // N4: its index in m_home's el()
    bool m_targetEntryCreated = false;                   // 2b created the target's entry
    std::unique_ptr<StaffType> m_overwrittenTargetEntry; // 2b overwrote an entry without a change element
    std::unique_ptr<StaffType> m_erasedRestEntry;        // 3 erased the entry at the rest's tick
};

//! Removes one of several staff type changes of one staff in one bar (FD-213). The duplicates share the
//! bar's one entry, which stays, so nothing is rescaled and the staff's type from the bar on is the one
//! the file read last (as CompatUtils::removeDuplicateStaffTypeChanges). One command per extra change;
//! the caller keeps the first in the bar's el() and pushes one (with Unlink before it, when it has links)
//! for each other.
class RemoveDuplicateStaffTypeChange : public UndoableCommand
{
    OBJECT_ALLOCATOR(engraving, RemoveDuplicateStaffTypeChange)

public:
    //! Valid only while `extra` and at least one other change of the same staff are in `bar`'s el().
    RemoveDuplicateStaffTypeChange(StaffTypeChange* extra, Measure* bar);

    bool isValid() const;

    //! redo (when valid; m_applied as in MoveHeldStaffTypeChange): remember the change's index in the bar's
    //!     el() (S2: MeasureBase::add appends, and the order decides which change is first), take it off the
    //!     bar raw (MeasureBase::remove), and give it a copy of its type (M2, as Measure::remove does on the
    //!     load path): a change off a measure must not point at the shared entry, which the user can then
    //!     erase (wizard removes D, user deletes K, undo, undo of the wizard step would otherwise read a
    //!     freed entry). The shared entry is not touched.
    //! undo (only when m_applied): put it back into el() at its index raw, and re-point it at the bar's
    //!     entry (M2, as attachStaffTypeChanges: entry = staff->setStaffType(tick, *copy);
    //!     stc->setStaffType(entry, false)).
    //! Both: triggerLayout on the bar, staffTypeListChanged at its tick (S3).
    void redo() override;
    void undo() override;

    //! S1: the command owns the removed change exactly when wasDone && m_applied.
    void cleanup(bool wasDone) override;

    UNDO_TYPE(CommandType::RemoveDuplicateStaffTypeChange)
    UNDO_NAME("RemoveDuplicateStaffTypeChange")
    UNDO_CHANGED_OBJECTS({ m_extra, m_bar })

private:
    StaffTypeChange* m_extra = nullptr;
    Measure* m_bar = nullptr;
    size_t m_index = 0;      // its index in the bar's el(), saved by redo
    bool m_applied = false;
};
}
