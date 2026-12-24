#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# FontDaw - Copyright (C) 2026 FontDaw contributors
"""Benchmark runner (0.1.3 step 0, docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).

Starts a RELEASE build of FontDaw under Xvfb (with a PulseAudio null sink) once per combination of
action, view mode and full-score part state. Each run executes one testflow script of
tools/fontdaw/perf/actions/ with FONTDAW_PERF=1, collects the "fontdaw.perf" log lines, groups the
counter lines by the begin/end marks the script logs, and writes the baseline table.

  tools/fontdaw/perf_bench.py --app build.release/src/app/fontdaw --score bench-line-open.mscz \
      [--score-closed bench-line-closed.mscz] [--score-page bench-page-open.mscz] \
      [--score-page-closed bench-page-closed.mscz] [--actions A1,A3] [--view line,page] \
      [--fullscore-part closed,open] [--runs 1] [--out-json r.json] [--out-md r.md]
  tools/fontdaw/perf_bench.py --self-test

The part tabs that are open come from the file, not from a script (there is no scripted way to close
a tab): each combination of view and full-score part state needs its own file, made with
gen_benchmark_score.py (see the design document, "Step 0 as built"):
  --score              line view, full-score part open     (--part-tabs production)
  --score-closed       line view, full-score part closed   (--part-tabs production-but-full)
  --score-page         page view, full-score part open     (--part-tabs production --page-view)
  --score-page-closed  page view, full-score part closed   (--part-tabs production-but-full --page-view)
A combination whose file is not given is skipped (the table says which option it needs). The scripts
get no `fullscore` context value, so they use the part tabs as saved.

Log lines (src/fslayout/perf/layouttimers.cpp):
  fontdaw.perf <counter> <ms> <detail>        one per timer, written with LOGI()
  fontdaw.perf.mark <ID> begin|end [label]    written by the scripts (perf_common.js)
In a release GUI run LOGI() goes to stdout (ConsoleLogDest, with ANSI colours) and to the file
<user-data-dir>/AppData/logs/<App>_<date>.log; the runner reads stdout and stderr, and the log file
only when the console had no fontdaw.perf line at all.

Python 3 standard library only.
"""

import argparse
import atexit
import glob
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from datetime import date

HERE = os.path.dirname(os.path.abspath(__file__))
ACTIONS_DIR = os.path.join(HERE, "perf", "actions")

ACTION_SCRIPTS = {
    "A1": "A1_open.js",
    "A2": "A2_drag_note.js",
    "A3": "A3_pitch_up.js",
    "A4": "A4_add_note.js",
    "A5": "A5_insert_bar.js",
    "A6": "A6_rename_instrument.js",
    "A7": "A7_style_spatium.js",
    "A8": "A8_switch_part.js",
    "A9": "A9_scroll.js",
    "A10": "A10_play_and_edit.js",
}
ALL_ACTIONS = list(ACTION_SCRIPTS)

ACTION_TITLES = {
    "A1": "open the score",
    "A2": "note drag, 10 moves",
    "A3": "pitch up (x10)",
    "A4": "add a note, end / bar 1",
    "A5": "insert a bar at bar 1",
    "A6": "rename an instrument (12 keys)",
    "A7": "style value spatium",
    "A8": "full-score part tab and back",
    "A9": "scroll start to end",
    "A10": "play 60 s + pitch up every 2 s",
}

# Seconds the script may run, including the application start (--test-case-timeout)
ACTION_TIMEOUT = {"A1": 1800, "A10": 600}
DEFAULT_TIMEOUT = 1200

ANSI = re.compile(r"\x1b\[[0-9;]*m")
RE_MARK = re.compile(r"fontdaw\.perf\.mark (\S+) (begin|end)(?: (.*))?$")
RE_COUNTER = re.compile(r"fontdaw\.perf (\S+) (\d+(?:\.\d+)?)(?: (.*))?$")
# detail of layout.range / layout.part: "[<part> ]ticks A..B of TOTAL[ all] mode M"
RE_RANGE = re.compile(r"ticks (-?\d+)\.\.(-?\d+) of (\d+)( all)? mode (\d+)")
RE_NOTE = re.compile(r"fontdaw\.perf\.(skip|fail|setup) (.*)$")


