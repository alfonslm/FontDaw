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

// FontDaw (FD-174): drawing the Draft view's margin line. The view modes and their rules:
// ../fontdawviewmodes.h.

#pragma once

#include "draw/types/color.h"
#include "draw/types/geometry.h"

#include "../fontdawviewmodes.h"

namespace muse::draw {
class Painter;
}

namespace mu::notation::fontdaw {
// The colour of the margin line and its page number: about 30 % of the notation colour mixed into
// the surface colour, so it follows the theme and the user's colours without a setting of its own.
muse::Color pageEndColor(const muse::Color& surface, const muse::Color& notation);

// Draws the margin line of one page in the Draft view, in page coordinates, after the page's
// surface fill and before the notation. Everything is drawn inside pageRect, so the next page's
// sheet never covers it: a dashed hairline (one device pixel at every zoom) along the right and
// bottom edges, and the page number (as the score displays it, with its page-number offset) in the bottom-right corner at a
// fixed screen size. insetPx moves the line that many device pixels inwards, to the edge of the
// Draft view's sheet (fontdawdraftsheets.h).
void paintPageEnds(muse::draw::Painter* painter, const muse::RectF& pageRect, int pageNumber, const muse::Color& color,
                   double insetPx = 0.0);
}
