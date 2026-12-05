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

#include "global/async/asyncable.h"
#include "global/modularity/ioc.h"
#include "rcommand/commandable.h"
#include "rcommand/icommanddispatcher.h"
#include "project/iprojectsession.h"

#include "../iscorerepaircontroller.h"
#include "../core/scorerepairtypes.h"

namespace mu::scorerepair {
//! The one hook point (README, "Contracts"; Fable's must 5). One per window (context).
//!
//! - **On opening:** reacts to projectSession()->projectChanged(). Ignores a null project and a
//!   newly created one. Waits until the notation page is open (as OpenProjectScenario::
//!   finishOpening does for its notifications), then runs ScoreChecker on the main thread, without
//!   layout. If something is found, shows the summary (panel 1), queued behind any other dialog
//!   (the open scenario's warnings, the "file is corrupted" question, MuseSounds notices). Never for
//!   a clean score. Nothing runs in the load.
//! - **Start review:** the backup copy first (BackupCopy::make); on failure panel 1b, nothing
//!   changed. Then the groups in order (design README, "The flow").
//! - **Each step** in its own transaction: masterNotation()->undoStack()->transaction(name, …);
//!   the finding re-checked (ScoreChecker::recheck) on reaching its page and just before its
//!   repair; the whole check again after any step that adds or removes bars and before "Review
//!   skipped". The wizard does not follow undo.
//! - **Modal** (owner, 2 December 2026): while the wizard is open the score cannot be edited; the
//!   repairs are undone after Done or Stop here with Edit ▸ Undo, one repair at a time.
//! - **Not now** (variant A), **per project:** close; about 3 minutes later, while the same project
//!   is still open, show the summary once more, not over another dialog and not during playback or
//!   recording (wait until they end). After a second Not now, wait for the next opening. The state
//!   is reset on projectChanged and the timer stopped when the project closes.
//! - **Tools ▸ Check score…** (CHECK_SCORE_COMMAND): the same, and "Nothing to repair" when clean.
//! - **Outside the GUI app** (converter, command line): the context does nothing, so after PR d no
//!   path repairs these findings without the user.
class ScoreRepairController : public IScoreRepairController, public muse::Contextable, public muse::rcommand::Commandable,
    public muse::async::Asyncable
{
    muse::ContextInject<muse::rcommand::ICommandDispatcher> dispatcher = { this };
    muse::ContextInject<mu::project::IProjectSession> projectSession = { this };

public:
    ScoreRepairController(const muse::modularity::ContextPtr& ctx)
        : muse::Contextable(ctx) {}

    void init();

    void onScoreOpened() override;
    void checkCurrentScore() override;

private:
    // TODO(FontDaw FD-240 c): openSummary(const Findings&), startReview(), notNow(), the 3-minute
    // timer, the wait for the notation page and for other dialogs to close, and the check that
    // nothing plays or records before re-asking.
    int m_notNowCount = 0;   // per project: reset on projectChanged
};
}
