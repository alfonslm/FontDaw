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

#include "global/types/string.h"
#include "global/types/translatablestring.h"

#include "engraving/types/fraction.h"
#include "engraving/types/types.h"

namespace mu::engraving {
class Score;
}

namespace mu::scorerepair {
//! What the check found. One kind per row of the wizard's summary (design: docs/fontdaw/design/
//! score-repair/README.md, "The flow", panel 1).
enum class FindingKind {
    StaffTypeChangeOnMMRest,     // FD-240: a change held by a multimeasure rest
    DuplicateStaffTypeChanges,   // FD-213: two or more changes of one staff in one bar
    DoubledNotes,                // two notes of the same pitch in one chord of one voice
    PartLongerThanFullScore,     // a part has bars the full score does not have
    PartShorterThanFullScore,    // reported only ("Also found"), never repaired here
    PartOutOfStep,               // the same number of bars, but they do not line up; reported only
};

//! Where a finding is handled, in the wizard's order (owner, version 8): the parts' empty extra
//! bars first, then the simple groups, then the bars to review, last the parts with content in
//! their extra bars or out of step.
enum class RepairGroup {
    PartBarCounts,   // panel 2: in-step parts whose extra bars hold only rests ("Cut N parts")
    OnlyRests,       // panel 3: changes on multimeasure rests
    OneHeldNote,     // panel 3: duplicated changes where one note is held through the bar
    LookTheSame,     // panel 3: other duplicated changes, identical doubled notes
    Review,          // panel 5: one bar at a time, with choices
    ReportOnly,      // listed, not repaired: a shorter part, a part out of step or with content in its
                     // extra bars (owner, 2 December 2026: the user lines those up with cut and paste;
                     // the finding carries a hint), a held change the load repair also leaves in place
};

//! The choices a finding can offer (README, "Choices per finding"). Not every finding has all.
enum class RepairOptionId {
    MoveChangeToRestEnd,      // a change on a rest: to the rest's last bar (recommended)
    MoveChangeToRestStart,    // ... to the rest's first bar
    KeepOneChange,            // duplicated changes
    KeepTiedNote,             // doubled notes: keep the tied one (recommended when one is tied)
    KeepFirstNote,            // doubled notes: keep the first
    KeepBoth,                 // doubled notes: leave the chord as it is
    CutEmptyExtraBars,        // an in-step part, extra bars hold only rests
    // Cut by the owner for 0.1.2 (2 December 2026), and not offered: lining up an out-of-step part
    // (the user does it with cut and paste) and adding the bars to the full score. "Keep both versions"
    // (duplicate the staff) is for a later version; no option of its own until then.
};

struct RepairOption {
    RepairOptionId id = RepairOptionId::KeepBoth;
    muse::TranslatableString label;
    bool enabled = true;
    bool recommended = false;
    //! Shown as the tooltip of a greyed option, in plain words (no internal IDs in the UI).
    muse::TranslatableString disabledReason;
};

//! A bar, named by the full score's number; partBar is set where the part's own differs
//! ("bar 52 (bar 54 in the part)"). Both 1-based; 0 means "not set".
struct BarRef {
    int fullScoreBar = 0;
    int partBar = 0;
};

struct Finding {
    FindingKind kind = FindingKind::StaffTypeChangeOnMMRest;
    RepairGroup group = RepairGroup::Review;

    //! The score the finding is in: the full score (master) or a part's score. Never trusted:
    //! looked up in masterScore->scoreList() before use, and the finding re-checked
    //! (ScoreChecker::recheck) when its page is reached and just before its repair (README,
    //! "Contracts"). The wizard does not follow undo.
    mu::engraving::Score* score = nullptr;
    muse::String partName;   // empty for the full score

    mu::engraving::staff_idx_t staffIdx = 0;
    mu::engraving::Fraction tick;   // the bar's (or chord's) tick in that score
    BarRef bar;
    BarRef lastBar;                 // for a range (a multimeasure rest, a part's extra bars)
    mu::engraving::voice_idx_t voice = 0;
    int pitch = -1;                 // doubled notes only

    std::vector<RepairOption> options;   // the recommended one first; empty for ReportOnly

    //! For a ReportOnly finding: what the user can do by hand, in plain words (no internal IDs in the UI).
    //! Wording to the owner.
    muse::TranslatableString hint;
};

using Findings = std::vector<Finding>;
}
