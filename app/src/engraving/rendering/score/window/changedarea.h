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

// DRAFT - NOT BUILT YET (the update window, steps 4.0b, 4.1 and 4.7;
// docs/fontdaw/design/fsharp-rewrite/11-update-window.md).
//
// What one window layout changed, collected while it runs, so that the index and the view are
// told only that: which bars were laid out, what only moved, and the area to repaint. It is the
// C++ counterpart of an F# result chunk (10-architecture.md, "The limited update window").
//
// GUI thread only. It lives in the score's UpdateWindow (UpdateWindow::beginRun / lastChange),
// NOT in the LayoutContext, which dies inside layoutScore. After the run its repaint rect is
// added to the score's pending changed area (UpdateWindow::addChangedArea, a union), which the
// senders of Notation::notationChanged take and clear; the gates read the counts.
//
// It is the one place that tells LineViewIndex what the LAYOUT changed. The index is also told
// by System::add / System::remove (spanner segments) and dropped by Page::invalidateBspTree
// (lineviewindex.h, "Lifetime").

#pragma once

#include <cstddef>

#include "draw/types/geometry.h"

namespace mu::engraving {
class EngravingItem;
class Measure;
}

namespace mu::engraving::rendering::score {
class LineViewIndex;

class ChangedArea
{
public:
    // A bar of the run's range was laid out: its old bounds are taken before, its new bounds
    // now; LineViewIndex::barChanged.
    void barAboutToBeLaidOut(const Measure* bar);
    void barLaidOut(const Measure* bar);

    // An item positioned in system coordinates was laid out again, created or removed (a spanner
    // segment, a beam across a barline, a header item, a lock indicator the driver recreated).
    void systemItemLaidOut(EngravingItem* item, const muse::RectF& oldBounds);
    void systemItemRemoved(EngravingItem* item, const muse::RectF& oldBounds);

    // THE THREE KINDS OF SHIFT. Each is ONE PASS that writes positions (upstream reads pos()
    // everywhere, so positions really move; a per-system offset is not used in this stage).
    //
    //  1. Sideways: the bars from `first` on moved by dx (a bar's width changed). With them move
    //     the items positioned in system coordinates that belong to those bars: beams (the
    //     driver's existing "fix beam positions") and the spanner segments that start after the
    //     run's range. A spanner that overlaps the range was laid out again.
    void shiftedSideways(const Measure* first, double dx);

    //  2. Staff distance: the staves from `firstStaff` down moved by dy for the whole system.
    //     WHAT IS REDONE IS EXACTLY WHAT RUNS AFTER SystemLayout::layout2 IN THE DRIVER, for all
    //     bars, because nothing laid out before layout2 holds a staff's y: layoutBarLine2 and
    //     MeasureLayout::layout2; cross-staff beams, tuplets, arpeggios, tremolos and slurs;
    //     brackets and instrument names (layout2 itself); masks. (Today the chord part of that
    //     runs for the range's bars only, so cross-staff beams elsewhere are stale after a
    //     change of distance: expected on step 4.0's list of today's differences.) This pass is
    //     O(bars x staves) and repaints the view from the first moved staff down. It is rare
    //     while distances only grow; FD-255's option 1 makes it frequent.
    void staffMoved(size_t firstStaff, double dy);

    //  3. Lyrics line: every lyric and lyrics line of one verse of one staff moved by dy; their
    //     skyline contribution moves with them (BarCache).
    void lyricsLineMoved(size_t staff, int verse, bool above, double dy);

    // Counter: window.shift (kind, bars, system items moved, ms). The one part of a local edit
    // that grows with the score, with a small constant per item; reported apart.

    // The area to repaint, in page coordinates: old and new bounds of what was laid out; for a
    // sideways shift, the strip from the edit to the right end of the system (the view clips it
    // to what is on screen); for a vertical shift, the band from the moved staff or line down.
    // It reaches the view through Notation::notationChanged(rect) (the markers in
    // notationundostack.cpp and notationinteraction.cpp), not through MasterScore::update's
    // viewer loops, which reach nothing in the app. Counter: paint.area (px^2, share of the view).
    muse::RectF repaintRect() const;

    // The counts of the run, for the window gate (reported from step 4.1 on): the gate checks
    // that they do not depend on the score's length; only the shift counts may.
    struct Counts {
        int barsLaidOut = 0;
        int systemItemsLaidOut = 0;
        int itemsShiftedSideways = 0;
        int itemsShiftedVertically = 0;
        int indexBarsRebuilt = 0;
    };
    Counts counts() const;

    void reset(LineViewIndex* index);

private:
    LineViewIndex* m_index = nullptr;
    muse::RectF m_rect;
    Counts m_counts;
};
}
