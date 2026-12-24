/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// Setup helper: switch the main score to line view or page view (context 'view': "line" | "page"),
// after opening the score. The runner's other scripts do this themselves through perf_common.js;
// this one is for trying it alone.
var P = require("perf_common.js")

function main()
{
    api.testflow.setInterval(500)
    P.openScore()
    P.setView(String(P.ctx("view", "line")))
    api.log.info("fontdaw.perf.setup view " + P.ctx("view", "line"))
}
