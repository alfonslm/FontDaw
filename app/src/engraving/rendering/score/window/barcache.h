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

// DRAFT - NOT BUILT YET (the update window, steps 4.3 and 4.4;
// docs/fontdaw/design/fsharp-rewrite/11-update-window.md, "BarCache, exactly").
//
// What a bar contributes to values that hold for the whole system, cached per bar, so that the
// system's value is a fold over cached values and an edit recomputes the bars it touches.
//
// In line view the score is one system. Two things are one value for that whole system and are
// recomputed over every bar on every edit today (profile TR-005):
//  - THE DISTANCE BETWEEN TWO STAVES (SystemLayout::layout2): 22-24 % of an edit;
//  - THE HEIGHT OF EACH LYRICS LINE (LyricsLayout::computeVerticalPositions): about 15 %.
//
// GUI thread only; owned by the score's UpdateWindow (one per Score, so each part has its own).

#pragma once

#include <cstddef>
#include <vector>

#include "infrastructure/shape.h"

namespace mu::engraving {
class Measure;
class System;
}

namespace mu::engraving::rendering::score {
class LayoutContext;

class BarCache
{
public:
    // ---- the slices ------------------------------------------------------------------------
    //
    // createSkylines clears a staff's skylines and rebuilds them FOR THE RANGE'S BARS ONLY, and
    // after step 4.5 the range skyline no longer holds the spanners that were not laid out. So
    // the system's skyline cannot be the cache's input. The cache keeps, per bar and per staff,
    // the SKYLINE SLICES of that bar: the north and the south shapes of everything whose shape
    // INTERSECTS the bar's x range (not clipped to it; an item that reaches over three bars is
    // in the slices of all three), in system coordinates relative to the bar's x, so a sideways
    // shift leaves them valid.
    //  - Captured for every bar from the full layout's skylines, before the first range layout
    //    rebuilds them (UpdateWindow::captureAfterFullLayout).
    //  - Replaced for the bars of the range after their skylines are built, and for a bar outside
    //    the range that a laid-out item of the dependency window reaches into or no longer does.
    //  - After a tier-1 run (today's range driver) the same holds: only the range's slices are
    //    replaced, all others are kept (UpdateWindow::refreshAfterRangeRun).
    struct StaffSlice {
        Shape north;
        Shape south;
    };
    void setSlices(const Measure* bar, std::vector<StaffSlice> perStaff);

    // ---- staff distances (step 4.3) --------------------------------------------------------
    //
    // THE DEFINITION (exact; Fable check M4). For a bar and a pair of neighbouring visible
    // staves (upper, lower):
    //     entry = Shape::minVerticalDistance(S, N, clearance)
    // where S holds the elements of the upper staff's south skyline and N those of the lower
    // staff's north skyline that intersect the bar's x range WIDENED BY THE CLEARANCE
    // (Sid::skylineMinHorizontalClearance) ON BOTH SIDES, unclipped. They are read from this
    // bar's slices and its neighbours'. minVerticalDistance is a plain maximum over the pairs
    // that overlap horizontally within the clearance; every such pair of the whole system lies
    // in at least one bar's widened range, and no bar sees a pair that does not qualify, so
    //     max over bars (entry) == Skyline::minDistance over the whole system.
    //  - AN EMPTY S OR N CONTRIBUTES NOTHING. minVerticalDistance returns 0.0 for an empty shape
    //    and -DBL_MAX when no pair intersects; a bar with nothing in a slice must not lift the
    //    maximum to 0.0 when the true value is negative. `hasSkyline` is false then and the fold
    //    skips the bar.
    //  - Cross-staff beams: minVertSpaceForCrossStaffBeams restricted to the beams of this bar.
    //  - Spacers: vspacerDown(upper) and vspacerUp(lower) of the bar, with
    //    staff->staffHeight(bar->tick()), as layout2 reads them.
    struct StaffPairDistance {
        bool hasSkyline = false;
        double skyline = 0.0;       // before Sid::minVerticalDistance is added
        double crossBeams = 0.0;
        bool hasSpacer = false;
        double spacer = 0.0;        // staffHeight(tick) + gap
        bool spacerFixed = false;
    };
    void updateStaffDistances(const Measure* bar, const System* system, const LayoutContext& ctx);

