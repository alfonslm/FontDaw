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

// DRAFT - NOT BUILT YET (the update window, step 4.1;
// docs/fontdaw/design/fsharp-rewrite/11-update-window.md, "The index's lifetime").
//
// The spatial index of line view. Today a page has one BSP tree over all its items (Page::items,
// dom/page.cpp). In line view the page is the whole score, every layout invalidates the tree, and
// the next paint or hit test rebuilds it for every item of the score (Page::doRebuildBspTree):
// 98 % of the repaint after an edit in the profile of TR-005. This index is kept per bar and
// UPDATED by the layout, so that cost follows the size of the edit.
//
// GUI thread only. It does not depend on the layout engine. Owned by the score's UpdateWindow
// (one per Score). Other view modes, and line view with the switch off, keep the page's BSP tree.
//
// LIFETIME (Fable check M6). The BSP tree is safe today because it is thrown away after every
// layout; an index that is kept holds raw pointers, so:
//  - Page::invalidateBspTree() in line view means dropAll(): every bar's entries and the system
//    list are dropped and rebuilt lazily, bar by bar, on the next query. EVERY EXISTING CALLER
//    stays correct with no change at its call site: Score::rebuildBspTree (setShowInvisible and
//    others, where collectForDrawing changes which items belong), SystemLockIndicator and
//    PageLockIndicator::setSelected, NotationInteraction. Only the line-view driver's own call
//    after a window layout is replaced by ChangedArea's reports.
//  - Spanner segments enter and leave a system only in System::add and System::remove (and
//    System::clear, which a window layout no longer calls): both tell the index (the markers in
//    system.cpp), because a removed spanner is no longer in the spanner map for anyone else to
//    find its segments.
//  - Items the driver deletes and recreates on every layout (the system lock indicators in
//    layoutSystemLockIndicators, the instrument names) are either left alone in a window layout
//    (when nothing they depend on changed) or reported one by one through ChangedArea.
//  - Score::elementDestroyed removes an item's entry if it still has one, through an O(1)
//    lookup (a set of the indexed items, or a bit on the item), since it is called for every
//    item destroyed; in test builds finding one there is an assertion (it should have been
//    reported), in release builds it is removed.
//  - A failed check in a query (an entry without a bar) means dropAll() and
//    UpdateWindow::invalidate: the query is answered from rebuilt entries.
//  - HORIZONTAL_FIXED uses the index too (it is the same one-system page); only the Window
//    tier is withheld from it.

#pragma once

#include <cstddef>
#include <vector>

namespace muse {
class PointF;
class RectF;
}

namespace mu::engraving {
class EngravingItem;
class Measure;
class System;
}

namespace mu::engraving::rendering::score {
class LineViewIndex
{
public:
    // The items whose shape touches the rect or the point, in the page's coordinates, as
    // Page::items returns them today (the caller sorts). Lookup:
    //  1. the bars whose entries can touch the rect: a binary search over the bars' x positions,
    //     which a sideways shift keeps valid without touching any entry. EACH BAR KEEPS THE
    //     EXTENT OF ITS ENTRIES (how far left and right of the bar its items reach), and the
    //     search starts from the first bar whose extent can touch the rect, so an item that
    //     reaches into later bars (a wide text, a lyric) is found from a rect over those bars;
    //  2. in each such bar, its entry list, built on first use after it was dropped. Entries are
    //     BAR-RELATIVE in x and STAFF-RELATIVE in y: the staff's y is read from the system at
    //     query time, so neither a sideways shift nor a change of staff distance touches them;
    //  3. the system's items that are not in a bar (below), by their x extent.
    std::vector<EngravingItem*> items(const muse::RectF& rect) const;
    std::vector<EngravingItem*> items(const muse::PointF& point) const;

    // ChangedArea::barLaidOut: the bar's entries are dropped and rebuilt on their next use.
    // Counter: window.index (bars rebuilt, items, ms).
    void barChanged(const Measure* bar);

    // ChangedArea::shiftedSideways: the bars from `first` on moved by dx. Bar entries need
    // nothing; the entries of system items that belong to those bars move with them.
    void shifted(const Measure* first, double dx);

    // ChangedArea::staffMoved: the staves from `firstStaff` down moved by dy. Bar entries need
    // nothing (staff-relative); system items of those staves move by dy.
    void staffMoved(size_t firstStaff, double dy);

    // ChangedArea::lyricsLineMoved: the entries of that verse's lyrics and lyrics lines move.
    void lyricsLineMoved(size_t staff, int verse, bool above, double dy);

    // Items positioned in system coordinates and not owned by one bar: spanner segments, beams
    // across barlines, the system header, brackets, staff lines, lock indicators. Kept in a list
    // ordered by x extent. Called by ChangedArea, and by System::add / System::remove for spanner
    // segments.
    void systemItemChanged(EngravingItem* item);
    void systemItemRemoved(EngravingItem* item);

    // Page::invalidateBspTree in line view, a full layout, a tier-1 run, the way back: every
    // entry is dropped; the index stays in use and rebuilds lazily per bar.
    void dropAll();

    // The score left line view or the switch is off: the index is released and the page's BSP
    // tree is used again.
    void release();

    size_t memoryBytes() const;

    // Test builds (the index gate, run under ASan): the index returns the same items as a freshly
    // built BSP tree of the page, for every cell of a grid over the score and a set of points on
    // items, after every step of the scripted sessions, deletes and undo/redo included.
    bool equalsRebuiltTree(const System* system) const;
};
}
