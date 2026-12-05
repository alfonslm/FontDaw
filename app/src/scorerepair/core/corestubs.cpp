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

// The skeleton's bodies. Each function says which PR fills it (README.md, "PR order"); until then
// it does nothing and reports NotImplemented. Nothing calls them in the app yet.

#include "barcopy.h"
#include "partalignment.h"
#include "scorechecker.h"
#include "scorerepairs.h"

#include "engraving/dom/masterscore.h"

using namespace muse;
using namespace mu::engraving;
using namespace mu::scorerepair;

static Ret notYet()
{
    return make_ret(Ret::Code::NotImplemented);
}

// --- PR b: repairs --------------------------------------------------------------------------

Ret ScoreRepairs::removeDoubledNotes(MasterScore*, const Finding&, RepairOptionId) { return notYet(); }
// removeBarsFromPartOnly: scorerepairs.cpp (PR a)

std::unique_ptr<MasterScore> BarCopy::make(const Score*, staff_idx_t, staff_idx_t, int, int)
{
    // TODO(FontDaw FD-240 c)
    return nullptr;
}
