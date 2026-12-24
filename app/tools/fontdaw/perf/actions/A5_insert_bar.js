/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// A5: insert a bar at bar 1, 10 times (everything after it moves): select bar 1 as a range, dispatch
// "command://notation/insert-measure" (insert one measure before the selection).
var P = require("perf_common.js")

function selectBar1()
{
    var s = P.score()
    var second = s.firstMeasure.nextMeasure
    if (!second || !s.selection.selectRange(0, second.tick.ticks, 0, s.nstaves)) {
        P.fail("could not select bar 1")
    }
    P.pause(100)
}

function main()
{
    api.testflow.setInterval(500)
    P.prepare()
    var reps = P.ctxNumber("reps", 10)
    for (var i = 0; i < reps; ++i) {
        selectBar1()
        P.measured("A5", function() { api.dispatcher.dispatch(P.INSERT_MEASURE) })
    }
}
