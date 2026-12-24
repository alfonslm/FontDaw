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

// DRAFT - NOT BUILT YET (0.1.3 step 3; docs/fontdaw/design/fsharp-rewrite/02-boundary.md).
// Building and updating the layout model from the wire-format deltas the C++ exporter sends.

module FontDaw.Layout.LayoutModel

/// The model of a score with nothing in it (generation 0). A full build is a delta from it.
val empty: ScoreModel

/// Reads one delta (changed measure blocks, global records, removed blocks) and returns the next
/// generation. Blocks not in the delta are shared with `model`. Fails on a generation that is not
/// `model`'s plus one.
val applyDelta: model: ScoreModel -> delta: byte[] -> Result<ScoreModel, string>

/// The same hash as LayoutModelExporter::hashFromScratch, over a range of blocks.
val hashRange: model: ScoreModel -> firstMeasure: int32 -> count: int32 -> uint64
