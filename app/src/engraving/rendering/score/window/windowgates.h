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

// DRAFT - NOT BUILT YET (the update window, step 4.0 and every step after it;
// docs/fontdaw/design/fsharp-rewrite/11-update-window.md, "Gates"). TEST BUILDS ONLY: the checks
// every sub-step must pass. They live in src/engraving/tests.
//
// THE REFERENCE, stated once: THE FULL LAYOUT. A window layout is right when it gives what a full
// layout of the same score gives. Where today's range layout differs from a full layout, the
// difference is on step 4.0's list, and each entry of that list is either FIXED BY A NAMED
// SUB-STEP (the window then moves towards the full layout, which is a change users may see) or
// kept on the ACCEPTED LIST in 11-update-window.md with its reason. A fix users will notice goes
// to the owner before its sub-step is merged, beside FD-255.

#pragma once

#include <string>
#include <vector>

namespace mu::engraving {
class MasterScore;
}

namespace mu::engraving::rendering::score {
struct LayoutDifference {
    int step = 0;           // which edit of the session
    std::string item;       // kind, bar, staff
    std::string field;      // "pos", "shape", "missing", "extra"
    double delta = 0.0;
};

// GATE 1: SESSIONS AGAINST A CLONE. A session is a list of many edits made one after another on
// the same score WITHOUT a full layout in between, so that anything a cache or the index keeps
// wrongly accumulates and shows. After EACH step the score's layout data (position, shape,
// generated items; the dump of dumplayoutdata.cpp) is compared, within 1/1000 of a spatium, with
// that of A CLONE of the score in its current state that gets a full layout.
// - Scores: every score of vtest/scores that opens in line view, and the benchmark score at
//   quarter size.
// - A session's edits include: pitch changes; notes added and removed; an accidental that
//   appears and goes; lyrics typed in two verses; an articulation that pushes a lyrics line and
//   one that pushes a staff away, and their removal; a slur, a tie and a hairpin added across
//   barlines, lengthened, deleted; A TIE FROM THE LAST BAR OF THE EDIT'S RANGE INTO THE NEXT BAR,
//   with an edit that changes the tied note's bar (the tail's bars have no system while the
//   range is appended, which is what the tie's early layout tests); edits in the first two bars
//   (always tier 1); a note typed into a multimeasure rest; a clef change; a bar
//   inserted and deleted; a staff hidden; AND THE UNDO AND REDO of each.
std::vector<LayoutDifference> sessionVersusFullLayoutOfClone(MasterScore* score, const std::string& session);

// GATE 1b: THE CACHE GATE. After each step of the same sessions, the score's BarCache equals a
// BarCache captured from the clone's full layout (BarCache::equals), slices included. A wrong
// entry below the current maximum changes no position and would pass gate 1.
bool barCacheEqualsClone(MasterScore* score, const std::string& session, std::string* report);

// GATE 2: THE WINDOW GATE. The same local edits (the benchmark's A3 pitch up, A4 add a note, and
// the drop of A2) in the middle of the benchmark score at full, half and quarter length give
// ChangedArea::Counts that do not depend on the length. One edit changes a staff distance and one
// a lyrics line's height, so every kind of shift is exercised; only the shift counts may grow.
// Its counters are logged from step 4.1 on, but they first mean something at 4.6a, when Window
// runs exist (before that every run is tier 1 and visits every bar); the gate must pass at 4.9.
bool windowCountsIndependentOfLength(std::string* report);

// GATE 3: THE INDEX GATE, RUN UNDER ASAN. After every step of the sessions (deletes, undo and
// redo included), LineViewIndex returns the same items as a freshly rebuilt BSP tree of the
// page (LineViewIndex::equalsRebuiltTree), and no entry names a destroyed item.
bool indexEqualsRebuiltTree(MasterScore* score, const std::string& session, std::string* report);

// GATE 4: THE PICTURE (from 4.6a on; before that every repaint is whole). After each step, the view painted through the changed area equals the
// view painted whole, pixel for pixel, WITH THE OVERLAYS THAT SHARE THE VIEW'S paint() SHOWN:
// the playback cursor, loop markers, a range selection, the note-input cursor and the
// continuous panel, whose positions change with both kinds of shift.
bool partialRepaintEqualsFullRepaint(MasterScore* score, const std::string& session, std::string* report);

// GATE 5: THE WAY BACK. With a check forced to fail (a test hook) at each kind of place (inside
// the driver before and after the tail is re-attached, in BarCache's fold, in an index query), a
// release-style run finishes its layout with defined values, runs a full layout after
// layoutScore has returned, drops the index, logs one defect line, and the result equals the
// clone's.
bool fallbackGivesFullLayout(MasterScore* score, std::string* report);
}
