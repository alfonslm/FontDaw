/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// A2: one note drag, 10 mouse moves (FD-167's case). The drag is done by the C++ test hook
// "command://notation/fontdaw-perf-drag-note" (src/notation/internal/perfdragaction.cpp), registered
// only when FONTDAW_PERF=1: no testflow or plug-in API can move the mouse over the score. Each rep
// is undone after the end mark so the pitch does not run away.
var P = require("perf_common.js")

function main()
{
    api.testflow.setInterval(500)
    P.prepare()
    var reps = P.ctxNumber("reps", 10)
    for (var i = 0; i < reps; ++i) {
        P.selectVisibleNote()
        P.measured("A2", function() { api.dispatcher.dispatch(P.DRAG_NOTE) })
        api.dispatcher.dispatch(P.UNDO)
        P.pause(500)
    }
}