# ---------------------------------------------------------------------------------------------
# Parsing and aggregation
# ---------------------------------------------------------------------------------------------

RE_QUOTED = re.compile(r'"(fontdaw\.perf[^"]*)"\s*$')


def clean(line):
    # api.log.info() writes the script's text in quotes with a trailing space: unquote it
    line = ANSI.sub("", line).rstrip()
    return RE_QUOTED.sub(r"\1", line)


def parse_log(lines):
    """Groups the counter lines by the marks.

    Returns (windows, notes): windows is a list of dicts {id, label, counters: [(name, ms, detail)]},
    one per begin/end pair in log order; notes are the skip/fail/setup lines.
    Counter lines outside a pair are dropped (opening, setup, shutdown). Nested or unmatched marks:
    a begin of the same ID while one is open closes the open one as it is; an end without begin is
    ignored.
    """
    windows = []
    notes = []
    open_windows = {}
    for raw in lines:
        line = clean(raw)
        if "fontdaw.perf" not in line:
            continue
        m = RE_MARK.search(line)
        if m:
            wid, what, label = m.group(1), m.group(2), (m.group(3) or "").strip()
            if what == "begin":
                if wid in open_windows:
                    windows.append(open_windows.pop(wid))
                open_windows[wid] = {"id": wid, "label": label, "counters": []}
            else:
                w = open_windows.pop(wid, None)
                if w is not None:
                    windows.append(w)
            continue
        m = RE_NOTE.search(line)
        if m:
            notes.append("%s %s" % (m.group(1), m.group(2).strip()))
            continue
        m = RE_COUNTER.search(line)
        if m and open_windows:
            counter = (m.group(1), float(m.group(2)), (m.group(3) or "").strip())
            for w in open_windows.values():
                w["counters"].append(counter)
    windows.extend(open_windows.values())  # a begin without end (the run was cut off): keep what it has
    return windows, notes


def median(values):
    return statistics.median(values) if values else None


def worst(values):
    return max(values) if values else None


def is_full_range(detail):
    """True if a layout.range/layout.part detail says the whole score was laid out."""
    m = RE_RANGE.search(detail)
    if not m:
        return False
    if m.group(4):
        return True
    start, end, total = int(m.group(1)), int(m.group(2)), int(m.group(3))
    return start <= 0 and end >= total


def window_gui_ms(counters):
    """GUI time of one repetition: transaction.end and drag.move (each contains its layout; a drag
    move lays out without a transaction) or, without either, the layout lines, plus the paint
    frames."""
    txn = sum(ms for n, ms, _ in counters if n in ("transaction.end", "drag.move"))
    layout = sum(ms for n, ms, _ in counters if n in ("layout.range", "layout.part"))
    paint = sum(ms for n, ms, _ in counters if n == "paint.frame")
    return (txn if txn > 0 else layout) + paint


def aggregate(windows):
    """Statistics of a list of windows (all of one action, over all runs)."""
    counters = [c for w in windows for c in w["counters"]]
    txn = [ms for n, ms, _ in counters if n == "transaction.end"]
    layout = [ms for n, ms, _ in counters if n in ("layout.range", "layout.part")]
    paint = [ms for n, ms, _ in counters if n == "paint.frame"]
    stalls = sum(1 for n, _, _ in counters if n == "gui.stall")
    stall_ms = sum(ms for n, ms, _ in counters if n == "gui.stall")
    ranges = [d for n, _, d in counters if n == "layout.range"]
    full = sum(1 for d in ranges if is_full_range(d))

    per_window = [window_gui_ms(w["counters"]) for w in windows]
    if len(windows) == 1 and len(txn) > 1:
        # one long window (A10): the edits inside it are what counts
        gui = txn
    else:
        gui = per_window

    drag = [ms for n, ms, _ in counters if n == "drag.move"]  # a drag move lays out without a transaction
    outer = sum(txn) + sum(drag)
    denom = (outer if outer > 0 else sum(layout)) + sum(paint)
    share = (sum(layout) / denom) if denom > 0 and layout else None

    return {
        "repetitions": len(windows),
        "transaction_end": {"n": len(txn), "median_ms": median(txn), "worst_ms": worst(txn)},
        "layout": {"n": len(layout), "median_ms": median(layout), "worst_ms": worst(layout)},
        "paint_frame": {"n": len(paint), "median_ms": median(paint), "worst_ms": worst(paint)},
        "gui_time": {"median_ms": median(gui), "worst_ms": worst(gui)},
        "gui_stalls": stalls,
        "gui_stall_ms": stall_ms,
        "layout_share": share,
        "layout_range_lines": len(ranges),
        "layout_range_full_fraction": (full / len(ranges)) if ranges else None,
    }


