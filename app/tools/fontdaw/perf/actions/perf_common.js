/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw - Copyright (C) 2026 FontDaw contributors
 *
 * Shared helpers of the benchmark action scripts (0.1.3 step 0,
 * docs/fontdaw/design/fsharp-rewrite/01-benchmark.md, "The scripted actions").
 *
 * Context (--test-case-context-value, JSON; read with api.context.globalVal):
 *   score       file name of the score, found in MUSE_TESTFLOW_FILES_PATH (required)
 *   view        "line" | "page": the view mode set before the action (default: as saved in the file)
 *   fullscore   "open" | "closed": the full-score part as a tab (default: as saved in the file)
 *   reps        repetitions of the measured part (default: the number in the table)
 *   settle      ms to wait after an edit so that the paint frames it causes fall inside the marks (300)
 *   screens     A9: number of "next screen" steps (default 300)
 *   seconds     A10: how long to play (default 60)
 *
 * Log lines: api.log.info("fontdaw.perf.mark <ID> begin|end [label]"). The counter lines
 * ("fontdaw.perf <counter> <ms> <detail>") between a begin and an end belong to that repetition.
 */

var engraving = require("MuseApi.Engraving")

var PITCH_UP = "command://notation/change-pitch/up"
var UNDO = "command://notation/undo"
var INSERT_MEASURE = "command://notation/insert-measure"
var DRAG_NOTE = "command://notation/fontdaw-perf-drag-note" // C++ hook, only with FONTDAW_PERF=1
var VIEW_MODE_LINE = "command://notation/view/mode-continuous"
var VIEW_MODE_PAGE = "command://notation/view/mode-page"
var NEXT_SCREEN = "command://notation/view/next-screen"
var TOP_OF_FIRST_PAGE = "command://notation/view/top-of-first-page"
var BOTTOM_OF_LAST_PAGE = "command://notation/view/bottom-of-last-page"
var OPEN_PARTS = "command://notation/open-parts"
var PLAY_TOGGLE = "command://playback/play-toggle"

var OPEN_TIMEOUT_MSEC = 600000

function ctx(key, def)
{
    var v = api.context.globalVal(key)
    if (v === undefined || v === null || v === "") {
        return def
    }
    return v
}

function ctxNumber(key, def)
{
    var n = Number(ctx(key, def))
    return isNaN(n) ? def : n
}

function mark(id, what, label)
{
    api.log.info("fontdaw.perf.mark " + id + " " + what + (label ? " " + label : ""))
}

function pause(msec)
{
    api.testflow.sleep(msec)
}

function settle()
{
    pause(ctxNumber("settle", 300))
}

//! NOTE One measured repetition: begin mark, the work, time for the frames it causes, end mark
function measured(id, work, label)
{
    mark(id, "begin", label)
    work()
    settle()
    mark(id, "end", label)
}

function fail(msg)
{
    api.log.error("fontdaw.perf.fail " + msg)
    api.testflow.fatal(msg)
}

function score()
{
    return engraving.curScore
}

//! NOTE The score is open and has bars (the notation is created and laid out)
function isScoreShown()
{
    var s = engraving.curScore
    return s !== null && s !== undefined && s.nmeasures > 0
}

function openScore()
{
    var name = ctx("score", "")
    if (name === "") {
        fail("context value 'score' is missing")
    }

    if (!api.testflow.openProject(name)) {
        fail("score not found in MUSE_TESTFLOW_FILES_PATH: " + name)
    }

    for (var t = 0; t < OPEN_TIMEOUT_MSEC && !isScoreShown(); t += 200) {
        pause(200)
    }
    if (!isScoreShown()) {
        fail("the score did not open within " + (OPEN_TIMEOUT_MSEC / 1000) + " s")
    }

    pause(1500) // the first frames
}

//! NOTE Setup helper 1: the view mode of the main score
function setView(mode)
{
    if (mode === "line") {
        api.dispatcher.dispatch(VIEW_MODE_LINE)
    } else if (mode === "page") {
        api.dispatcher.dispatch(VIEW_MODE_PAGE)
    } else {
        return
    }
    pause(2000) // a full layout in the new mode and the first frames
}

//! NOTE The tabs of the notation view: the numbers i of the controls "NotationTab<i>"
function tabIndexes()
{
    var controls = api.navigation.controls("NotationView", "NotationViewTabs")
    var list = []
    for (var i = 0; i < controls.length; ++i) {
        var m = /^NotationTab(\d+)$/.exec(controls[i].name)
        if (m) {
            list.push(parseInt(m[1]))
        }
    }
    return list
}

function goToTab(index)
{
    return api.navigation.triggerControl("NotationView", "NotationViewTabs", "NotationTab" + index, 5000)
}

