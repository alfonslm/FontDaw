/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// A3: pitch up on one note (keyboard), 10 times. The note stays selected (the action keeps the selection).
var P = require("perf_common.js")

function main()
{
    api.testflow.setInterval(500)
    P.prepare()
    P.selectVisibleNote()
    var reps = P.ctxNumber("reps", 10)
    for (var i = 0; i < reps; ++i) {
        P.measured("A3", function() { api.dispatcher.dispatch(P.PITCH_UP) })
    }
}
