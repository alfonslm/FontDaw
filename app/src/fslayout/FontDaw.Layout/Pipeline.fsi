// SPDX-License-Identifier: GPL-3.0-only
//
// FontDaw
// The notation-first DAW
//
// Copyright (C) 2026 FontDaw contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 3 as
// published by the Free Software Foundation.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

// DRAFT - NOT BUILT YET (0.1.3 steps 5-8; docs/fontdaw/design/fsharp-rewrite/06-steps.md).
// The layout pipeline: the pieces of step 5 in order, run on one model generation. Pure: it reads
// the model and returns chunks; it writes nothing and keeps no state between runs.

module FontDaw.Layout.Pipeline

/// What is kept between generations of one score (04-threading.md, "Incremental layout"):
/// - MEMO CACHES, keyed by content: per block, its local layout and natural width, keyed by the
///   block's Hash, its EntryContext and the values of the style ids the piece reads; per system, the
///   cross-measure results and the vertical level keyed by their inputs. A memo entry is correct
///   whoever computed it, so entries from any run may be kept.
/// - THE APPLIED BASELINE: per measure, the result C++ has actually applied, with a version counter.
///   Chunks are diffed against it.
/// - WITHIN A BLOCK the local layout is built from small steps, each cached by its inputs
///   (10-architecture.md, "The limited update window"): per staff of the block first; and, where
///   step 5's measurements ask for it, per chord and per beam group. An edit of one note then
///   recomputes that staff's steps whose inputs changed and takes the rest from the memo.
/// Immutable. ONE WRITER AND ONE THREAD (Fable delta check M1a; 10-architecture.md, departure D2):
/// every run and every commit happens on the layout thread, the only thread that enters the
/// library. `commitApplied`, `commitDropped` and `forgetApplied` are called from the GUI thread's
/// posted reports, in order, before the next run of the model starts. A run reads the committed
/// state as it was when the run started and changes nothing; its new memo entries travel with its
/// result.
[<Sealed>]
type LayoutState

/// The memo entries one run computed, handed back to commitApplied with the chunk.
[<Sealed>]
type LayoutMemo

/// The outcome of one run: the chunks of the measures it finished, its memo entries (handed back in
/// commitApplied or commitDropped), and whether it covered everything asked.
type LayoutRun =
    { Chunks: LayoutChunk[]
      Memo: LayoutMemo
      Completed: bool }

val emptyState: LayoutState

/// C++ reported that `chunk` was applied: its measures' baseline becomes the chunk's result (and
/// their baseline version goes up; a chunk that only shifted measures raises their version too), and
/// the run's memo entries are merged in. Layout thread, on the GUI thread's report.
val commitApplied: state: LayoutState -> chunk: LayoutChunk -> memo: LayoutMemo -> LayoutState

/// C++ reported that `chunk` was dropped: the baseline does not change, but the run's memo entries
/// ARE merged (they are keyed by their inputs, so they are correct), so the next run does not
/// repeat the work and background progress cannot starve (Fable round 3, S2). Layout thread.
val commitDropped: state: LayoutState -> memo: LayoutMemo -> LayoutState

/// Memo eviction (Fable round 3, S4), run inside commitApplied and commitDropped: per block, only
/// the entries whose key matches the block as it is in `model` and the one before it (so an undo
/// finds its layout) are kept; per system, the current and the previous cross-measure and vertical
/// entries; beyond that, least recently used entries go first once the memo of all models passes
/// its byte budget (initially 256 MiB, inside the heap limit). Counter: fslayout.memo (entries,
/// bytes, evicted).
val evict: state: LayoutState -> model: ScoreModel -> LayoutState

/// Forgets the applied baseline (not the memo caches): a classic layout ran on the same score
/// (export, switchToPageMode, a fall-back), so the next run's chunks cover every measure.
val forgetApplied: state: LayoutState -> LayoutState

/// Lays out `request` on `model`, reading `state` (the committed state at the run's start) for memo
/// entries and the baseline, visible measures first, in chunks of whole measures that carry only
/// changes against the baseline. Calls `isCancelled` between the staves of a measure. Stops early at a measure boundary when `request.TimeBudgetNs` is used up, or when cancelled;
/// in both cases it RETURNS WHAT IT FINISHED (whole measures, and the memo entries computed so far),
/// with `Completed = false`, so a cancelled background job's work is kept (Fable round 3, S2).
val layout:
    state: LayoutState -> model: ScoreModel -> request: LayoutRequest -> isCancelled: (unit -> bool) -> LayoutRun


/// The same layout from an empty state: the reference for the incremental gate (05-correctness.md).
val layoutFromScratch: model: ScoreModel -> request: LayoutRequest -> LayoutChunk[]

/// Shadow mode (step 2 on): runs one piece on captured inputs, for the comparison tool.
val runPiece: piece: int32 -> capturedInput: byte[] -> Result<byte[], string>