//! NOTE Setup helper 2: the full-score part as a tab, open or closed.
//! There is no command that opens one named part: it goes through the Parts dialog (navigation).
//! The dialog's list controls have no known names: the script walks the list with "down" and takes the
//! row whose accessible name is the one in context value 'fullscore_title' (default: contains
//! "Full" or "Score" and is not the first row), see openFullScorePart(). If that fails, it stops
//! with an error that lists the controls found, so the names can be put in.
function setFullScorePart(state)
{
    var open = tabIndexes().length > 1
    if (state === "open" && !open) {
        openFullScorePart()
    } else if (state === "closed" && open) {
        // MISSING: no command or navigation name is known that closes a tab (the close button is a
        // child of NotationTab<i>; the tab's context menu has the item). Say so, and go on.
        api.log.warn("fontdaw.perf.setup the file opened with " + (tabIndexes().length - 1)
                     + " part tab(s) and there is no scripted way to close them; the 'closed' column is not valid")
    }
}

function openFullScorePart()
{
    api.dispatcher.dispatch(OPEN_PARTS)
    pause(2000)
    var section = api.navigation.activeSection()
    var panels = api.navigation.panels(section)
    var names = []
    for (var i = 0; i < panels.length; ++i) {
        names.push(panels[i].name)
    }
    var wanted = String(ctx("fullscore_title", ""))
    var found = false
    // the list panel is the one with the most controls
    var listPanel = ""
    var most = 0
    for (var p = 0; p < panels.length; ++p) {
        var n = api.navigation.controls(section, panels[p].name).length
        if (n > most) {
            most = n
            listPanel = panels[p].name
        }
    }
    if (listPanel !== "") {
        var controls = api.navigation.controls(section, listPanel)
        for (var c = 0; c < controls.length; ++c) {
            var name = controls[c].name
            var hit = wanted !== "" ? name.indexOf(wanted) >= 0 : (c > 0 && /full|score/i.test(name))
            if (hit) {
                api.navigation.goToControl(section, listPanel, c, 5000)
                api.navigation.trigger() // selects the row
                found = true
                break
            }
        }
    }
    if (!found) {
        fail("Parts dialog: no row for the full-score part. Panels: " + names.join(", ")
             + "; list panel: " + listPanel + ". Pass context 'fullscore_title' with the row's name.")
    }
    // "Open selected" button
    if (!api.navigation.triggerControl(section, "ButtonBox", "Open selected", 5000)) {
        fail("Parts dialog: button 'Open selected' not found")
    }
    pause(2000)
}

//! NOTE open + view + full-score part, the state the action starts from
function prepare()
{
    openScore()
    applySetup()
}

function applySetup()
{
    setView(String(ctx("view", "")))
    setFullScorePart(String(ctx("fullscore", "")))
    pause(1000)
}

//! NOTE First note of the first pitched, non-tablature, non-percussion staff, from bar `barIndex`
//! (0 = bar 1) on. Null if there is none.
function findPitchedNote(barIndex)
{
    var s = score()
    var m = s.firstMeasure
    for (var i = 0; i < barIndex && m.nextMeasure; ++i) {
        m = m.nextMeasure
    }

    var cursor = s.newCursor()
    for (var st = 0; st < s.nstaves; ++st) {
        var part = s.staves[st].part
        if (!part.hasPitchedStaff || part.hasTabStaff || part.hasDrumStaff) {
            continue
        }
        cursor.track = st * 4
        cursor.rewindToTick(m.tick.ticks)
        for (var k = 0; k < 64 && cursor.segment; ++k) {
            var el = cursor.element
            if (el && el.type === engraving.Element.CHORD && el.notes.length > 0) {
                return el.notes[0]
            }
            if (!cursor.next()) {
                break
            }
        }
    }
    return null
}

//! NOTE Selects one note in the area that is visible when the score is opened (the first bars)
function selectVisibleNote()
{
    var note = findPitchedNote(Number(ctx("bar", 2)))
    if (!note) {
        fail("no pitched note found in the first bars")
    }
    if (!score().selection.select(note)) {
        fail("could not select the note")
    }
    pause(100)
    return note
}

//! NOTE One edit in its own transaction, as the plug-in API does it
function inCmd(label, edit)
{
    var s = score()
    s.startCmd(label)
    edit()
    s.endCmd()
}

module.exports = {
    PITCH_UP: PITCH_UP,
    UNDO: UNDO,
    INSERT_MEASURE: INSERT_MEASURE,
    DRAG_NOTE: DRAG_NOTE,
    NEXT_SCREEN: NEXT_SCREEN,
    TOP_OF_FIRST_PAGE: TOP_OF_FIRST_PAGE,
    BOTTOM_OF_LAST_PAGE: BOTTOM_OF_LAST_PAGE,
    PLAY_TOGGLE: PLAY_TOGGLE,
    VIEW_MODE_LINE: VIEW_MODE_LINE,
    VIEW_MODE_PAGE: VIEW_MODE_PAGE,
    ctx: ctx,
    ctxNumber: ctxNumber,
    mark: mark,
    pause: pause,
    settle: settle,
    measured: measured,
    fail: fail,
    score: score,
    openScore: openScore,
    applySetup: applySetup,
    prepare: prepare,
    setView: setView,
    setFullScorePart: setFullScorePart,
    tabIndexes: tabIndexes,
    goToTab: goToTab,
    findPitchedNote: findPitchedNote,
    selectVisibleNote: selectVisibleNote,
    inCmd: inCmd
}
