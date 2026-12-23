/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// A8: switch to the part that is a full score of all instruments, and back, 5 times (FD-214).
// How: the tabs of the notation view are navigation controls "NotationTab<i>" (section NotationView,
// panel NotationViewTabs); triggering one is a click on it. No command switches tabs. The full-score
// tab is found by trying each part tab: its curScore has as many staves as the main score. The part
// must be open as a tab (context fullscore "open", or a file saved with it open); otherwise the script
// logs "fontdaw.perf.skip A8" and ends. Marks: label "to-part" and "to-main".
var P = require("perf_common.js")

function main()
{
    api.testflow.setInterval(500)
    P.prepare()
    var staves = P.score().nstaves
    var tabs = P.tabIndexes()
    var fullTab = -1

    for (var t = 0; t < tabs.length && fullTab < 0; ++t) {
        if (tabs[t] === 0) {
            continue
        }
        P.goToTab(tabs[t])
        P.pause(1000)
        if (P.score().nstaves === staves) {
            fullTab = tabs[t]
        }
    }
    P.goToTab(0)
    P.pause(1000)

    if (fullTab < 0) {
        api.log.info("fontdaw.perf.skip A8 no open part tab with all " + staves + " staves (open it: context fullscore=open)")
        return
    }

    var reps = P.ctxNumber("reps", 5)
    for (var i = 0; i < reps; ++i) {
        P.measured("A8", function() { P.goToTab(fullTab) }, "to-part")
        P.measured("A8", function() { P.goToTab(0) }, "to-main")
    }
}
