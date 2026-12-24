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

// DRAFT - NOT BUILT YET (0.1.3 step 3; docs/fontdaw/design/fsharp-rewrite/02-boundary.md,
// "The layout model"). The immutable layout model: everything layout reads, nothing it writes.
// Built from the C++ model by LayoutModelExporter and updated at every update(). Units are
// the same as the C++ model's (spatium-scaled points), so results can be compared one to one.
// Types only: the functions are declared in the .fsi files and written in their steps.

namespace FontDaw.Layout

/// An item of the C++ model: an index into the bridge's HandleTable. Never a pointer. Slots are
/// never reused while the model lives, so an ItemRef never names a different item later
/// (04-threading.md, "Generations").
[<Struct>]
type ItemRef = ItemRef of int32

/// A model generation of one score: +1 for every delta. A delta is sent at every
/// MasterScore::update() that changed something (inside an open transaction too, such as a drag),
/// and after undo, redo, rollback and load. One counter per score, never per range
/// (04-threading.md, "Generations").
[<Struct>]
type Generation = Generation of uint64

/// A rational time position or duration, as the C++ Fraction (numerator, denominator), reduced.
[<Struct>]
type Fraction = { Num: int32; Den: int32 }

[<Struct>]
type RectF = { X: float; Y: float; W: float; H: float }

/// One rectangle of an item's shape (the C++ ShapeElement): where it is and whose it is.
[<Struct>]
type ShapeElement = { Rect: RectF; Item: ItemRef; IgnoreForLayout: bool }

/// A shape: the rectangles of an item or of a segment on one staff. Arrays for speed in the
/// spacing and collision code (04-threading.md, "Allocation discipline").
type Shape = ShapeElement[]

type ViewMode =
    | LineView
    | PageView

/// A style value as layout reads it.
type StyleValue =
    | Spatium of float
    | Millimetre of float
    | Number of float
    | Integer of int32
    | Flag of bool
    | Point of x: float * y: float
    | Choice of int32
    | Text of string

/// Indexed by the C++ style id (Sid) as an integer: one array, no map lookups in hot code. Ids that
/// layout does not read hold their default and are never sent. Each piece declares the set of ids
/// it reads; a piece's cache entries are keyed by those values only, so a style change invalidates
/// only the pieces that read the changed ids (Fable delta check, notes).
type Style = { Values: StyleValue[]; SpatiumPx: float }

type StaffKind =
    | Pitched
    | Tablature of strings: int32
    | Percussion

type StaffInfo =
    { Index: int32
      Part: int32
      Kind: StaffKind
      Lines: int32
      LineDistance: float
      Mag: float
      Invisible: bool
      /// staves linked to this one (a tablature staff linked to a standard staff)
      LinkedTo: int32[] }

type PartInfo =
    { Index: int32
      Staves: int32[]
      /// the instrument name as measured text, long and short (02-boundary.md, "Measured text")
      LongName: MeasuredText option
      ShortName: MeasuredText option }

/// A text measured by the C++ text code when it entered the model: lines and fragments with their
/// boxes, relative to the text's own origin. Placing it is layout's job; measuring is not.
and MeasuredText = { Lines: MeasuredLine[]; Bbox: RectF }

and MeasuredLine = { Fragments: MeasuredFragment[]; Baseline: float }

and [<Struct>] MeasuredFragment = { Rect: RectF; FontIndex: int32 }

/// User properties that change layout, common to many kinds (offset, autoplace, visibility, size).
[<Struct>]
type Placement =
    { OffsetX: float
      OffsetY: float
      Autoplace: bool
      Visible: bool
      Small: bool }

type StemDirection =
    | Auto
    | Up
    | Down

type Note =
    { Ref: ItemRef
      Pitch: int32
      Tpc: int32
      Line: int32
      String: int32 option
      Fret: int32 option
      HeadGroup: int32
      HeadType: int32
      Mirror: int32
      /// user changes kept in the C++ model (02-boundary.md, "Editing reads layout"): offsets of
      /// the head, user-set accidental bracket, etc. as kind-specific values
      UserValues: int32[]
      Placement: Placement
      Accidental: (ItemRef * int32) option
      TieForward: ItemRef option }

