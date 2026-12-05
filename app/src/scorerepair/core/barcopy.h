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

#pragma once

#include <memory>

#include "engraving/types/types.h"

namespace mu::engraving {
class MasterScore;
class Score;
}

namespace mu::scorerepair {
//! The temporary copy behind the read-only before and after views (panel 5) and the scrollers
//! (panels 2 and 5b): a score shown nowhere else, holding the staves of one instrument and a range
//! of bars, in the original's style. Nothing in it is linked to the real score. Editing the copy,
//! Reset and "My edit" come in a later version (design README, "The editable copy").
//!
//! TODO(FontDaw FD-240 c, must 8): the mechanism per finding kind, decided before c. Copy and
//! paste's staff XML (Paste::pasteStaff) carries no measure elements and no multimeasure rests, and
//! loses the staff type in effect, so it cannot show the staff-type findings at all:
//! - **changes on rests, duplicated changes:** no notation copy; words, plus scrolling the real
//!   score to the bar and marking it (a "before" painted from the real score's own bars is an
//!   option). Notation previews for these kinds are possibly deferred from 0.1.2 (owner to decide);
//! - **doubled notes, extra bars, out-of-step parts:** the paste copy works if the staff type, the
//!   instrument and the drum set are copied into the temporary score explicitly first.
class BarCopy
{
public:
    //! bars are 0-based and inclusive, in `source`'s own numbering.
    static std::unique_ptr<mu::engraving::MasterScore> make(const mu::engraving::Score* source,
                                                            mu::engraving::staff_idx_t firstStaff,
                                                            mu::engraving::staff_idx_t lastStaff,
                                                            int firstBar, int lastBar);
};
}
