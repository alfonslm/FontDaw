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

#include <vector>

#include "msbasicpresetscategories.h"

namespace mu::playback {
// The sound menu of FontDaw's "FontDaw Tuned Drums" SoundFont (share/sound/FontDaw Tuned Drums.sf3):
// one chromatic preset per kick, tom and timpani, grouped by kind (FD-203). The bank and programs are
// fixed: scores store "FontDaw Tuned Drums\bank\program".
static const std::vector<MsBasicItem> FONTDAW_TUNED_DRUMS_CATEGORIES {
    MsBasicItem {
        /*title=*/ u"Kicks",
        /*subItems=*/ {
            MsBasicItem { muse::midi::Program(0,  0) },
            MsBasicItem { muse::midi::Program(0,  1) },
            MsBasicItem { muse::midi::Program(0,  2) },
            MsBasicItem { muse::midi::Program(0,  3) },
            MsBasicItem { muse::midi::Program(0,  4) },
        }
    },

    MsBasicItem {
        /*title=*/ u"Toms",
        /*subItems=*/ {
            MsBasicItem { muse::midi::Program(0,  32) },
            MsBasicItem { muse::midi::Program(0,  33) },
            MsBasicItem { muse::midi::Program(0,  34) },
            MsBasicItem { muse::midi::Program(0,  35) },
            MsBasicItem { muse::midi::Program(0,  36) },
            MsBasicItem { muse::midi::Program(0,  37) },
            MsBasicItem { muse::midi::Program(0,  38) },
            MsBasicItem { muse::midi::Program(0,  39) },
            MsBasicItem { muse::midi::Program(0,  40) },
            MsBasicItem { muse::midi::Program(0,  41) },
            MsBasicItem { muse::midi::Program(0,  42) },
            MsBasicItem { muse::midi::Program(0,  43) },
            MsBasicItem { muse::midi::Program(0,  44) },
            MsBasicItem { muse::midi::Program(0,  45) },
            MsBasicItem { muse::midi::Program(0,  46) },
            MsBasicItem { muse::midi::Program(0,  47) },
        }
    },

    MsBasicItem {
        /*title=*/ u"Timpani",
        /*subItems=*/ {
            MsBasicItem { muse::midi::Program(0,  96) },
            MsBasicItem { muse::midi::Program(0,  97) },
        }
    },
};
}