type Chord =
    { Ref: ItemRef
      Track: int32
      Duration: Fraction
      Dots: int32
      Notes: Note[]
      StemDirection: StemDirection
      NoStem: bool
      /// the user's stem length change (C++: Stem user length), a model property, not layout output
      StemUserLength: float
      BeamMode: int32
      /// the beam this chord belongs to when the user set beam properties (positions, slope):
      /// those are model data (Spanner of kind beam); the rest of the beam is derived
      UserBeam: ItemRef option
      Cue: bool
      Grace: Chord[]
      Articulations: ItemRef[]
      Placement: Placement }

type Rest =
    { Ref: ItemRef
      Track: int32
      Duration: Fraction
      IsFullMeasure: bool
      Placement: Placement }

type ChordRest =
    | ChordItem of Chord
    | RestItem of Rest

/// Lyrics, dynamics, chord symbols, articulations, texts: anything anchored to a segment.
type Annotation =
    { Ref: ItemRef
      Kind: int32
      Track: int32
      Text: MeasuredText option
      /// lyrics: verse, syllabic, melisma end; others: kind-specific values
      Values: int32[]
      Placement: Placement }

type SegmentKind =
    | BeginBarLine
    | HeaderClef
    | KeySig
    | TimeSig
    | Clef
    | Breath
    | ChordRestSegment
    | EndBarLine
    | Other of int32

/// Positions inside a measure are relative to the measure's start (RelTick), so a block does not
/// change when bars are inserted or deleted before it (Fable check M1).
type Segment =
    { Ref: ItemRef
      Kind: SegmentKind
      RelTick: Fraction
      Ticks: Fraction
      /// per track (staff * 4 + voice): the chord, rest or other item at this segment
      ChordRests: ChordRest option[]
      Others: ItemRef[]
      Annotations: Annotation[]
      /// set only in shadow mode: the shapes the classic layout computed, per staff
      CapturedShapes: Shape[] option }

/// One measure on all staves. Position-independent: it holds no index and no absolute tick, so
/// inserting a bar at bar 1 adds one block and changes the order of ScoreModel.Blocks and the tick
/// table, and every other block stays the same object (Fable check M1). Its cache key is Hash plus
/// the block's EntryContext plus the style values the piece reads (04, "Incremental layout").
type MeasureBlock =
    { Ref: ItemRef
      Ticks: Fraction
      Stretch: float
      Irregular: bool
      RepeatStart: bool
      RepeatEnd: bool
      Break: int32
      Segments: Segment[]
      /// a hash of the block, for the incremental-vs-full check (05-correctness.md)
      Hash: uint64 }

/// What is in effect at a measure's start on one staff, from the measures before it: the clef, key
/// and time signature, the staff type, the transposition, and whether courtesy items are due. Not
/// part of the block (that would make blocks depend on their position); kept beside the blocks and
/// recomputed on every delta from the first changed block until it stops changing. Part of every
/// block cache key (Fable check S-b).
[<Struct>]
type StaffEntryContext =
    { Clef: int32
      Key: int32
      TimeSigNum: int32
      TimeSigDen: int32
      StaffType: int32
      TransposeChromatic: int32
      TransposeDiatonic: int32
      CourtesyDue: int32 }

type EntryContext = StaffEntryContext[] // per staff

/// Ties, slurs, hairpins, lines, voltas, ottavas, pedals, glissandi, and beams with user-set
/// properties: anchors into blocks (by item, so they survive bars inserted before them).
type Spanner =
    { Ref: ItemRef
      Kind: int32
      Track: int32
      Track2: int32
      /// anchors relative to a measure block, so the spanner does not change when bars are
      /// inserted before it
      StartMeasure: ItemRef
      StartRelTick: Fraction
      EndMeasure: ItemRef
      EndRelTick: Fraction
      StartItem: ItemRef option
      EndItem: ItemRef option
      Values: int32[]
      Placement: Placement }

/// One generation of the model of one score (main score or part). A delta copies the arrays of
/// references (a few hundred entries) and replaces the blocks it touched; every other block is the
/// same object as in the previous generation (LayoutModel.fsi).
type ScoreModel =
    { Generation: Generation
      ViewMode: ViewMode
      Style: Style
      Staves: StaffInfo[]
      Parts: PartInfo[]
      /// the measures in score order
      Blocks: MeasureBlock[]
      /// absolute start tick of each block, same order: recomputed from Ticks on every delta that
      /// adds, removes or resizes a measure (one pass over a few hundred numbers)
      StartTicks: Fraction[]
      /// what is in effect at each block's start, same order (StaffEntryContext)
      EntryContexts: EntryContext[]
      Spanners: Spanner[]
      Fonts: int32[] }
