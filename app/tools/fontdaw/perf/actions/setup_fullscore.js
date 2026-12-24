/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// Setup helper: open or close the full-score part as a tab (context 'fullscore': "open" | "closed";
// optional 'fullscore_title': a part of the row's accessible name). Opening goes through the Parts
// dialog with navigation (no command opens one named part); the row names are unverified, the script
// stops with the controls it found if it cannot choose. Closing a tab is NOT scriptable yet: the
// script says so (see perf_common.js, setFullScorePart).
var P = require("perf_common.js")

function main()
{
    api.testflow.setInterval(500)
    P.openScore()
    P.setFullScorePart(String(P.ctx("fullscore", "open")))
    api.log.info("fontdaw.perf.setup fullscore " + P.ctx("fullscore", "open") + ", tabs: " + P.tabIndexes().join(","))
}
