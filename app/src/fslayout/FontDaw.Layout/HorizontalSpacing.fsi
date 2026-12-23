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

// DRAFT - NOT BUILT YET (0.1.3 step 2; docs/fontdaw/design/fsharp-rewrite/06-steps.md, step 2).
// Horizontal spacing in F#: the first real piece, gated in shadow mode against the C++
// HorizontalSpacing (src/engraving/rendering/score/horizontalspacing.cpp). Function names follow
// the C++ ones so the two stay side by side; the C++ name is in each comment.

module FontDaw.Layout.HorizontalSpacing

/// C++: HorizontalSpacing::computeSpacingForFullSystem. Spaces the segments of every measure of
/// one system and returns their positions, the measure widths and the system width.
val computeSpacingForFullSystem: input: SpacingInput -> SpacingResult

/// C++: HorizontalSpacing::minHorizontalDistance(const Shape&, const Shape&, double, double).
/// The smallest distance at which shape `second` can follow shape `first`.
val minHorizontalDistance: first: Shape -> second: Shape -> spatium: float -> squeezeFactor: float -> float

/// C++: HorizontalSpacing::squeezeSystemToFit and justifySystem (page view, step 8).
val justifySystem: result: SpacingResult -> currentWidth: float -> targetWidth: float -> SpacingResult

/// FD-223 (step 7): the minimum gap between lyrics words, applied when the new style setting is
/// on; with it off the result equals the classic layout's (05-correctness.md, "Changes on purpose").
val applyLyricsMinimumGap: input: SpacingInput -> result: SpacingResult -> SpacingResult
