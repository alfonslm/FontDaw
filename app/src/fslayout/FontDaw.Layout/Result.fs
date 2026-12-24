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

// DRAFT - NOT BUILT YET (0.1.3 steps 2 and 6; docs/fontdaw/design/fsharp-rewrite/02-boundary.md,
// "The layout result"). What layout produces: the values LayoutApply writes into the C++ model's
// ldata, and the generated items it creates. Types only.

namespace FontDaw.Layout

/// The layout data of one existing item (C++: EngravingItem::LayoutData).
[<Struct>]
type ItemLayout =
    { Item: ItemRef
      X: float
      Y: float
      Shape: Shape
      SkipDraw: bool
      Mag: float }

/// Items that exist only because of layout; LayoutApply creates, reuses or deletes them outside
/// undo (03-history.md, "Derived structure").
type GeneratedItem =
    | Stem of chord: ItemRef * x: float * y: float * length: float
    | Hook of chord: ItemRef * symbol: int32 * x: float * y: float
    | LedgerLines of chord: ItemRef * lines: (float * float * float)[]
    | BeamSegments of beam: ItemRef * segments: (float * float * float * float * int32)[]
    | SpannerSegment of spanner: ItemRef * index: int32 * points: float[]
    | MeasureNumber of measure: ItemRef * x: float * y: float
    | HeaderItem of staff: int32 * kind: int32 * x: float * shape: Shape
    | Other of kind: int32 * owner: ItemRef * values: float[]

/// The input of horizontal spacing for one system (step 2): in shadow mode captured from the
/// classic layout (Segment.CapturedShapes set); after the flip built by the F# pipeline.
type SpacingInput =
    { Style: Style
      Measures: MeasureBlock[]
      StretchReduction: float
      SqueezeFactor: float
      OverrideMinMeasureWidth: bool
      /// x where the first measure starts (after the system header)
      StartX: float }

/// A request for a layout run (C: fdl_layout_request).
type LayoutRequest =
    { FirstMeasure: int32
      MeasureCount: int32
      VisibleFirstMeasure: int32
      VisibleMeasureCount: int32
      ChunkMeasures: int32
      TimeBudgetNs: int64
      /// the edit's blocks, laid out first and handed over in a chunk of their own (10, "One edit")
      EditedBlocks: ItemRef[] }

/// Horizontal spacing of one system (step 2): what HorizontalSpacing::computeSpacingForFullSystem
/// writes today.
type SpacingResult =
    { SegmentX: (ItemRef * float * float)[] // segment, x in its measure, width
      MeasureWidth: (ItemRef * float)[]
      SystemWidth: float }

/// Staff distances of the system (line view: the one system), the vertical level of the cache
/// (Fable check S-a; C++: SystemLayout::layout2 via ScoreHorizontalViewLayout). A fold over the
/// per-block skyline maxima, so it is recomputed in the first phase whenever an edited block's
/// maxima change, and applied on its own: one y offset per staff.
type VerticalResult =
    { Generation: Generation
      StaffY: float[]
      /// the height of each lyrics line of the system, per staff and verse: like the staff
      /// distances a fold over per-block extremes, since a lyrics line sits at one height for the
      /// whole system (the profile of TR-005: about 15 % of an edit's layout time today)
      LyricsLineY: (int32 * int32 * float)[]
      /// the vertical level's own version (Fable round 3, S1): the newest generation of any change
      /// to a block's skyline maxima or to a style id the level reads. C++ applies a vertical result
      /// only if this is not older than the version it last applied, and it is valid only while no
      /// such change came after it.
      InputGeneration: Generation }

/// One chunk of whole measures, applied at once (04-threading.md). It carries only what changed
/// against the APPLIED BASELINE it was diffed against (04, "Who owns the baseline"): a measure whose
/// layout is unchanged appears in no chunk; a measure that only moved appears in MeasureX only.
type LayoutChunk =
    { Generation: Generation
      /// the chunk's own measures, as block refs in score order: a contiguous part of WindowBlocks
      /// (never measure indices, which an insert shifts; Fable round 4, S-2)
      Blocks: ItemRef[]
      /// the applied-baseline version this chunk was diffed against; C++ applies it only if the
      /// baseline of these measures is still at this version
      BaseVersion: uint64
      /// the dependency window this chunk's results read, AS BLOCK REFS in score order (not indices,
      /// which an insert shifts), and the newest generation of any input in it at the time of the
      /// run: a block's change, its entry context's change, a change to a style id the pieces read.
      /// Valid only while the window is still the same blocks in the same order and no input in it
      /// changed after that (Fable delta check M1a, round 3 S1)
      WindowBlocks: ItemRef[]
      WindowInputGeneration: Generation
      /// the cross-measure results' own version: the newest generation of any change to a spanner
      /// or cross-barline beam the chunk's results read
      CrossInputGeneration: Generation
      MeasureX: (ItemRef * float)[]
      /// ONLY THE ITEMS WHOSE LAYOUT DIFFERS from the applied baseline (10-architecture.md, "The limited
      /// update window"): moving one note up usually gives its head, stem, perhaps an accidental and
      /// its beam, not the bar. LayoutApply writes these and nothing else, and their old and new
      /// bounds are the area that is repainted.
      Items: ItemLayout[]
      Generated: GeneratedItem[]
      /// Items positioned in system coordinates that only MOVE with a shift or a change of staff
      /// distance, without being laid out again (beams, spanner segments after the edit; Fable check
      /// of the architecture, M6): LayoutApply moves them by MeasureX's change and Vertical's offsets.
      /// A spanner or beam that crosses the edit is in the dependency window and comes in Generated.
      Vertical: VerticalResult option
      /// per staff: skyline north and south, for staff distances and readers that need them
      Skylines: (int32 * float[] * float[])[] }
