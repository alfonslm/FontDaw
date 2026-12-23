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

// DRAFT - NOT BUILT YET (the update window, the plumbing step 4.0b;
// docs/fontdaw/design/fsharp-rewrite/11-update-window.md, "One decision, one switch, one way
// back"). The one place that decides whether a layout run in line view takes the update window or
// today's path, the state the window keeps between runs, the switches, and the way back.
//
// GUI thread only. ONE PER SCORE, OWNED BY THE SCORE (not by its System, which a full layout in
// line view deletes and creates again): the main score and every part (an excerpt is a Score of
// its own) each have their own index, bar cache and window state.

#pragma once

#include <vector>

#include "barcache.h"
#include "changedarea.h"
#include "lineviewindex.h"

namespace mu::engraving {
class MeasureBase;
class Score;
class System;
}

namespace mu::engraving::rendering::score {
class LayoutContext;

// The tiers of a layout run in line view.
enum class WindowTier {
    FullLayout,     // tier 0: layoutAll; also the way back after a failed check
    TodaysRange,    // tier 1: today's range driver, line for line (all bars visited, every whole-system pass)
    Window          // tier 2: the update window
};

// THE SWITCHES. All default to on once their sub-step is merged; all off gives the base behaviour
// exactly, BSP tree included. FONTDAW_UPDATE_WINDOW=0 (or the advanced setting of the same name)
// switches everything off; FONTDAW_UPDATE_WINDOW_OFF=<names, comma-separated> switches pieces off,
// to bisect a defect. Read once at start.
struct WindowSwitches {
    bool index = true;          // 4.1  LineViewIndex in place of the page's BSP tree
    bool repaintArea = true;    // 4.1  the changed area in place of updateAll
    bool barList = true;        // 4.6a the prefix / window / tail protocol
    bool shift = true;          // 4.7
    bool dependencies = true;   // 4.5
    bool distances = true;      // 4.3
    bool lyrics = true;         // 4.4
    bool masks = true;          // 4.2
    bool driverLoops = true;    // 4.6b
    static const WindowSwitches& get();
};

class UpdateWindow
{
public:
    // Called once at the start of a line-view layout run, before the tier is asked for: widens the
    // context's range over a whole run of multimeasure-rest-eligible bars that touches it, and
    // makes the structural test. It changes the context and this object, so it is not const;
    // tierFor below only reads.
    void prepareRun(LayoutContext& ctx);

    // THE ONE PREDICATE. Every marker's "in a Window run" means "when this returns Window"; no
    // marker tests isLayoutAll or the view mode on its own. Window only when ALL hold:
    //  - the score is in line view (LayoutMode::LINE; HORIZONTAL_FIXED keeps tier 1 in this stage:
    //    it shares the driver but spaces by duration and has no continuousDist. It does use the
    //    index, which serves any one-system page);
    //  - the run is not layoutAll;
    //  - the switches allow it;
    //  - the state is valid: a full layout has run since the state was last dropped, and the
    //    score is not a stale part (4.10: a stale score gets a full layout when shown);
    //  - the structural test passed in prepareRun;
    //  - the range does not include one of the first two bars.
    // Otherwise TodaysRange, or FullLayout when the state is invalid.
    WindowTier tierFor(const LayoutContext& ctx) const;

    // THE STRUCTURAL TEST (Fable check M1): the window is taken only when what the driver's
    // all-bar loop carries from bar 1 cannot have changed. Tested on STATE, never on a list of
    // commands (an upstream merge adds commands silently):
    //  - the bar list is the kept one: a pointer walk of first()/next() in multimeasure-rest form
    //    (getNextMeasure's view) against m_bars, with tick continuity (each bar's tick is the
    //    previous one's end); O(bars) with a tiny constant;
    //  - the numbering carry is unchanged: it is RECOMPUTED over the bars (the number offset,
    //    "exclude from measure count", section breaks that restart numbering, irregular bars, as
    //    adjustMeasureNumber and the driver carry them) and compared with the kept numbers; the
    //    kept numbers are not trusted on their own;
    //  - staff count and each staff's show() are the kept ones;
    //  - the first bar and the system's left margin inputs are untouched (the edit range does not
    //    include the first bar, an instrument name, a bracket, or an HBox with a system header);
    //  - no bar of the range is, becomes, or stops being part of a multimeasure rest whose run
    //    reaches outside the range: THE RANGE IS WIDENED to the whole run of rest-eligible bars
    //    that touches the edit before the test is made (a note typed into the middle of a
    //    multimeasure rest changes bars before the edit's tick range).
    // A failed test is not an error: the edit takes today's range driver, and the kept state is
    // refreshed from its result.
    bool structureUnchanged(const LayoutContext& ctx) const;

