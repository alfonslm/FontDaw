/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// A9: scroll from the start to the end of the score (painting only): "next screen" steps, then
// "bottom of last page". The view has no position getter, so the number of steps is fixed (context
// 'screens', default 300; the view clamps at the end: extra steps are cheap repaints of the last screen).
var P = require("perf_common.js")

function main()
{
    api.testflow.setInterval(500)
    P.prepare()
    var screens = P.ctxNumber("screens", 300)
    api.dispatcher.dispatch(P.TOP_OF_FIRST_PAGE)
    P.pause(500)

    P.mark("A9", "begin")
    for (var i = 0; i < screens; ++i) {
        api.dispatcher.dispatch(P.NEXT_SCREEN)
        P.pause(30)
    }
    api.dispatcher.dispatch(P.BOTTOM_OF_LAST_PAGE)
    P.settle()
    P.mark("A9", "end")
}
