/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// A10: play for 60 s and, while it plays, do A3's pitch-up once every 2 s (GUI stalls; counters
// "gui.stall" and "playback.rebuild"). Start and stop are "command://playback/play-toggle".
// Audio underruns are NOT counted: the app logs no counter for them. The runner passes
// --audio-output-disabled false for this action; testflow's default is audio output disabled, in which
// case the transport may not advance.
var P = require("perf_common.js")

function main()
{
    api.testflow.setInterval(500)
    P.prepare()
    P.selectVisibleNote()
    var seconds = P.ctxNumber("seconds", 60)

    P.mark("A10", "begin")
    api.dispatcher.dispatch(P.PLAY_TOGGLE)
    for (var t = 0; t < seconds; t += 2) {
        P.pause(2000)
        api.dispatcher.dispatch(P.PITCH_UP)
    }
    api.dispatcher.dispatch(P.PLAY_TOGGLE)
    P.pause(300)
    P.mark("A10", "end")
}
