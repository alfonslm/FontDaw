#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# FontDaw - Copyright (C) 2026 FontDaw contributors
"""Sorts the samples of `perf script` into the buckets of TR-005: where the time of an edit goes
(inside a transaction's end or a drag move) and where the time of the view's repaint goes.

usage: perf script --no-inline -i perf.data | profile_classify.py

A sample is counted as EDIT when its call stack holds one of EDIT_MARK, as PAINT when it holds the
notation view's paint; everything else (loading, idle work, other threads) is only totalled. The
bucket of a sample is the first rule of bucket() that matches its stack. When a function below is
renamed or the update window changes the driver, the rules are updated in the same PR, so the
table stays comparable between steps.
"""
import sys, collections, re
EDIT_MARK = ("TransactionManager::endTransaction", "NotationInteraction::drag", "PerfDragAction", "undoRedo")
PAINT_MARK = ("AbstractNotationPaintView::paint",)
def bucket(stack):
    # stack: leaf first
    j = " | ".join(stack)
    def has(x): return x in j
    if has("AbstractNotationPaintView::paint"):
        if has("doRebuildBspTree") or has("BspTree"): return "paint: BSP tree rebuild/lookup"
        if has("AudioStaffPainter"): return "paint: audio staves"
        if has("TDraw::") or has("paintItem"): return "paint: drawing items"
        return "paint: other"
    if has("ScoreHorizontalViewLayout"):
        if has("PassResetLayoutData"): return "line driver: reset pass"
        if has("collectLinearSystem"):
            for k in ("layoutMeasureElements","HorizontalSpacing","computePreSpacingItems","createEndBarLines","updateGraceNotes","setRepeatCourtesiesAndParens"):
                if has(k): return "line: rules in the range (collect)"
            for k in ("MeasureLayout::layoutMeasure","getNextMeasure","layoutStaffLines","hideEmptyStaves","addSystemHeader","layoutSystem","setInstrumentNames"):
                if has(k): return "line driver loop: collect/" + k.split("::")[-1]
            return "line driver loop: collect/own"
        if has("layoutSystemElements"): return "line: layoutSystemElements"
        if has("computeMasks"): return "line driver loop: computeMasks"
        if has("SystemLayout::layout2"): return "line driver loop: staff distances (layout2)"
        if has("MeasureLayout::layout2"): return "line driver loop: MeasureLayout::layout2"
        if has("layoutBarLine2"): return "line driver loop: layoutBarLine2"
        if has("SlurTieLayout"): return "line driver loop: cross-staff slurs"
        if has("ScoreHorizontalViewLayout::layoutLinear"): return "line driver loop: layoutLinear own (tracks x segments)"
        return "line driver: other"
    if has("ScorePageViewLayout") or has("ScoreVerticalViewLayout"): return "parts in page view (classic page layout)"
    if has("doLayoutRange") or has("ScoreLayout::layoutRange"): return "layout: other"
    if has("doRebuildBspTree") or has("BspTree"): return "BSP tree outside paint (hit test etc.)"
    if has("PlaybackModel"): return "playback rebuild"
    if has("buildScoreChanges") or has("ScoreChanges"): return "ScoreChanges"
    if has("Accessib"): return "accessibility"
    return "other"
def main():
    edit = collections.Counter(); paint = collections.Counter(); tot = collections.Counter()
    stack = []; comm = None
    def flush():
        if not stack: return
        j = " | ".join(stack)
        if any(m in j for m in PAINT_MARK): paint[bucket(stack)] += 1; tot["paint"] += 1
        elif any(m in j for m in EDIT_MARK): edit[bucket(stack)] += 1; tot["edit"] += 1
        else: tot["rest (load, idle work, other threads)"] += 1
    for line in sys.stdin:
        if not line.strip(): flush(); stack = []; continue
        if not line.startswith((" ", "\t")): flush(); stack = []; continue
        m = re.match(r"\s+[0-9a-f]+ (.*) \(", line)
        if m: stack.append(m.group(1))
    flush()
    for name, c in (("EDIT (inside a transaction end, a drag move or undo)", edit), ("PAINT (view paint)", paint)):
        n = sum(c.values()); print("== %s: %d samples" % (name, n))
        for k, v in c.most_common(): print("  %5.1f %%  %6d  %s" % (100.0*v/max(n,1), v, k))
    print("== totals", dict(tot))
if __name__ == "__main__": main()
