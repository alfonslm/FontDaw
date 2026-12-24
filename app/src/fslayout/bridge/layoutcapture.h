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

// DRAFT - NOT BUILT YET (0.1.3 step 2; docs/fontdaw/design/fsharp-rewrite/05-correctness.md,
// "Shadow mode"). Capture points in the classic C++ layout: a piece's inputs at its start and its
// outputs at its end, written in the wire format so the F# piece can run on exactly the same inputs
// (fdl_shadow_run) and the two outputs can be compared item by item. Test builds, and the debug
// option FONTDAW_LAYOUT_SHADOW=1, only: a release build compiles the capture calls away.

#pragma once

#include <cstdint>
#include <vector>

namespace mu::engraving {
class System;
}

namespace mu::fslayout {
class LayoutCapture
{
public:
    static bool isEnabled();

    // Horizontal spacing (step 2): called at the entry and exit of
    // HorizontalSpacing::computeSpacingForFullSystem (the marker there). The input holds the
    // system's measures and segments in order, each segment's shape per staff, ticks and kinds,
    // the style values spacing reads, and the arguments (stretch reduction, squeeze factor). The
    // output holds every segment's x and width, every measure's width, the returned system width.
    static void beginHorizontalSpacing(const engraving::System* system, double stretchReduction, double squeezeFactor,
                                       bool overrideMinMeasureWidth);
    static void endHorizontalSpacing(const engraving::System* system, double result);

    // The captured pairs of the current run, for the comparison tool and the tests.
    struct Capture {
        int32_t piece = 0;
        std::vector<uint8_t> input;
        std::vector<uint8_t> output;
    };
    static std::vector<Capture> takeCaptures();
};
}
