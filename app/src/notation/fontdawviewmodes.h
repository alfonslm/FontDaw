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

// FontDaw (FD-174): what each view mode looks like on screen.
//
// The view modes (owner, 1 December 2026):
//   PAGE   "Page view": the paper view. Hard white pages with edges and gaps on the canvas
//          background, always paper colours, never inverted (soft proofing comes later).
//   FLOAT  "Draft view" (upstream called the entry "Floating"): the printed layout (laid out as
//          PAGE, page and line breaks as printed) drawn without page edges on one surface in the
//          app's theme, with a dashed margin line at the right and bottom edge of every page and
//          the page number in the corner. Upstream's reflow mode (LayoutMode::FLOAT in engraving)
//          is no longer reachable from the app; engraving keeps it unchanged.
//   LINE, SYSTEM, HORIZONTAL_FIXED  the Continuous views: unchanged, themed.
// Every view but PAGE follows the app's theme: the lightness inversion in the dark theme
// (fontdawlightnessinversion.h). Nothing here runs in print or export.
//
// The view a score opens in is set in NotationProject (src/project/internal/notationproject.cpp,
// "FontDaw (FD-174)"), not here.

#pragma once

#include "types/viewmode.h"

namespace mu::notation::fontdaw {
// The layout mode the score is laid out in for a view mode: FLOAT lays out as PAGE, every other
// mode as itself. NotationPainting::setViewMode passes this to Score::setLayoutMode.
inline engraving::LayoutMode layoutModeForView(ViewMode viewMode)
{
    return viewMode == ViewMode::FLOAT ? engraving::LayoutMode::PAGE : viewMode;
}

// The view mode shown to the user (status bar, command checked state, saved view state) for the
// score's layout mode and the Draft view flag NotationPainting keeps: FLOAT when the layout is
// PAGE and the flag is set, otherwise the layout mode itself.
inline ViewMode viewModeFor(engraving::LayoutMode layoutMode, bool draftView)
{
    return (draftView && layoutMode == engraving::LayoutMode::PAGE) ? ViewMode::FLOAT : layoutMode;
}

// True for the view modes that show pages (PAGE and FLOAT): page navigation, "Move measures",
// the navigator's page numbers. Replaces upstream's checks "viewMode() == ViewMode::PAGE".
inline bool isPagedViewMode(ViewMode viewMode)
{
    return viewMode == ViewMode::PAGE || viewMode == ViewMode::FLOAT;
}

// Whether a view draws the score inverted on screen: false for PAGE (always paper), otherwise the
// user's setting (INotationConfiguration::shouldInvertScore(), which follows the theme when "only
// invert in dark theme" is on; both default to on in FontDaw).
inline bool viewInvertsScore(ViewMode viewMode, bool shouldInvertScore)
{
    return viewMode != ViewMode::PAGE && shouldInvertScore;
}
}
