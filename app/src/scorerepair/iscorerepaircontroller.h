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

#include "modularity/imoduleinterface.h"

namespace mu::scorerepair {
//! Runs the check when a score has been opened and opens the wizard when something is found;
//! the same from Tools ▸ Check score…. Owns the "Not now" behaviour (variant A: ask once more
//! about 3 minutes later while the score is open, then at the next opening).
class IScoreRepairController : MODULE_CONTEXT_INTERFACE
{
    INTERFACE_ID(IScoreRepairController)

public:
    virtual ~IScoreRepairController() = default;

    //! Called when a score has been opened and its page is shown. Silent for a clean score.
    virtual void onScoreOpened() = 0;

    //! Tools ▸ Check score…: always shows a result, also "Nothing to repair".
    virtual void checkCurrentScore() = 0;
};
}