def aggregate_by_label(windows):
    labels = sorted({w["label"] for w in windows if w["label"]})
    return {lab: aggregate([w for w in windows if w["label"] == lab]) for lab in labels}


# ---------------------------------------------------------------------------------------------
# Running the app
# ---------------------------------------------------------------------------------------------

class Environment:
    """Xvfb and a PulseAudio null sink, started the way tools/fontdaw/app_export_check.sh does (not on macOS)."""

    def __init__(self):
        self.xvfb = None
        self.started_pulse = False
        self.warnings = []
        atexit.register(self.close)

    def start(self):
        if sys.platform == "darwin":
            return  # the Mac has a display and an audio device: run the app directly
        if not os.environ.get("DISPLAY"):
            n = 99
            while os.path.exists("/tmp/.X11-unix/X%d" % n) or os.path.exists("/tmp/.X%d-lock" % n):
                n += 1
            self.xvfb = subprocess.Popen(["Xvfb", ":%d" % n, "-screen", "0", "1280x800x24"],
                                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            os.environ["DISPLAY"] = ":%d" % n
            for _ in range(50):
                if os.path.exists("/tmp/.X11-unix/X%d" % n):
                    break
                time.sleep(0.1)
            else:
                raise SystemExit("perf_bench: Xvfb did not start on :%d" % n)
        os.environ.setdefault("LANG", "C.UTF-8")
        if shutil.which("pactl"):
            if not self.has_sink():
                if subprocess.call(["pulseaudio", "--check"], stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL) != 0:
                    if subprocess.call(["pulseaudio", "--start", "--exit-idle-time=-1"],
                                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) == 0:
                        self.started_pulse = True
                subprocess.call(["pactl", "load-module", "module-null-sink", "sink_name=null"],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if not self.has_sink():
                self.warnings.append("no audio sink: A10 (playback) is not meaningful")
        else:
            self.warnings.append("pactl not found: no null sink, A10 (playback) is not meaningful")

    @staticmethod
    def has_sink():
        try:
            out = subprocess.run(["pactl", "list", "short", "sinks"], capture_output=True, text=True,
                                 timeout=10).stdout
        except (OSError, subprocess.TimeoutExpired):
            return False
        return bool(out.strip())

    def close(self):
        if self.xvfb is not None:
            self.xvfb.terminate()
            self.xvfb = None
        if self.started_pulse:
            subprocess.call(["pulseaudio", "--kill"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            self.started_pulse = False


def score_file(args, view, part):
    """The file that carries the combination (view, full-score part state), or (None, option) if it
    was not given. Pure: no files are touched."""
    table = {("line", "open"): ("--score", args.score),
             ("line", "closed"): ("--score-closed", args.score_closed),
             ("page", "open"): ("--score-page", args.score_page),
             ("page", "closed"): ("--score-page-closed", args.score_page_closed)}
    option, path = table[(view, part)]
    return (path, option) if path else (None, option)


def run_once(app, score, action, view, fullscore, keep_logs, tag=None, hw_gl=False):
    """One app run. Returns a dict: lines, exit code, timed out, seconds, source of the lines."""
    script = os.path.join(ACTIONS_DIR, ACTION_SCRIPTS[action])
    timeout = ACTION_TIMEOUT.get(action, DEFAULT_TIMEOUT)
    userdata = tempfile.mkdtemp(prefix="fontdaw_perf_")
    # The app autosaves next to the score: work on a copy in the run's temp dir
    files_dir = os.path.join(userdata, "files")
    os.makedirs(files_dir)
    shutil.copy2(score, files_dir)
    context = {"score": os.path.basename(score)}
    if view:
        context["view"] = view
    if fullscore:
        context["fullscore"] = fullscore

    env = dict(os.environ)
    env["FONTDAW_PERF"] = "1"
    env["MUSE_TESTFLOW_FILES_PATH"] = files_dir
    env["MUSE_TESTFLOW_SCRIPTS_PATH"] = ACTIONS_DIR
    if sys.platform != "darwin" and not hw_gl:
        env["LIBGL_ALWAYS_SOFTWARE"] = "1"  # the cloud session has no GPU; --hw-gl leaves it alone

    cmd = [app, "--user-data-dir", userdata, "--test-case", script,
           "--test-case-context-value", json.dumps(context),
           "--test-case-timeout", str(timeout)]
    if action == "A10":
        cmd += ["--audio-output-disabled", "false"]  # testflow turns the output off by default

    started = time.time()
    timed_out = False
    try:
        proc = subprocess.run(cmd, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, timeout=timeout + 120)
        output, code = proc.stdout.decode("utf-8", "replace"), proc.returncode
    except subprocess.TimeoutExpired as e:
        timed_out = True
        output = (e.stdout or b"").decode("utf-8", "replace")
        code = None
    seconds = time.time() - started

    lines = output.splitlines()
    source = "console"
    if not any("fontdaw.perf" in ln for ln in lines):
        # the console had none: the log file may (the console destination can be off in other run modes)
        file_lines = []
        for path in sorted(glob.glob(os.path.join(userdata, "AppData", "logs", "*.log"))):
            with open(path, encoding="utf-8", errors="replace") as f:
                file_lines.extend(f.read().splitlines())
        if any("fontdaw.perf" in ln for ln in file_lines):
            lines, source = file_lines, "log file"
        else:
            source = "none"

    if keep_logs:
        os.makedirs(keep_logs, exist_ok=True)
        name = "%s_%s_%s.log" % (action, view or "asis", tag or fullscore or "asis")
        with open(os.path.join(keep_logs, name), "w", encoding="utf-8") as f:
            f.write("\n".join(lines))

    shutil.rmtree(userdata, ignore_errors=True)
    return {"lines": lines, "exit_code": code, "timed_out": timed_out, "seconds": round(seconds, 1),
            "source": source, "command": cmd}


# ---------------------------------------------------------------------------------------------
# Output
# ---------------------------------------------------------------------------------------------

def fmt_ms(v):
    if v is None:
        return "-"
    return "%.1f" % v if v < 10 else "%.0f" % v


def cell(entry):
    if entry is None:
        return "not run"
    if entry.get("skipped"):
        return "skipped (%s)" % entry["skipped"]
    if entry["repetitions"] == 0:
        why = "; ".join(entry.get("notes", [])[:1]) or (
            "timed out" if entry.get("timed_out") else "exit %s" % entry.get("exit_code"))
        return "n/a (%s)" % why
    gui = entry["gui_time"]
    text = "%s / %s" % (fmt_ms(gui["median_ms"]), fmt_ms(gui["worst_ms"]))
    if entry["layout_share"] is not None:
        text += ", %d%% layout" % round(entry["layout_share"] * 100)
    if entry["gui_stalls"]:
        text += ", %d stalls, %s ms stalled" % (entry["gui_stalls"], fmt_ms(entry.get("gui_stall_ms", 0)))
    full = entry["layout_range_full_fraction"]
    if full is not None and full > 0:
        text += ", %d%% full" % round(full * 100)
    return text


def combo_name(view, fullscore):
    v = {"line": "Line view", "page": "Page view"}.get(view, "View as saved")
    f = {"open": "full-score part open", "closed": "closed"}.get(fullscore, "part tab as saved")
    return "%s, %s" % (v, f)


def render_markdown(result):
    combos = result["combinations"]
    out = []
    out.append("Baseline of `%s`, score file(s) `%s`, %s. Cell: median / worst GUI time of one repetition (ms), "
               "layout share, GUI stalls over 50 ms with the total time stalled, share of range layouts that cover the whole score."
               % (os.path.basename(result["app"]), result["score"], result["date"]))
    out.append("")
    head = "| Action | " + " | ".join(combo_name(c["view"], c["fullscore"]) for c in combos) + " |"
    out.append(head)
    out.append("|---|" + "---|" * len(combos))
    for action in result["actions"]:
        row = ["%s %s" % (action, ACTION_TITLES.get(action, ""))]
        for c in combos:
            row.append(cell(c["results"].get(action)).replace("|", "\\|"))
        out.append("| " + " | ".join(row) + " |")
    out.append("")
    out.append("GUI time of a repetition = `transaction.end` and `drag.move` (each contains its layout; "
               "without either, the layout lines) + `paint.frame` lines between the script's begin and end marks. Layout share "
               "= `layout.range` + `layout.part` time over that sum. The view mode and the part "
               "tabs are the ones saved in each file (no script closes a tab); a combination without its file is skipped. Audio underruns are not "
               "counted (the app logs no counter for them).")
    if result["warnings"]:
        out.append("")
        for w in result["warnings"]:
            out.append("- %s" % w)
    return "\n".join(out) + "\n"


# ---------------------------------------------------------------------------------------------
# Self-test
# ---------------------------------------------------------------------------------------------

SAMPLE_LOG = """\
\x1b[1;32m12:00:00.001 | INFO  | main | Api | fontdaw.perf layout.range 900.000 ticks 0..777600 of 777600 all mode 1\x1b[0m
12:00:01.000 | INFO  | main | Api | fontdaw.perf.mark A3 begin
12:00:01.010 | INFO  | main | Api | fontdaw.perf layout.range 10.000 ticks 480..960 of 777600 mode 1
12:00:01.011 | INFO  | main | Api | fontdaw.perf layout.part 4.000 Violin ticks 480..960 of 777600 mode 0
12:00:01.012 | INFO  | main | Api | fontdaw.perf transaction.layout 14.500
12:00:01.020 | INFO  | main | Api | fontdaw.perf transaction.end 20.000
12:00:01.030 | INFO  | main | Api | fontdaw.perf paint.frame 5.000
12:00:01.300 | INFO  | main | Api | fontdaw.perf.mark A3 end
12:00:02.000 | INFO  | main | Api | fontdaw.perf.mark A3 begin
12:00:02.010 | INFO  | main | Api | fontdaw.perf layout.range 100.000 ticks 0..777600 of 777600 all mode 1
12:00:02.020 | INFO  | main | Api | fontdaw.perf transaction.end 120.000
12:00:02.030 | INFO  | main | Api | fontdaw.perf paint.frame 15.000
12:00:02.031 | INFO  | main | Api | fontdaw.perf gui.stall.begin during transaction.end
12:00:02.150 | INFO  | main | Api | fontdaw.perf gui.stall 120 ms
12:00:02.300 | INFO  | main | Api | fontdaw.perf.mark A3 end
12:00:02.400 | INFO  | main | Api | fontdaw.perf transaction.end 999.000
12:00:03.000 | INFO  | main | Api | fontdaw.perf.mark A4 begin end
12:00:03.010 | INFO  | main | Api | fontdaw.perf layout.range 6.000 ticks 770000..777600 of 777600 mode 1
12:00:03.020 | INFO  | main | Api | fontdaw.perf transaction.end 8.000
12:00:03.300 | INFO  | main | Api | fontdaw.perf.mark A4 end end
12:00:04.000 | INFO  | main | Api | fontdaw.perf.skip A8 no open part tab
"""


def self_test():
    windows, notes = parse_log(SAMPLE_LOG.splitlines())
    assert [w["id"] for w in windows] == ["A3", "A3", "A4"], windows
    assert notes == ["skip A8 no open part tab"], notes
    # the layout line before the first mark and the transaction after the second window are dropped
    assert all(c[1] != 900.0 and c[1] != 999.0 for w in windows for c in w["counters"])

    a3 = aggregate([w for w in windows if w["id"] == "A3"])
    assert a3["repetitions"] == 2
    assert a3["transaction_end"] == {"n": 2, "median_ms": 70.0, "worst_ms": 120.0}, a3["transaction_end"]
    assert a3["layout"] == {"n": 3, "median_ms": 10.0, "worst_ms": 100.0}, a3["layout"]
    assert a3["paint_frame"] == {"n": 2, "median_ms": 10.0, "worst_ms": 15.0}
    assert a3["gui_stalls"] == 1  # the ".begin" line is not counted
    assert a3["gui_stall_ms"] == 120.0, a3["gui_stall_ms"]
    # layout.range lines: 2 (one partial, one all); the layout.part line is not counted in the fraction
    assert a3["layout_range_lines"] == 2 and a3["layout_range_full_fraction"] == 0.5
    # per-repetition GUI time: 20+5 = 25 and 120+15 = 135
    assert a3["gui_time"] == {"median_ms": 80.0, "worst_ms": 135.0}, a3["gui_time"]
    # layout share: (10+4+100) / (140 + 20) = 0.7125
    assert abs(a3["layout_share"] - 114.0 / 160.0) < 1e-9, a3["layout_share"]

    a4 = aggregate([w for w in windows if w["id"] == "A4"])
    assert a4["layout_range_full_fraction"] == 0.0
    assert set(aggregate_by_label([w for w in windows if w["id"] == "A4"])) == {"end"}

    assert is_full_range("ticks 0..100 of 100 mode 1")          # covers the whole score without " all"
    assert is_full_range("Part ticks 5..9 of 100 all mode 0")
    assert not is_full_range("ticks 480..960 of 777600 mode 1")
    assert not is_full_range("")

    text = cell(a3)
    assert text.startswith("80 / 135, 71% layout, 1 stalls, 120 ms stalled, 50% full"), text
    assert cell({"repetitions": 0, "notes": ["skip A8 no open part tab"]}) == "n/a (skip A8 no open part tab)"

    md = render_markdown({"app": "fontdaw", "score": "s.mscz", "date": "2026-12-03", "actions": ["A3"],
                          "warnings": [], "combinations": [
                              {"view": "line", "fullscore": "closed", "results": {"A3": a3}}]})
    assert "| A3 pitch up (x10) | 80 / 135" in md, md
    a = argparse.Namespace(score="l.mscz", score_closed="lc.mscz", score_page="p.mscz", score_page_closed=None)
    assert score_file(a, "line", "open") == ("l.mscz", "--score")
    assert score_file(a, "line", "closed") == ("lc.mscz", "--score-closed")
    assert score_file(a, "page", "open") == ("p.mscz", "--score-page")
    assert score_file(a, "page", "closed") == (None, "--score-page-closed")
    md = render_markdown({"app": "fontdaw", "score": "s.mscz", "date": "2026-12-03", "actions": ["A3"],
                          "warnings": [], "combinations": [
                              {"view": "page", "fullscore": "closed",
                               "results": {"A3": {"skipped": "needs --score-page-closed", "repetitions": 0}}}]})
    assert "skipped (needs --score-page-closed)" in md, md
    w, n = parse_log(['14:57:20.768 | INFO  | main_thread     | Api             | "fontdaw.perf.mark A3 begin" ',
                      "14:57:21.608 | INFO  | main_thread | ScopedTimer::~ScopedTimer | fontdaw.perf transaction.end 840.5 ",
                      '14:57:21.700 | INFO  | main_thread     | Api             | "fontdaw.perf.mark A3 end" ',
                      '14:57:21.800 | INFO  | main_thread     | Api             | "fontdaw.perf.skip A8 no open part tab" '])
    assert len(w) == 1 and w[0]["counters"] == [("transaction.end", 840.5, "")], w
    assert n == ["skip A8 no open part tab"], n
    print("perf_bench self-test: ok")


# ---------------------------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------------------------

def split_list(text, allowed, what):
    items = [t.strip() for t in text.split(",") if t.strip()]
    for t in items:
        if t not in allowed:
            raise SystemExit("perf_bench: unknown %s '%s' (allowed: %s)" % (what, t, ", ".join(allowed)))
    return items


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--app", help="a RELEASE build of fontdaw")
    ap.add_argument("--score", help="the benchmark score (.mscz)")
    ap.add_argument("--score-closed", help="the score in line view with the full-score part tab closed "
                                           "(generate with --part-tabs production-but-full)")
    ap.add_argument("--score-page", help="the score in page view, full-score part open "
                                         "(--part-tabs production --page-view)")
    ap.add_argument("--score-page-closed", help="the score in page view, full-score part closed "
                                                "(--part-tabs production-but-full --page-view)")
    ap.add_argument("--actions", default=",".join(ALL_ACTIONS))
    ap.add_argument("--view", default="line,page")
    ap.add_argument("--fullscore-part", default="closed,open")
    ap.add_argument("--runs", type=int, default=1, help="app runs per combination (default 1)")
    ap.add_argument("--out-json")
    ap.add_argument("--out-md")
    ap.add_argument("--keep-logs", help="directory for the collected log lines of every run")
    ap.add_argument("--hw-gl", action="store_true", help="do not set LIBGL_ALWAYS_SOFTWARE (a machine with a GPU)")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args(argv)

    if args.self_test:
        self_test()
        return 0

    if not args.app or not (args.score or args.score_closed or args.score_page or args.score_page_closed):
        ap.error("--app and at least one score file are required")
    if not os.access(args.app, os.X_OK):
        raise SystemExit("perf_bench: app not found or not executable: %s (build a release build)" % args.app)
    for f in (args.score, args.score_closed, args.score_page, args.score_page_closed):
        if f and not os.path.isfile(f):
            raise SystemExit("perf_bench: score not found: %s" % f)

    actions = split_list(args.actions, ALL_ACTIONS, "action")
    views = split_list(args.view, ["line", "page"], "view")
    parts = split_list(args.fullscore_part, ["open", "closed"], "full-score part state")

    env = Environment()
    env.start()

    given = [f for f in (args.score, args.score_closed, args.score_page, args.score_page_closed) if f]
    result = {"app": args.app, "score": ", ".join(os.path.basename(f) for f in given), "date": date.today().isoformat(),
              "actions": actions, "warnings": list(env.warnings), "combinations": []}

    for view in views:
        for part in parts:
            score, option = score_file(args, view, part)
            combo = {"view": view, "fullscore": part, "score": score, "results": {}}
            result["combinations"].append(combo)
            for action in actions:
                if score is None:
                    combo["results"][action] = {"skipped": "needs %s" % option, "repetitions": 0}
                    continue
                windows, notes, runs = [], [], []
                for i in range(args.runs):
                    print("run %s, %s, %s (%d/%d)" % (action, view, part, i + 1, args.runs), flush=True)
                    run = run_once(args.app, score, action, view, None, args.keep_logs, part, hw_gl=args.hw_gl)
                    w, n = parse_log(run["lines"])
                    windows.extend(x for x in w if x["id"] == action)
                    notes.extend(n)
                    runs.append({k: run[k] for k in ("exit_code", "timed_out", "seconds", "source")})
                    if run["source"] == "none":
                        result["warnings"].append(
                            "%s %s %s: the run wrote no fontdaw.perf line (exit %s): is it a release build "
                            "with the step-0 counters?" % (action, view, part, run["exit_code"]))
                entry = aggregate(windows)
                entry["notes"] = notes
                entry["runs"] = runs
                entry["timed_out"] = any(r["timed_out"] for r in runs)
                entry["exit_code"] = runs[-1]["exit_code"] if runs else None
                labels = aggregate_by_label(windows)
                if labels:
                    entry["labels"] = labels
                combo["results"][action] = entry

    if args.out_json:
        with open(args.out_json, "w", encoding="utf-8") as f:
            json.dump(result, f, indent=2)
    md = render_markdown(result)
    if args.out_md:
        with open(args.out_md, "w", encoding="utf-8") as f:
            f.write(md)
    print(md)
    return 0


if __name__ == "__main__":
    sys.exit(main())
