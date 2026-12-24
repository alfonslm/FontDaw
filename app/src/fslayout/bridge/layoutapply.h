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

// DRAFT - NOT BUILT YET (0.1.3 step 6; docs/fontdaw/design/fsharp-rewrite/02-boundary.md,
// "The layout result, and how it reaches C++"; 04-threading.md, "Applying"). Writes a chunk of an
// F# layout result into the C++ model on the GUI thread: ldata of existing items (position,
// shape, skip-draw, mag) and the generated items (stems, hooks, beams, ledger lines, spanner
// segments, the system and its header, measure numbers; pages and breaks in step 8), created,
// reused or deleted OUTSIDE undo, since they are derived (03-history.md).
//
// Lifetime (Fable check S1, delta S-e): a generated item that layout no longer produces is
// RETIRED, not freed: detached from the score and kept until nothing refers to it (an undo
// command, the selection, an open edit). Retired items are freed when the undo stack is cleared or
// trimmed past the commands that hold them and they are not selected, and all of them when the
// score closes. Counter: fslayout.retired (held, freed). Never-reused HandleTable slots make a stale
// ItemRef harmless.

#pragma once

#include <cstdint>

namespace mu::engraving {
class Score;
}

namespace mu::fslayout {
class HandleTable;
struct ResultChunk; // bridge/layoutservice.h

class LayoutApply
{
public:
    // Applies one chunk if it is still valid (04-threading.md, "Who owns the baseline"):
    //  1. the score still has exactly the chunk's window blocks (by block ref) in the same order,
    //     and none of them changed after window_input_generation: a block's own change, a change of
    //     its entry context, or a change of a style id the pieces read, all of which raise the
    //     block's changed generation in the exporter;
    //  2. the applied baseline of the chunk's measures is still at its base_version (an applied
    //     shift raises it, so an older chunk cannot overwrite a newer MeasureX);
    //  3. no spanner or cross-barline beam it read changed after cross_input_generation;
    //  4. its vertical result, if any, is not older than the vertical version last applied and no
    //     vertical input changed after it.
    // Otherwise it drops the chunk and queues a ChunkReport "dropped" (its memo is still kept), and
    // the measures are laid out again.
    // After applying it queues a ChunkReport "applied"; the layout thread passes the reports to
    // fdl_result_applied / fdl_result_dropped with the next job: the only way the F# baseline
    // advances (10-architecture.md, "The baseline").
    //
    // WHAT AN APPLY TOUCHES (10, "The limited update window"; Fable check M1, M6):
    //  - only the items the chunk names: those whose layout differs from the applied baseline;
    //  - A SHIFT (MeasureX) moves the measures after the edit AND every item positioned in system
    //    coordinates that belongs to them: beams, spanner segments (classic layout's "fix beam
    //    positions" in collectLinearSystem does the same for beams). An item that crosses the edit
    //    is in the dependency window and is laid out again, not moved;
    //  - A VERTICAL CHANGE (the third kind of shift; Fable delta check S2): a staff distance or
    //    the height of a lyrics line changed inside the waited window. It moves the staves below
    //    (or that lyrics line) for the whole system and, likewise, the system-coordinate items of
    //    those staves; cross-staff items are laid out again.
    //  Counter: fslayout.shift (kind: sideways, staff distance, lyrics line; measures, system
    //  items moved, ms).
    //  - THE SPATIAL INDEX is updated for what changed, never rebuilt for the page
    //    (engraving's rendering/score/window/lineviewindex.h; Fable check M3).
    //  - It returns the area that changed (old and new bounds of the changed items; for a shift,
    //    the part of the system from the edit on that is in view), and the view repaints that
    //    area only.
    static bool applyChunk(engraving::Score* score, HandleTable& handles, const ResultChunk& chunk);

    // Applies queued chunks until `budgetNs` is used up (default 4 ms per frame); the rest wait
    // for the next turn of the event loop. Counters: fslayout.apply (ms, chunks, items).
    static void applyQueued(engraving::Score* score, int64_t budgetNs);
};
}
