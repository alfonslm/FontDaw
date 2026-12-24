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

#include "rcommand/commandtypes.h"

#include "../inotation_fwd.h"

namespace mu::notation {
//! Benchmark test hook (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md, action A2).
//! A note drag cannot be scripted through the testflow or plug-in APIs, so this command does what a
//! mouse drag does through INotationInteraction: startDrag, 10 moves of 0.5 spatium further up
//! (one pitch step each), endDrag, the way NotationViewInputController does it for a note.
//!
//! Registered only when FONTDAW_PERF=1 (NotationActionController::init), directly with the command
//! dispatcher and with no CommandInfo and no command state: so it is in no menu, toolbar, shortcut,
//! palette or MCP listing, and only a script that knows the name can dispatch it.
inline static const muse::rcommand::Command PERF_DRAG_NOTE_COMMAND("command://notation/fontdaw-perf-drag-note");

//! Drags the single selected note (or the first note of the selection) 10 steps up; logs and returns
//! if there is none. Timers: "drag.move" per move, "drag.total" for the whole drag.
void perfDragSelectedNote(const INotationInteractionPtr& interaction);
}
