/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// A1: open the score, until it is shown (load + full layout + first frames).
// View mode and full-score part tab are applied AFTER the measured part, so they are those saved in
// the file for A1 (generate a page-view file with gen_benchmark_score.py --page-view for that column).
var P = require("perf_common.js")

function main()
{
    api.testflow.setInterval(500)
    P.mark("A1", "begin")
    P.openScore()
    P.mark("A1", "end")
    P.applySetup()
}
