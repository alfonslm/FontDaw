/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// A6: rename the first instrument by typing 12 characters, one transaction per keystroke, as the
// instrument name field does. Score.setInstrumentName(part, tick 0, name) inside startCmd()/endCmd().
// Whether the real field commits per key through the same undo path is unverified.
var P = require("perf_common.js")
var engraving = require("MuseApi.Engraving")

function main()
{
    api.testflow.setInterval(500)
    P.prepare()
    var s = P.score()
    var part = s.parts[0]
    var typed = "FontDawBench"
    var zero = engraving.fraction(0, 1)

    for (var i = 1; i <= typed.length; ++i) {
        var name = typed.substring(0, i)
        P.measured("A6", function() {
            P.inCmd("perf rename", function() { s.setInstrumentName(part, zero, name) })
        })
    }
}
