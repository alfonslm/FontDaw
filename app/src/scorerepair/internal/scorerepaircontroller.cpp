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

#include "scorerepaircontroller.h"

#include "../scorerepaircommands.h"

using namespace muse;
using namespace mu::scorerepair;

void ScoreRepairController::init()
{
    dispatcher()->onRequest(this, CHECK_SCORE_COMMAND, [this]() {
        checkCurrentScore();
        return muse::make_ok();
    });

    // TODO(FontDaw FD-240 c): projectSession()->projectChanged().onNotify(this, [this]() { onScoreOpened(); })
    // once the summary dialog exists; until then the load repair of #489/#490 stays (PR order in
    // README.md, step d comes with step c).
}

void ScoreRepairController::onScoreOpened()
{
    // TODO(FontDaw FD-240 c): ScoreChecker::check(masterScore); if not empty, open the summary.
}

void ScoreRepairController::checkCurrentScore()
{
    // TODO(FontDaw FD-240 c): as onScoreOpened(), and say "Nothing to repair" for a clean score.
}
