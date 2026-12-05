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

// FontDaw (FD-174, FD-233): the Draft view's sheets (owner, 1 December 2026).
//
// The Draft view draws each page as a faint sheet in the theme's colours on a canvas of a slightly
// different tone, with the canvas showing between pages, so it is clear where a page ends and that
// the next one is beside it (pages side by side) or below it (stacked, Preferences → Canvas). Where
// the content goes beyond the printed page (a system or frame taller or wider than the page,
// elements outside the margins), the sheet grows to cover it: the sheet is the union of the page's
// rectangle and the bounds of its content. The dashed margin line and the page number stay at the
// printed page's edge (fontdawviewsurface.h). Page view is unchanged.
//
// Used by NotationPainting (drawing, and the scroll range, which must include a grown sheet) and
// AbstractNotationPaintView (the canvas colour).

#pragma once

#include "draw/types/color.h"
#include "draw/types/geometry.h"

namespace mu::engraving {
class Page;
}

namespace mu::notation::fontdaw {
// Device pixels between a sheet's edge and its page's, on every side: keeps a gap of canvas
// between sheets even where pages touch (pages of a spread are 0.07 mm apart)
constexpr double DRAFT_SHEET_INSET_PX = 3.0;

// Millimetres of sheet past content that goes beyond the page, on the sides it does
constexpr double DRAFT_SHEET_GROWTH_PAD_MM = 3.0;

// The sheet of a page, in page coordinates, before the inset. It scans every element of the page
// (Page::tbbox, which skips elements that do not print, so invisible items never grow a sheet):
// NotationPainting keeps the result for each page until the next layout, and the drawing and the
// scroll range (INotationPainting::draftContentRect) read it from there. the page's rectangle, grown on each
// side where its printable content (engraving::Page::tbbox) goes beyond it, to the content plus
// DRAFT_SHEET_GROWTH_PAD_MM
muse::RectF draftSheetRect(const engraving::Page* page);

// The canvas around the sheets: halfway between the page colour of the theme (the sheet) and the
// canvas background colour of the theme, so the sheets read as a slightly different tone
muse::Color draftCanvasColor(const muse::Color& sheet, const muse::Color& background);
}
