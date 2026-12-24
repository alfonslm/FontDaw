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

// DRAFT - NOT BUILT YET (the update window, step 4.8;
// docs/fontdaw/design/fsharp-rewrite/11-update-window.md; FD-249). What is drawn while a note is
// dragged up or down, in place of a layout on every mouse move. Owner's rule (4 December 2026):
// only the dragged notehead moves, its stem stays attached to the beam where the beam is, and the
// beam and everything else follow on the drop.
//
// THE MODEL DOES NOT CHANGE DURING THE DRAG (Fable check S2): the preview holds the staff line
// under the pointer; the drop applies one pitch change. So there is no time in which the model
// and the layout disagree, a stray update() during the drag lays out nothing new, and the note
// is never drawn twice. (Today Note::verticalDrag sets the pitch on every move and Note::endDrag
// records the undo.)
//
// COVERED: one note of a chord on a pitched staff, dragged up or down. NOT COVERED, and keeping
// today's per-move update until each is listed in FD-249: several notes at once; tied notes (the
// chain spans bars); tablature; drum staves; a sideways drag; edit mode. A cancelled drag removes
// the preview and changes nothing.
//
// It is drawn by NotationInteraction::paint with the other overlays (shadow note, anchor lines,
// grips), over the score as laid out before the drag; the dragged note's own items are not
// painted by the score while the preview is shown.

#pragma once

#include <vector>

#include "draw/types/geometry.h"

namespace muse::draw {
class Painter;
}

namespace mu::engraving {
class Note;
}

namespace mu::notation {
class DragPreview
{
public:
    // startDrag: remembers, from the layout as it is, the note's head symbol and size, its
    // chord's stem (x, the end that meets the beam or the flag, direction), whether the chord is
    // beamed, the staff's line distance and the range of lines without ledger lines.
    void begin(const engraving::Note* note);

    // Each mouse move: the staff line the pointer falls on (worked out as Note::verticalDrag does
    // today), without touching the model or layout. Returns the area that needs repainting (old
    // and new head, stem and ledger lines), for scheduleRedraw(rect).
    muse::RectF moveTo(int line);

    // The pitch that line means for this note (clef, key, the accidental rules of verticalDrag):
    // applied once on the drop, and used to play the note while dragging. The audition must go
    // through playback's playNotes with explicit note values (a NoteValList built from this
    // pitch), because today's trigger and playElements read the pitch from the model, which does
    // not change during the drag. The status bar's text for the selection also reads the model,
    // so it shows the old pitch until the drop (FD-249's flow says so).
    int pitchForLine(int line) const;

    // The notehead at its new line; the stem from the head to the beam's existing position (to
    // its normal length when the chord has no beam, keeping its direction during the drag);
    // ledger lines as the new line needs; the note's own accidental if FD-249's open question is
    // answered with yes. The beam, other notes' accidentals and the spacing are not touched.
    void paint(muse::draw::Painter* painter) const;

    // endDrag: the preview goes in the same frame in which the drop's layout is applied.
    void end();

    bool isActive() const;

    // The check of this rule (11-update-window.md, "Gates"): after the drop, the layout equals
    // the layout of the same pitch change made with the keyboard (the default method), so the
    // hand-written rule cannot drift from the full rules.
};
}
