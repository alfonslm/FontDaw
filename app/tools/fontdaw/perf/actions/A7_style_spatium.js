/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// A7: change the style value "spatium" 5 times, each its own command (a full layout each).
// Values alternate around the file's own so the score does not grow without bound.
var P = require("perf_common.js")

function main()
{
    api.testflow.setInterval(500)
    P.prepare()
    var s = P.score()
    var base = Number(s.style.value("spatium"))
    var factors = [1.10, 0.90, 1.05, 0.95, 1.00]
    var reps = Math.min(P.ctxNumber("reps", 5), factors.length)

    for (var i = 0; i < reps; ++i) {
        P.measured("A7", function() {
            P.inCmd("perf spatium", function() { s.style.setValue("spatium", base * factors[i]) })
        })
    }
}
