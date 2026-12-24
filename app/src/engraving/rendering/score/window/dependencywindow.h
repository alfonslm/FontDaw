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

// DRAFT - NOT BUILT YET (the update window, step 4.5;
// docs/fontdaw/design/fsharp-rewrite/11-update-window.md).
//
// Which of the whole-score passes' items a window layout has to lay out again.
//
// THE BARS LAID OUT ARE EXACTLY TODAY'S RANGE (Fable check S6): the LayoutContext's start and end
// tick as Score::doLayoutRange sets them, including its widening over spanners, and widened by
// UpdateWindow over a whole run of multimeasure-rest bars. This class adds NO bars. It only
// limits the passes that run over the whole score today to the items that overlap that range:
//  - SystemLayout::collectSpannersToLayout ("in continuous view, this means we layout spanners
//    for the entire score. TODO: find way to optimize this");
//  - SystemLayout::doLayoutNoteSpannersLinear (every tie and note-anchored spanner from bar 1);
//  - SystemLayout::layoutLyrics (every lyrics dash and melisma line);
//  - the cross-staff slur scan at the end of layoutLinear.
// About 13 % of an edit beside the lyrics placement (TR-005).
//
// It depends on steps 4.6a and 4.7: an item that is no longer laid out must keep its segments in
// the system (no System::clear) and must be moved by the shift when its bars move.

#pragma once

#include <vector>

#include "types/fraction.h"

namespace mu::engraving {
class Chord;
class Spanner;
class System;
}

namespace mu::engraving::rendering::score {
class LayoutContext;

struct DependencyWindow {
    Fraction rangeStart;    // the run's range, unchanged
    Fraction rangeEnd;

    // Spanners of the spanner map that overlap the range (SpannerMap::findOverlapping with the
    // range, where the driver passes the system's first and last tick today).
    std::vector<Spanner*> spanners;

    // Lyrics dashes and melisma lines (Score::unmanagedSpanners) that overlap the range, with
    // today's test for a dash on the first note of a system.
    std::vector<Spanner*> lyricsLines;

    // Chords whose ties or note-anchored spanners start or end in the range: the chords of the
    // range's bars, and the chords outside them tied or connected to a note in them.
    std::vector<Chord*> chordsWithNoteSpanners;

    // Counter: window.deps (spanners, lyrics lines, chords, ms).
    static DependencyWindow build(const System* system, const LayoutContext& ctx);
};
}