    // WHAT TIER 1 REPORTS FROM STEP 4.1 ON, before any Window run exists (4.6a): today's range
    // driver visits every bar, so it reports the bars of the context's range as laid out, calls
    // LineViewIndex::dropAll (as its invalidateBspTree does), and its changed area is "unknown",
    // which the senders turn into today's whole-view repaint. So at 4.1 the index is exercised
    // (gate 3 means something from 4.1), while the changed-area repaint and gates 2 and 4 first
    // mean something at 4.6a, when Window runs report real areas. Their counters are logged from
    // 4.1 on all the same, to show the starting point.

    // The kept bar list, in the form the driver appends them, with tick and number.
    struct KeptBar {
        MeasureBase* bar = nullptr;
        int ticks = 0;
        int number = 0;
    };

    // After a FULL layout in line view (tier 0): the whole state is captured from the result.
    // This is the one addition to a full layout's path ("line for line" has this exception, and
    // it is behind the switches): the bar list with ticks and numbers; every bar's BarCache
    // entry and skyline slices, taken from the full skylines before any range layout rebuilds
    // them; the per-bar "shows staff" counts for hideEmptyStaves (4.6b).
    void captureAfterFullLayout(System* system, const LayoutContext& ctx);

    // After a TIER-1 run: the bar list is refreshed, and ONLY THE RANGE'S slices and entries are
    // replaced. The other bars' slices are KEPT: a tier-1 run rebuilds the skylines for its
    // range only, so they could not be captured again from it.
    void refreshAfterRangeRun(System* system, const LayoutContext& ctx);

    // THE WAY BACK. A cheap check that fails during a Window run (a missing BarCache entry, a
    // bar-list stamp that does not match, an index entry without a bar, a spanner segment without
    // a system) calls invalidate(). IT ONLY SETS A FLAG and logs one defect line (counter
    // window.fallback); it never unwinds a layout. So:
    //  - each failing check CONTINUES WITH A DEFINED VALUE (the missing entry counts as "no
    //    contribution", the unknown bar is skipped), and the driver still re-attaches the tail
    //    before it returns, so the score is never left half built;
    //  - AFTER layoutScore has returned, the caller (Score::doLayoutRange; the marker there)
    //    sees the flag and runs a full layout in the same update, with the index dropped;
    //  - in paint or a hit test (LineViewIndex), a failed check means dropAll() and the flag;
    //    the query is answered from the rebuilt entries, and the next layout is a full one;
    //  - test builds assert at the failing check.
    void invalidate(const char* reason);
    bool isValid() const;

    // The changed area pending for the view: the UNION of the repaint rects of the Window runs
    // since the view was last told, or "unknown" as soon as one run was another tier. Several
    // layouts can run before one notification (NotationUndoStack::undoRedoToIndex), so the reader
    // TAKES AND CLEARS it (the senders of Notation::notationChanged; the markers there).
    void addChangedArea(const ChangedArea& run);
    void addUnknownChange();
    bool takeChangedArea(muse::RectF* area);    // false: unknown, repaint the whole view

    LineViewIndex& index();
    BarCache& barCache();

    // The result of the last run, kept here on the Score until the gates have read its counts
    // (the LayoutContext dies inside layoutScore).
    const ChangedArea& lastChange() const;
    ChangedArea& beginRun();

    // Counter window.memory (bytes: index entries, BarCache entries with their skyline slices,
    // the kept bar list), reported with the other counters.
    size_t memoryBytes() const;

private:
    std::vector<KeptBar> m_bars;
    std::vector<bool> m_staffShown;
    LineViewIndex m_index;
    BarCache m_barCache;
    ChangedArea m_lastChange;
    bool m_valid = false;
};
}
