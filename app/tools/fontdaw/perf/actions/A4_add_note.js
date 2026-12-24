/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Benchmark action scripts (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
 * Run by tools/fontdaw/perf_bench.py through the testflow module:
 *   fontdaw --test-case <this file> --test-case-context-value <json> --test-case-timeout <s>
 * with FONTDAW_PERF=1 and MUSE_TESTFLOW_FILES_PATH set to the score's folder.
 */

// A4: add a note at the end of the score (range layout from the end), then in bar 1 (range layout from
// the start), 10 each. Plug-in API cursor inside score.startCmd()/endCmd(): one transaction each.
// Marks carry the label "end" or "bar1"; the runner aggregates both under A4 and lists them apart in JSON.
var P = require("perf_common.js")

function addNoteAt(tick, pitch)
{
    var s = P.score()
    var cursor = s.newCursor()
    cursor.track = 0
    cursor.rewindToTick(tick)
    P.inCmd("perf add note", function() { cursor.addNote(pitch) })
}

function main()
{
    api.testflow.setInterval(500)
    P.prepare()
    var reps = P.ctxNumber("reps", 10)
    var s = P.score()
    var endTick = s.lastMeasure.tick.ticks
    var pitches = [60, 62, 64, 65, 67, 69, 71, 72, 71, 69]

    for (var i = 0; i < reps; ++i) {
        P.measured("A4", function() { addNoteAt(endTick, pitches[i % pitches.length]) }, "end")
    }
    for (var j = 0; j < reps; ++j) {
        P.measured("A4", function() { addNoteAt(0, pitches[j % pitches.length]) }, "bar1")
    }
}
