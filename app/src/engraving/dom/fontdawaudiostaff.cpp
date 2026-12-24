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

#include "fontdawaudiostaff.h"

#include "../editing/editstaff.h"

#include "factory.h"
#include "stafftype.h"

namespace mu::engraving {
void applyAudioStaffSettings(Score* score, Part* part)
{
    if (!score || !isAudioPart(part)) {
        return;
    }

    // Only settings MuseScore already has and saves (07-first-step.md, section 2)
    StaffType staffType = *StaffType::preset(StaffTypes::STANDARD);
    staffType.setGenClef(false);
    staffType.setGenKeysig(false);
    staffType.setGenTimesig(false);
    staffType.setInvisible(true);

    for (Staff* staff : part->staves()) {
        score->undo(new ChangeStaffType(staff, staffType));
        staff->undoChangeProperty(Pid::HIDE_WHEN_EMPTY, AutoOnOff::OFF); // until S3 hides it where no clip sounds

        // The rests present now. For a new score the part is made before its measures exist, and
        // rests added later are not drawn anyway (isHiddenOnAudioStaff).
        const track_idx_t firstTrack = staff->idx() * VOICES;
        for (Segment* s = score->firstSegment(SegmentType::ChordRest); s; s = s->next1(SegmentType::ChordRest)) {
            for (voice_idx_t v = 0; v < VOICES; ++v) {
                EngravingItem* item = s->element(firstTrack + v);
                if (item && item->isRest() && item->visible()) {
                    item->undoChangeProperty(Pid::VISIBLE, false);
                }
            }
        }
    }
}
}