    // The fold, IN BAR ORDER, as layout2's loop runs today: the first bar with a FIXED spacer
    // fixes the distance and ends the search (its staffHeight(tick) is used); otherwise the
    // maximum of the style's distance, the spacers, skyline + minVerticalDistance and crossBeams.
    // When the staff pair has no skyline entry in any bar (an empty staff skyline), the skyline
    // term is 0.0, which is what Skyline::minDistance gives for an empty skyline today.
    // In line view the result then goes through SysStaff::continuousDist as today (never smaller
    // than before) until FD-255 is decided; with FD-255 option 1 that step is dropped.
    double systemDistance(size_t upperStaff, size_t lowerStaff, const LayoutContext& ctx) const;

    // ---- lyrics lines (step 4.4) -----------------------------------------------------------
    //
    // How LyricsLayout::computeVerticalPositions(staffIdx, system) works today, which the cache
    // must reproduce exactly:
    //  1. collectLyricsVerses: the lyrics of the staff over the whole system, by verse, above and
    //     below;
    //  2. setDefaultPositions: a verse's default y depends on THE HIGHEST VERSE NUMBER ABOVE THE
    //     STAFF ANYWHERE IN THE SYSTEM (verses above are stacked from the top one down);
    //  3. checkCollisionsWithStaffElements: each verse is tested against the staff's skyline AS
    //     IT STANDS WHEN LYRICS ARE LAID OUT (before the items laid out after lyrics are added),
    //     and a verse that must move takes the verses outside it along
    //     (moveThisVerseAndOuterOnes): A VERSE'S OFFSET IS A RUNNING MAXIMUM OVER THE VERSES
    //     INSIDE IT, not its own maximum;
    //  4. addToSkyline.
    // So per bar, staff and side the cache keeps:
    //  - the highest verse number present in the bar;
    //  - for each verse present, the distance by which THIS BAR's skyline, as it stands at the
    //    moment lyrics are laid out (a slice taken at that moment for the range's bars, kept
    //    apart from the final slices above), would push that verse if it stood at its default
    //    position.
    struct LyricsBar {
        size_t staff = 0;
        bool above = false;
        int highestVerse = -1;              // -1: no lyrics of this side in the bar
        std::vector<double> pushPerVerse;   // by verse number; 0 where the bar does not push it
    };
    void updateLyrics(const Measure* bar, const System* system, const LayoutContext& ctx);

    // The system's values: the highest verse over all bars (it sets the default positions), and
    // per verse the offset = running maximum, from the innermost verse outwards, of the maximum
    // over bars of pushPerVerse. When neither changed by an edit, only the range's lyrics are
    // positioned. When one changed, every lyric and lyrics line of the affected verses moves by
    // the difference (ChangedArea::lyricsLineMoved) and its skyline contribution moves with it;
    // none is laid out again.
    int highestVerse(size_t staff, bool above) const;
    double verseOffset(size_t staff, int verse, bool above) const;

    // ---- hideEmptyStaves (step 4.6b; Fable check S4) ----------------------------------------
    // Per bar and staff: whether the bar "shows" the staff by SystemLayout's per-bar predicate
    // (computeShowSysStaff), and the spanners counted there; folded as a count per staff. An edit
    // that changes a count between zero and non-zero makes the run a full layout; otherwise
    // hideEmptyStaves' previous result holds and it is not run. When no staff can be hidden by
    // configuration at all, nothing is kept and hideEmptyStaves is skipped outright.
    void updateShowsStaff(const Measure* bar, const System* system, const LayoutContext& ctx);
    bool showCountCrossedZero() const;

    // ---- lifetime --------------------------------------------------------------------------
    bool hasEntry(const Measure* bar) const;    // false: UpdateWindow::invalidate (the way back)
    void barRemoved(const Measure* bar);
    void clear();                               // before a full layout recaptures everything
    size_t memoryBytes() const;

    // Test builds (the cache gate): equal to a BarCache captured from a full layout of a clone
    // of the score, entry by entry, slices included.
    bool equals(const BarCache& other, double tolerance) const;

private:
    struct BarEntry;
    std::vector<BarEntry*> m_bars;  // the worker chooses the container
};
}
