#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# FontDaw
#
# Copyright (C) 2026 FontDaw contributors
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License version 3 as
# published by the Free Software Foundation.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
"""Write a public benchmark score of the production shape as an .mscz (step 0 of the F# rewrite,
docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).

The shape (numbers measured from a private production score; the content here is generated, never
copied): 23 parts and 40 staves, 405 bars on every staff, the main score in line view, three
pitched staves with a linked tablature staff, a drum kit with two percussion staves, 16 linked
parts (one of them a second full score of every instrument; line, system and page views), frequent
time signature and key changes, lyrics on two vocal staves, ties, slurs, articulations, chord
symbols, single-chord tremolos, tempo marks and instrument changes. About 40 MB unzipped.

    gen_benchmark_score.py --out bench.mscz [--bars 405] [--seed 1] [--scale 1.0]
                           [--no-parts] [--page-view]
                           [--part-tabs {production,all,all-but-full,none,production-but-full}]

--part-tabs sets which part tabs open on load (`<open>` in each excerpt): production (default; every
part but the last single-staff one, the full-score part open: 15 of 16, as in the production score), all,
all-but-full, none, production-but-full (production with the full-score part closed: 14 of 16). The
main score is always open.

Deterministic: the same arguments give a byte-identical file. Standard library only. The instrument
data (names, ranges, transposition, strings, drumset) is read from share/instruments/instruments.xml
of this repository (`--instruments` to point elsewhere). The file is written in the current
5.00 format (element ids and `linkedTo`).

Arithmetic note: with three tablature parts (6 staves), the drum kit (2) and one piano (2) there are
30 staves left for 18 parts, so several of the other parts are grand-staff or organ instruments
(2 or 3 staves each); the table PARTS below is the one place that says which.
"""
import argparse
import os
import random
import re
import sys
import xml.etree.ElementTree as ET
import zipfile

# ---------------------------------------------------------------------------------------------
# The shape. TARGETS are the production counts for 405 bars; the tests compare against them.

BARS_FULL = 405
TARGETS = {
    "Chord": 31200, "Note": 33700, "Rest": 14800, "Lyrics": 2950, "Articulation": 4560,
    "Tie": 870, "Slur": 320, "Harmony": 270, "TremoloSingleChord": 26, "Tempo": 13,
    "InstrumentChange": 7, "TimeSig": 600, "KeySig": 360,
}
N_PARTS = 23
N_STAVES = 40
N_EXCERPTS = 16

# (instrument id in instruments.xml, kind). kinds: melody, vocal, keys, tab, drum
PARTS = [
    ("flute", "melody"), ("oboe", "melody"), ("bb-clarinet", "melody"), ("bb-trumpet", "melody"),
    ("soprano", "vocal"), ("tenor", "vocal"),
    ("violin", "melody"), ("violoncello", "melody"), ("contrabass", "melody"),
    ("harp", "keys"), ("marimba", "keys"), ("strings", "keys"), ("accordion", "keys"),
    ("celesta", "keys"), ("electric-piano", "keys"),
    ("organ", "keys"), ("pipe-organ", "keys"), ("hammond-organ", "keys"),
    ("piano", "keys"),
    ("guitar-steel", "tab"), ("electric-guitar", "tab"), ("bass-guitar", "tab"),
    ("drumset", "drum"),
]
DRUM_STAVES = 2

# The 15 parts besides the full score: (name, indexes into PARTS, view mode)
EXCERPTS = [
    ("Flute", [0], "line"), ("Oboe", [1], "system"), ("Clarinet", [2], "page"),
    ("Trumpet", [3], "page"), ("Voices", [4, 5], "page"), ("Violin", [6], "page"),
    ("Cello and Bass", [7, 8], "page"), ("Harp", [9], "page"), ("Strings", [11], "page"),
    ("Organ", [15], "page"), ("Piano", [18], "page"), ("Guitar", [19], "page"),
    ("Electric Guitar", [20], "page"), ("Bass Guitar", [21], "page"), ("Drum Kit", [22], "page"),
]
FULL_SCORE_VIEW = "line"

TIMESIG_EVERY = 27
KEYSIG_EVERY = 45
# the metre of each block of TIMESIG_EVERY bars (the first is 4/4); fixed, so every seed has the same shape
TIMESIG_SEQ = [(4, 4), (3, 4), (6, 8), (4, 4), (2, 4), (5, 4), (4, 4), (7, 8), (12, 8), (4, 4), (9, 8), (3, 4),
               (4, 4), (6, 8), (2, 4)]
KEYS = [0, 1, 2, -1, 3, -2, 4, -3, 0, 2, -1, 1, -4]

# Rhythm. Durations in eighths -> (durationType, dots)
DURS = {1: ("eighth", 0), 2: ("quarter", 0), 3: ("quarter", 1), 4: ("half", 0), 6: ("half", 1),
        8: ("whole", 0)}
# per kind: duration weights, probability that an event is a rest, share of whole-bar rests,
# persistence of rest runs, chance of a second note in a chord
_W_MAIN = {1: 40, 2: 36, 3: 7, 4: 12, 6: 3, 8: 2}
KIND_PARAMS = {
    "melody": dict(w=_W_MAIN, p_rest=0.222, m_rest=0.45, stay=0.6, p_two=0.03),
    "keys": dict(w=_W_MAIN, p_rest=0.222, m_rest=0.45, stay=0.6, p_two=0.13),
    "tab": dict(w=_W_MAIN, p_rest=0.222, m_rest=0.45, stay=0.6, p_two=0.03),
    "vocal": dict(w={1: 44, 2: 35, 3: 8, 4: 10, 6: 2, 8: 0}, p_rest=0.05, m_rest=0.05, stay=0.5, p_two=0.0),
    "drum": dict(w={1: 40, 2: 35, 3: 3, 4: 15, 6: 2, 8: 5}, p_rest=0.12, m_rest=0.08, stay=0.6, p_two=0.0),
}
P_ARTIC = 0.156          # per chord on a pitched staff (tab staves carry their partner's)
ARTIC_SUBTYPES = ["articStaccatoAbove", "articTenutoAbove", "articAccentAbove", "articMarcatoAbove"]
P_TIE = 0.041
P_SLUR = 0.0113
WORDS = ["la", "sing", "day", "light", "ever", "more", "hold", "on", "dream", "high", "night", "home",
         "star", "rise", "fall", "free", "heart", "time", "love", "song"]
HARMONY_ROOTS = [14, 15, 16, 17, 13, 12, 18]     # C G D A F Bb E
HARMONY_NAMES = ["", "m", "7", "m7", "maj7", "sus4"]
TEMPO_BPMS = [60, 72, 84, 96, 108, 120, 132, 144, 100, 88, 76, 112, 126]

# instrument changes: (part index, new instrument id); both pitched, the same transposition
INSTR_CHANGES = [(0, "oboe"), (1, "flute"), (2, "bb-trumpet"), (3, "bb-clarinet"), (6, "viola"),
                 (4, "tenor"), (5, "soprano")]

SCALE_STEPS = [0, 2, 4, 5, 7, 9, 11]
DEG_FIFTHS = [0, 2, 4, -1, 1, 3, 5]
TAB_STAFF = {
    6: ("tab6StrSimple", 6), 4: ("tab4StrSimple", 4),
}
B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"


def b64(n):
    s = []
    while True:
        s.append(B64[n % 64])
        n //= 64
        if n == 0:
            break
    return "".join(s)


# ---------------------------------------------------------------------------------------------
# Element objects. Every object that is written as an element has a unique `uid`; tablature
# staves and parts re-use the objects of their main staff and give them their own ids.

class E:
    __slots__ = ("uid",)
    _next = 0

    def __init__(self):
        E._next += 1
        self.uid = E._next


class Note(E):
    __slots__ = ("pitch", "tpc", "tpc2", "tie")

    def __init__(self, pitch, tpc, tpc2):
        E.__init__(self)
        self.pitch, self.tpc, self.tpc2, self.tie = pitch, tpc, tpc2, None


class Tie(E):
    __slots__ = ("start", "end")

    def __init__(self, start, end):
        E.__init__(self)
        self.start, self.end = start, end


class Chord(E):
    __slots__ = ("dtype", "dots", "notes", "arts", "lyric", "trem")

    def __init__(self, dtype, dots, notes):
        E.__init__(self)
        self.dtype, self.dots, self.notes = dtype, dots, notes
        self.arts, self.lyric, self.trem = [], None, None


class Rest(E):
    __slots__ = ("dtype", "dots", "measure")

    def __init__(self, dtype, dots, measure=None):
        E.__init__(self)
        self.dtype, self.dots, self.measure = dtype, dots, measure   # measure: "3/4" for a full bar


class Simple(E):
    """KeySig, TimeSig, Tempo, Harmony, InstrumentChange, Articulation, Lyrics, Tremolo: a tag
    plus a payload tuple that the writer knows."""
    __slots__ = ("tag", "a", "b")

    def __init__(self, tag, a=None, b=None):
        E.__init__(self)
        self.tag, self.a, self.b = tag, a, b


class Slur(E):
    __slots__ = ("start", "end")

    def __init__(self, start, end):
        E.__init__(self)
        self.start, self.end = start, end


class Staff:
    def __init__(self, part, idx_in_part, stype, tab_of=None):
        self.part = part
        self.idx_in_part = idx_in_part
        self.stype = stype              # pitched, tablature, percussion
        self.tab_of = tab_of            # for a tablature staff: the pitched Staff it is linked to
        self.bars = None
        self.slurs = []
        self.uid = E().uid              # for the staff element's own link


class Part:
    def __init__(self, pid, inst, kind):
        self.pid = pid
        self.inst = inst
        self.kind = kind
        self.staves = []
        self.uid = E().uid


# ---------------------------------------------------------------------------------------------
# Instruments (read from instruments.xml)

def default_instruments_path():
    here = os.path.dirname(os.path.abspath(__file__))
    return os.path.normpath(os.path.join(here, "..", "..", "share", "instruments", "instruments.xml"))


def load_instruments(path, ids):
    root = ET.parse(path).getroot()
    found = {}
    for el in root.iter("Instrument"):
        iid = el.get("id")
        if iid not in ids or iid in found:
            continue
        d = {"id": iid, "clefs": {}, "staves": 1, "string": [], "drums": []}

        def txt(tag, default=""):
            for c in el:
                if c.tag == tag and not c.attrib:
                    return (c.text or "").strip()
            return default
        d["trackName"] = txt("trackName") or txt("longName") or iid
        d["longName"] = txt("longName") or d["trackName"]
        d["shortName"] = txt("shortName")
        d["instrumentId"] = txt("musicXMLid") or "other"
        d["staves"] = int(txt("staves", "1"))
        for c in el:
            if c.tag in ("clef", "transposingClef") and (c.text or "").strip():
                d["clefs"][int(c.get("staff", "1"))] = c.text.strip()
        d["clefs"].setdefault(1, "G")
        pp = txt("pPitchRange", "0-127").split("-")
        ap = txt("aPitchRange", txt("pPitchRange", "0-127")).split("-")
        d["pLo"], d["pHi"], d["aLo"], d["aHi"] = int(pp[0]), int(pp[1]), int(ap[0]), int(ap[1])
        d["td"] = int(txt("transposeDiatonic", "0"))
        d["tc"] = int(txt("transposeChromatic", "0"))
        # a written note is -tc semitones from the concert pitch: the key moves that many fifths
        d["shift"] = ((-d["tc"] * 7 + 6) % 12) - 6
        sd = el.find("StringData")
        if sd is not None:
            d["frets"] = int((sd.findtext("frets") or "20").strip())
            d["string"] = [int(s.text) for s in sd.findall("string")]
        d["drums"] = [(int(dr.get("pitch")), (dr.findtext("head") or "normal").strip(),
                       (dr.findtext("line") or "0").strip(), (dr.findtext("voice") or "0").strip(),
                       (dr.findtext("name") or "").strip(), (dr.findtext("stem") or "1").strip())
                      for dr in el.findall("Drum")]
        prog = 0
        ch = el.find("Channel")
        if ch is not None:
            pe = ch.find("program")
            if pe is not None:
                prog = int(pe.get("value", "0"))
        d["program"] = prog
        found[iid] = d
    missing = sorted(set(ids) - set(found))
    if missing:
        sys.exit("instruments missing in %s: %s" % (path, ", ".join(missing)))
    return found


# ---------------------------------------------------------------------------------------------
# Content

_scale_cache = {}


def scale_notes(k):
    """[(pitch, tpc)] of the major scale of key k (k sharps, negative for flats), ascending."""
    if k in _scale_cache:
        return _scale_cache[k]
    tonic = (7 * k) % 12
    out = []
    for octv in range(0, 11):
        for d in range(7):
            p = 12 * octv + tonic + SCALE_STEPS[d]
            if 12 <= p <= 120:
                out.append((p, 14 + k + DEG_FIFTHS[d]))
    out.sort()
    _scale_cache[k] = out
    return out


def bar_eighths(sig):
    return sig[0] * 8 // sig[1]


def pick_partition(rng, total, weights):
    out = []
    rem = total
    while rem > 0:
        opts = [d for d in DURS if d <= rem and weights.get(d, 0) > 0]
        d = rng.choices(opts, [weights[o] for o in opts])[0]
        out.append(d)
        rem -= d
    return out


def make_layout(nbars):
    """Time signatures and keys per bar (shared by every staff)."""
    sigs, keys = {}, {}
    for i, b in enumerate(range(0, nbars, TIMESIG_EVERY)):
        sigs[b] = TIMESIG_SEQ[i % len(TIMESIG_SEQ)]
    for i, b in enumerate(range(0, nbars, KEYSIG_EVERY)):
        keys[b] = KEYS[i % len(KEYS)]
    lens, key_at = [], []
    kk, sig = 0, (4, 4)
    for b in range(nbars):
        if b in sigs:
            sig = sigs[b]
        if b in keys:
            kk = keys[b]
        lens.append(bar_eighths(sig))
        key_at.append(kk)
    return sigs, keys, lens, key_at


def gen_staff(rng, staff, inst, kind, nbars, sigs, keys, lens, key_at, is_perc, drum_set, lo, hi):
    """Bars of events for a pitched or percussion staff."""
    prm = KIND_PARAMS[kind]
    w = prm["w"]
    p_enter = prm["m_rest"] * (1 - prm["stay"]) / (1 - prm["m_rest"])
    shift = inst["shift"]
    centre = (lo + hi) // 2 - 3
    bars = []
    in_rest = False
    pos = None
    lastk = None
    prev_pitch = centre
    word_i = rng.randrange(len(WORDS))
    for b in range(nbars):
        items = []
        if b in keys:
            k = keys[b]
            actual = None if is_perc else k + shift
            items.append(Simple("KeySig", k, actual if actual != k else None))
        if b in sigs:
            items.append(Simple("TimeSig", sigs[b][0], sigs[b][1]))
        k = key_at[b]
        notes_k = scale_notes(k)
        if pos is None or lastk != k:
            # nearest scale note to the current pitch (or to the centre)
            target = centre if pos is None else prev_pitch
            pos = min(range(len(notes_k)), key=lambda i: abs(notes_k[i][0] - target))
            lastk = k
        in_rest = (rng.random() < prm["stay"]) if in_rest else (rng.random() < p_enter)
        if in_rest:
            sg = sigs_at(b, sigs)
            items.append(Rest("measure", 0, "%d/%d" % sg))
        else:
            for d in pick_partition(rng, lens[b], w):
                dtype, dots = DURS[d]
                if rng.random() < prm["p_rest"]:
                    items.append(Rest(dtype, dots))
                    continue
                if is_perc:
                    pitch = rng.choices(drum_set[0], drum_set[1])[0]
                    ch = Chord(dtype, dots, [Note(pitch, 14, None)])
                else:
                    step = rng.choices([-2, -1, 0, 1, 2], [1, 3, 2, 3, 1])[0]
                    pos += step
                    while notes_k[pos][0] < lo:
                        pos += 2
                    while notes_k[pos][0] > hi:
                        pos -= 2
                    p, t = notes_k[pos]
                    nlist = [Note(p, t, t + shift if shift else None)]
                    if rng.random() < prm["p_two"] and notes_k[pos + 2][0] <= hi + 12:
                        p2, t2 = notes_k[pos + 2]
                        nlist.append(Note(p2, t2, t2 + shift if shift else None))
                    ch = Chord(dtype, dots, nlist)
                    prev_pitch = p
                    if rng.random() < P_ARTIC:
                        ch.arts.append(Simple("Articulation", rng.choice(ARTIC_SUBTYPES)))
                    if kind == "vocal" and rng.random() < 0.97:
                        ch.lyric = Simple("Lyrics", WORDS[word_i % len(WORDS)])
                        word_i += 1
                items.append(ch)
        bars.append(items)
    return bars


def sigs_at(b, sigs):
    best = max(k for k in sigs if k <= b)
    return sigs[best]


def link_ties_and_slurs(rng, staff):
    """Ties between neighbouring chords on the same pitch, and slurs over a few chords."""
    seq = []
    for items in staff.bars:
        for it in items:
            if isinstance(it, (Chord, Rest)):
                seq.append(it)
    prev = None
    for i, it in enumerate(seq):
        if isinstance(it, Chord) and prev is not None and isinstance(prev, Chord) and staff.stype == "pitched":
            if rng.random() < P_TIE:
                a, b = prev.notes[0], it.notes[0]
                b.pitch, b.tpc, b.tpc2 = a.pitch, a.tpc, a.tpc2
                b.tie = Tie(a, b)
                it.lyric = None
        prev = it
    chords = [x for x in seq if isinstance(x, Chord)]
    i = 0
    while i < len(chords) - 5:
        if rng.random() < P_SLUR:
            j = i + 2 + rng.randrange(3)
            staff.slurs.append(Slur(chords[i], chords[j]))
            i = j + 1
        else:
            i += 1


def build_score(args, insts):
    rng = random.Random(args.seed)
    E._next = 0
    nbars = args.bars
    sigs, keys, lens, key_at = make_layout(nbars)
    parts, staves = [], []
    for pi, (iid, kind) in enumerate(PARTS):
        inst = insts[iid]
        part = Part(pi + 1, inst, kind)
        parts.append(part)
        n = DRUM_STAVES if kind == "drum" else inst["staves"]
        for si in range(n):
            st = Staff(part, si, "percussion" if kind == "drum" else "pitched")
            part.staves.append(st)
            staves.append(st)
            if kind == "tab":
                tb = Staff(part, 1, "tablature", tab_of=st)
                part.staves.append(tb)
                staves.append(tb)
    assert len(parts) == N_PARTS and len(staves) == N_STAVES, (len(parts), len(staves))

    # content
    for st in staves:
        if st.stype == "tablature":
            continue
        inst, kind = st.part.inst, st.part.kind
        is_perc = st.stype == "percussion"
        if kind == "tab":
            lo = inst["string"][0] + inst["tc"]
            hi = lo + min(inst.get("frets", 20), 19)
        elif is_perc:
            lo, hi = 0, 127
        else:
            lo, hi = inst["aLo"], inst["aHi"]
            if kind == "keys" and st.idx_in_part > 0 and inst["staves"] > 1:
                clef = inst["clefs"].get(st.idx_in_part + 1, "G")
                if clef.startswith("F"):
                    hi = min(hi, 64)
                    lo = max(lo, hi - 30)
            if kind == "keys" and st.idx_in_part == 0 and inst["staves"] > 1:
                lo = max(lo, 57)
            hi = min(hi, lo + 34)
        drums = None
        if is_perc:
            dp = [(36, 8), (38, 10), (42, 18), (46, 3), (49, 2), (45, 3), (44, 3)] if st.idx_in_part == 0 else \
                 [(36, 14), (44, 12), (42, 6), (38, 2)]
            drums = ([p for p, _ in dp], [w for _, w in dp])
        st.bars = gen_staff(rng, st, inst, kind, nbars, sigs, keys, lens, key_at, is_perc, drums, lo, hi)
        link_ties_and_slurs(rng, st)
    for st in staves:
        if st.stype == "tablature":
            st.bars = st.tab_of.bars
            st.slurs = st.tab_of.slurs

    # system objects: tempo marks
    n_tempo = max(1, round(TARGETS["Tempo"] * nbars / BARS_FULL))
    tempos = {}
    for i in range(n_tempo):
        tempos[i * nbars // n_tempo] = Simple("Tempo", TEMPO_BPMS[i % len(TEMPO_BPMS)])

    # instrument changes, tremolos, chord symbols
    pitched = [s for s in staves if s.stype == "pitched" and s.part.kind in ("melody", "keys", "vocal")]
    n_ic = max(1, round(TARGETS["InstrumentChange"] * nbars / BARS_FULL))
    for i in range(n_ic):
        pi, new = INSTR_CHANGES[i % len(INSTR_CHANGES)]
        st = [s for s in staves if s.part is parts[pi] and s.stype == "pitched"][0]
        bar = max(2, (i + 1) * nbars // (n_ic + 1))
        ic = Simple("InstrumentChange", new)
        # place it before the first chord of the bar (after any key and time signature)
        items = st.bars[bar]
        at = 0
        while at < len(items) and isinstance(items[at], Simple):
            at += 1
        items.insert(at, ic)
    cands = []
    for s in staves:
        if s.stype == "pitched" and s.part.kind in ("melody", "keys"):
            for b, items in enumerate(s.bars):
                for it in items:
                    if isinstance(it, Chord) and it.dtype != "eighth":
                        cands.append((s, b, it))
    n_trem = round(TARGETS["TremoloSingleChord"] * nbars / BARS_FULL)
    for s, b, ch in rng.sample(cands, n_trem):
        ch.trem = Simple("Tremolo", "r16")
    hcands = [(s, b, it) for (s, b, it) in cands if s.part.kind == "keys" and s.idx_in_part == 0]
    n_harm = round(TARGETS["Harmony"] * nbars / BARS_FULL)
    for s_, b_, ch in rng.sample(hcands, n_harm):
        items = s_.bars[b_]
        items.insert(items.index(ch), Simple("Harmony", rng.choice(HARMONY_ROOTS), rng.choice(HARMONY_NAMES)))
    return parts, staves, sigs, keys, tempos


# ---------------------------------------------------------------------------------------------
# Writing

class Ids:
    def __init__(self):
        self.n = 0
        self.primary = {}

    def new(self):
        self.n += 1
        s = b64(self.n)
        return s + "_" + s


class Ctx:
    """One staff being written: who is primary, the local id table."""

    def __init__(self, ids, primary, sid):
        self.ids = ids
        self.primary = primary      # True: the main score's own element; False: linked copy
        self.sid = sid
        self.local = {}

    def eid(self, obj, ind, out, extra_after=""):
        """Writes <eid> and <linkedTo> lines; remembers the id."""
        e = self.ids.new()
        self.local[(self.sid, obj.uid)] = e
        pad = " " * ind
        out.append("%s<eid>%s</eid>\n" % (pad, e))
        if self.primary:
            self.ids.primary[obj.uid] = e
        else:
            out.append("%s<linkedTo>%s</linkedTo>\n" % (pad, self.ids.primary[obj.uid]))
        return e

    def get(self, obj):
        return self.local[(self.sid, obj.uid)]


def fret_string(inst, pitch, used):
    """The highest string that can play the pitch and is not used by another note of the chord
    (strings are numbered from the highest, 0, as in the file)."""
    strs = inst["string"]
    eff = pitch - inst["tc"]
    fallback = None
    for i in range(len(strs) - 1, -1, -1):
        f = eff - strs[i]
        if 0 <= f <= inst.get("frets", 24):
            idx = len(strs) - 1 - i
            if fallback is None:
                fallback = (f, idx)
            if idx not in used:
                used.add(idx)
                return f, idx
    return fallback if fallback is not None else (0, len(strs) - 1)


def write_note(out, n, ind, cx, track, str_inst, used, head=None):
    pad = " " * ind
    out.append("%s<Note>\n" % pad)
    cx.eid(n, ind + 2, out)
    if n.tie is not None:
        t = n.tie
        out.append("%s  <Tie>\n" % pad)
        out.append("%s    <startElement>%s</startElement>\n" % (pad, cx.get(t.start)))
        out.append("%s    <endElement>%s</endElement>\n" % (pad, cx.get(t.end)))
        cx.eid(t, ind + 4, out)
        out.append("%s    <track>%d</track>\n" % (pad, track))
        out.append("%s    </Tie>\n" % pad)
    if head and head != "normal":
        out.append("%s  <head>%s</head>\n" % (pad, head))
    out.append("%s  <pitch>%d</pitch>\n%s  <tpc>%d</tpc>\n" % (pad, n.pitch, pad, n.tpc))
    if n.tpc2 is not None:
        out.append("%s  <tpc2>%d</tpc2>\n" % (pad, n.tpc2))
    if str_inst is not None:
        f, s = fret_string(str_inst, n.pitch, used)
        out.append("%s  <fret>%d</fret>\n%s  <string>%d</string>\n" % (pad, f, pad, s))
    out.append("%s  </Note>\n" % pad)


def inst_block(out, inst, ind, instr_change=False, nstaves=1):
    pad = " " * ind
    out.append('%s<Instrument id="%s">\n' % (pad, inst["id"]))
    if not instr_change:
        out.append("%s  <InstrumentLabel>\n%s    <longName>%s</longName>\n%s    <shortName>%s</shortName>\n%s    </InstrumentLabel>\n"
                   % (pad, pad, xesc(inst["longName"]), pad, xesc(inst["shortName"]), pad))
    out.append("%s  <trackName>%s</trackName>\n" % (pad, xesc(inst["trackName"])))
    if not instr_change:
        out.append("%s  <minPitchP>%d</minPitchP>\n%s  <maxPitchP>%d</maxPitchP>\n%s  <minPitchA>%d</minPitchA>\n%s  <maxPitchA>%d</maxPitchA>\n"
                   % (pad, inst["pLo"], pad, inst["pHi"], pad, inst["aLo"], pad, inst["aHi"]))
    if inst["td"] or inst["tc"]:
        out.append("%s  <transposeDiatonic>%d</transposeDiatonic>\n%s  <transposeChromatic>%d</transposeChromatic>\n"
                   % (pad, inst["td"], pad, inst["tc"]))
    out.append("%s  <instrumentId>%s</instrumentId>\n" % (pad, inst["instrumentId"]))
    if inst["string"]:
        out.append("%s  <StringData>\n%s    <frets>%d</frets>\n" % (pad, pad, inst.get("frets", 24)))
        for s in inst["string"]:
            out.append("%s    <string>%d</string>\n" % (pad, s))
        out.append("%s    </StringData>\n" % pad)
    if inst["drums"] and not instr_change:
        out.append("%s  <useDrumset>1</useDrumset>\n%s  <percussionPanelColumns>8</percussionPanelColumns>\n" % (pad, pad))
        for (pitch, head, line, voice, name, stem) in inst["drums"]:
            out.append('%s  <Drum pitch="%d">\n%s    <head>%s</head>\n%s    <line>%s</line>\n%s    <voice>%s</voice>\n%s    <name>%s</name>\n%s    <stem>%s</stem>\n%s    </Drum>\n'
                       % (pad, pitch, pad, head, pad, line, pad, voice, pad, xesc(name), pad, stem, pad))
    if not instr_change:
        for si in range(1, nstaves + 1):
            clef = inst["clefs"].get(si, inst["clefs"].get(1, "G"))
            if inst["drums"]:
                clef = "PERC"
            if si == 1:
                out.append("%s  <clef>%s</clef>\n" % (pad, clef))
            else:
                out.append('%s  <clef staff="%d">%s</clef>\n' % (pad, si, clef))
    out.append("%s  <Channel>\n%s    <program value=\"%d\"/>\n%s    </Channel>\n" % (pad, pad, inst["program"], pad))
    out.append("%s  </Instrument>\n" % pad)


def xesc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def staff_type_block(out, st, ind, inst):
    pad = " " * ind
    if st.stype == "pitched":
        out.append('%s<StaffType group="pitched">\n%s  <name>stdNormal</name>\n%s  </StaffType>\n' % (pad, pad, pad))
    elif st.stype == "percussion":
        out.append('%s<StaffType group="percussion">\n%s  <name>perc5Line</name>\n%s  <keysig>0</keysig>\n%s  </StaffType>\n'
                   % (pad, pad, pad, pad))
    else:
        nstr = len(inst["string"])
        name, lines = TAB_STAFF.get(nstr, ("tab6StrSimple", 6))
        fields = [("name", name), ("lines", lines), ("lineDistance", "1.5"), ("stemless", 1), ("timesig", 0),
                  ("durations", 0), ("durationFontName", "MuseScore Tab Modern"), ("durationFontSize", 15),
                  ("durationFontY", 0), ("fretUseTextStyle", 1), ("fretTextStyle", "tab_fret_number"),
                  ("linesThrough", 0), ("minimStyle", 0), ("onLines", 1), ("showRests", 0), ("stemsDown", 1),
                  ("stemsThrough", 0), ("upsideDown", 0), ("useNumbers", 1)]
        out.append('%s<StaffType group="tablature">\n' % pad)
        for k, v in fields:
            out.append("%s  <%s>%s</%s>\n" % (pad, k, v, k))
        out.append("%s  </StaffType>\n" % pad)


def staff_eid(cx, st, ind, out):
    """The id of a <Staff> in a <Part>: a tablature staff links to the pitched staff it belongs to."""
    e = cx.ids.new()
    pad = " " * ind
    out.append("%s<eid>%s</eid>\n" % (pad, e))
    if st.stype == "tablature":
        out.append("%s<linkedTo>%s</linkedTo>\n" % (pad, cx.ids.primary[st.tab_of.uid]))
    elif cx.primary:
        cx.ids.primary[st.uid] = e
    else:
        out.append("%s<linkedTo>%s</linkedTo>\n" % (pad, cx.ids.primary[st.uid]))


def write_part_block(out, part, staves_of_part, ctxs, ind, with_label=True):
    """<Part> with its <Staff> elements; ctxs[i] is the Ctx of staves_of_part[i]."""
    pad = " " * ind
    out.append('%s<Part id="%d">\n' % (pad, part.pid))
    out.append("%s  <eid>%s</eid>\n" % (pad, ctxs[0].ids.new()))
    inst = part.inst
    multi = len(staves_of_part)
    for st, cx in zip(staves_of_part, ctxs):
        out.append("%s  <Staff>\n" % pad)
        staff_eid(cx, st, ind + 4, out)
        staff_type_block(out, st, ind + 4, inst)
        if st.stype == "pitched" and multi > 1 and st.idx_in_part == 0 and part.kind != "tab":
            out.append('%s    <bracket type="1" span="%d" col="0" visible="1"/>\n' % (pad, multi))
        clef = "PERC" if st.stype == "percussion" else inst["clefs"].get(st.idx_in_part + 1, inst["clefs"].get(1, "G"))
        if clef != "G" and st.stype != "tablature":
            out.append("%s    <defaultClef>%s</defaultClef>\n" % (pad, clef))
        out.append("%s    </Staff>\n" % pad)
    inst_block(out, inst, ind + 2, nstaves=sum(1 for s in staves_of_part if s.stype != "tablature"))
    out.append("%s  </Part>\n" % pad)


def write_staff_block(out, sid, st, cx, ind, first, tempos, insts, nbars, track):
    pad = " " * ind
    out.append('%s<Staff id="%d">\n' % (pad, sid))
    heads = {d[0]: d[1] for d in st.part.inst["drums"]} if st.stype == "percussion" else None
    tab_inst = st.part.inst if (st.part.inst["string"] and st.stype != "percussion") else None
    for b in range(nbars):
        out.append("%s  <Measure>\n" % pad)
        if first:
            out.append("%s    <eid>%s</eid>\n" % (pad, cx.ids.new()))
        out.append("%s    <voice>\n" % pad)
        p2 = ind + 6
        items = st.bars[b]
        tempo = tempos.get(b) if first else None
        written_tempo = False
        for it in items:
            if tempo is not None and not written_tempo and isinstance(it, (Chord, Rest)):
                write_simple(out, tempo, p2, cx, insts)
                written_tempo = True
            if isinstance(it, Chord):
                write_chord(out, it, p2, cx, track, tab_inst, heads)
            elif isinstance(it, Rest):
                if tempo is not None and not written_tempo:
                    write_simple(out, tempo, p2, cx, insts)
                    written_tempo = True
                write_rest(out, it, p2, cx)
            else:
                write_simple(out, it, p2, cx, insts)
        out.append("%s      </voice>\n%s    </Measure>\n" % (pad, pad))
    out.append("%s    </Staff>\n" % pad)


def write_rest(out, r, ind, cx):
    pad = " " * ind
    out.append("%s<Rest>\n" % pad)
    cx.eid(r, ind + 2, out)
    if r.measure:
        out.append("%s  <durationType>measure</durationType>\n%s  <duration>%s</duration>\n" % (pad, pad, r.measure))
    else:
        if r.dots:
            out.append("%s  <dots>%d</dots>\n" % (pad, r.dots))
        out.append("%s  <durationType>%s</durationType>\n" % (pad, r.dtype))
    out.append("%s  </Rest>\n" % pad)


def write_chord(out, ch, ind, cx, track, tab_inst, heads=None):
    pad = " " * ind
    out.append("%s<Chord>\n" % pad)
    cx.eid(ch, ind + 2, out)
    if ch.dots:
        out.append("%s  <dots>%d</dots>\n" % (pad, ch.dots))
    out.append("%s  <durationType>%s</durationType>\n" % (pad, ch.dtype))
    if ch.lyric is not None:
        out.append("%s  <Lyrics>\n" % pad)
        cx.eid(ch.lyric, ind + 4, out)
        out.append("%s    <text>%s</text>\n%s    </Lyrics>\n" % (pad, ch.lyric.a, pad))
    for a in ch.arts:
        out.append("%s  <Articulation>\n%s    <subtype>%s</subtype>\n" % (pad, pad, a.a))
        cx.eid(a, ind + 4, out)
        out.append("%s    </Articulation>\n" % pad)
    used = set()
    for n in sorted(ch.notes, key=lambda x: -x.pitch) if tab_inst is not None else ch.notes:
        write_note(out, n, ind + 2, cx, track, tab_inst, used, heads.get(n.pitch) if heads else None)
    if ch.trem is not None:
        out.append("%s  <TremoloSingleChord>\n%s    <subtype>%s</subtype>\n" % (pad, pad, ch.trem.a))
        cx.eid(ch.trem, ind + 4, out)
        out.append("%s    </TremoloSingleChord>\n" % pad)
    out.append("%s  </Chord>\n" % pad)


def write_simple(out, s, ind, cx, insts):
    pad = " " * ind
    t = s.tag
    if t == "KeySig":
        out.append("%s<KeySig>\n" % pad)
        cx.eid(s, ind + 2, out)
        out.append("%s  <concertKey>%d</concertKey>\n" % (pad, s.a))
        if s.b is not None:
            out.append("%s  <actualKey>%d</actualKey>\n" % (pad, s.b))
        out.append("%s  </KeySig>\n" % pad)
    elif t == "TimeSig":
        out.append("%s<TimeSig>\n" % pad)
        cx.eid(s, ind + 2, out)
        out.append("%s  <sigN>%d</sigN>\n%s  <sigD>%d</sigD>\n%s  </TimeSig>\n" % (pad, s.a, pad, s.b, pad))
    elif t == "Tempo":
        out.append("%s<Tempo>\n%s  <tempo>%s</tempo>\n%s  <followText>1</followText>\n" % (pad, pad, repr(s.a / 60.0), pad))
        cx.eid(s, ind + 2, out)
        out.append("%s  <text><sym>metNoteQuarterUp</sym> = %d</text>\n%s  </Tempo>\n" % (pad, s.a, pad))
    elif t == "Harmony":
        out.append("%s<Harmony>\n%s  <harmonyInfo>\n%s    <root>%d</root>\n" % (pad, pad, pad, s.a))
        if s.b:
            out.append("%s    <name>%s</name>\n" % (pad, s.b))
        out.append("%s    </harmonyInfo>\n" % pad)
        cx.eid(s, ind + 2, out)
        out.append("%s  </Harmony>\n" % pad)
    elif t == "InstrumentChange":
        out.append("%s<InstrumentChange>\n" % pad)
        inst_block(out, insts[s.a], ind + 2, instr_change=True)
        cx.eid(s, ind + 2, out)
        out.append("%s  <text>%s</text>\n%s  </InstrumentChange>\n" % (pad, xesc(insts[s.a]["longName"]), pad))
    else:
        raise ValueError(t)


def write_spanners(out, items, ind):
    """items: [(slur, cx, track)] collected while writing the staves."""
    pad = " " * ind
    if not items:
        return
    out.append("%s<SpannerMap>\n" % pad)
    for sl, cx, track in items:
        out.append("%s  <Slur>\n%s    <startElement>%s</startElement>\n%s    <endElement>%s</endElement>\n"
                   % (pad, pad, cx.get(sl.start), pad, cx.get(sl.end)))
        cx.eid(sl, ind + 4, out)
        out.append("%s    <track>%d</track>\n%s    </Slur>\n" % (pad, track, pad))
    out.append("%s  </SpannerMap>\n" % pad)


HEADER = ('<?xml version="1.0" encoding="UTF-8"?>\n<museScore version="5.00">\n'
          '  <programVersion>0.1.0</programVersion>\n  <programRevision>0000000</programRevision>\n')


PART_TAB_MODES = ("production", "all", "all-but-full", "none", "production-but-full")


def open_tabs(mode, specs, parts):
    """Which excerpts open as a tab on load: a list of booleans in the order of specs
    [(name, part indexes, view)]. The one small part that `production` closes is the last excerpt
    with a single staff."""
    flags = []
    small = None
    for i, (_, pidx, _) in enumerate(specs):
        if i > 0 and sum(len(parts[k].staves) for k in pidx) == 1:
            small = i
    for i in range(len(specs)):
        if mode == "all":
            flags.append(True)
        elif mode == "none":
            flags.append(False)
        elif mode == "all-but-full":
            flags.append(i != 0)
        elif mode == "production":
            flags.append(i != small)
        elif mode == "production-but-full":
            flags.append(i != small and i != 0)
        else:
            raise ValueError(mode)
    return flags


def score_xml(ids, name, is_master, parts_staves, tempos, insts, nbars, layout, first_primary, initial_part=None,
              tab_open=True):
    """parts_staves: [(part, [staves])] in order. Returns the .mscx text."""
    primary = first_primary
    out = [HEADER, "  <Score>\n"]
    e = ids.new()
    out.append("    <eid>%s</eid>\n" % e)
    if not is_master:
        out.append("    <name>%s</name>\n" % xesc(name))
        if initial_part is not None:
            out.append("    <initialPartId>%d</initialPartId>\n" % initial_part)
    out.append("    <Division>480</Division>\n")
    if layout == "line":
        out.append("    <layoutMode>line</layoutMode>\n")
    elif layout == "system":
        out.append("    <layoutMode>system</layoutMode>\n")
    out.append("    <showInvisible>1</showInvisible>\n    <showUnprintable>1</showUnprintable>\n"
               "    <showFrames>1</showFrames>\n    <showMargins>0</showMargins>\n    <open>%d</open>\n" % (1 if tab_open else 0))
    if is_master:
        out.append('    <metaTag name="composer">Generated</metaTag>\n    <metaTag name="workTitle">Benchmark score</metaTag>\n')
    else:
        out.append('    <metaTag name="partName">%s</metaTag>\n' % xesc(name))
    # parts: one Ctx per staff, shared with the staff blocks
    flat = []
    for part, sts in parts_staves:
        for st in sts:
            flat.append((part, st))
    ctxs = [Ctx(ids, primary and st.stype != "tablature", i) for i, (_, st) in enumerate(flat)]
    k = 0
    for part, sts in parts_staves:
        write_part_block(out, part, sts, ctxs[k:k + len(sts)], 4)
        k += len(sts)
    spanners = []
    for i, (part, st) in enumerate(flat):
        cx = ctxs[i]
        write_staff_block(out, i + 1, st, cx, 4, i == 0, tempos, insts, nbars, i * 4)
        for sl in st.slurs:
            spanners.append((sl, cx, i * 4))
    write_spanners(out, spanners, 4)
    out.append("    </Score>\n  </museScore>\n")
    return "".join(out)


def style_mss():
    return ('<?xml version="1.0" encoding="UTF-8"?>\n<museScore version="5.00">\n  <Style>\n'
            '    <spatium>1.75</spatium>\n    </Style>\n  </museScore>\n')


def view_json(mode):
    name = {"line": "continuous_v", "system": "continuous_h", "page": "page"}[mode]
    return '{\n    "notation": {\n        "viewMode": "%s"\n    }\n}\n' % name


def safe(name):
    return re.sub(r"[^A-Za-z0-9]+", "_", name).strip("_")


def build_files(args, insts):
    parts, staves, sigs, keys, tempos = build_score(args, insts)
    ids = Ids()
    nbars = args.bars
    stem = safe(os.path.splitext(os.path.basename(args.out))[0]) or "benchmark"
    files = {}
    layout = "page" if args.page_view else "line"
    main_ps = [(p, p.staves) for p in parts]
    files[stem + ".mscx"] = score_xml(ids, "", True, main_ps, tempos, insts, nbars, layout, True)
    files["score_style.mss"] = style_mss()
    files["viewsettings.json"] = view_json(layout)
    root_entries = ["score_style.mss", stem + ".mscx"]
    extra = []
    if not args.no_parts:
        specs = [("Full Score", list(range(len(parts))), FULL_SCORE_VIEW)] + EXCERPTS
        assert len(specs) == N_EXCERPTS
        tabs = open_tabs(args.part_tabs, specs, parts)
        for ei, (name, pidx, view) in enumerate(specs):
            dirname = "%d_%s" % (ei, safe(name))
            ps = [(parts[i], parts[i].staves) for i in pidx]
            initial = parts[pidx[0]].pid if len(pidx) == 1 else None
            mode = None if view == "page" else view
            files["Excerpts/%s/%s.mscx" % (dirname, dirname)] = score_xml(
                ids, name, False, ps, tempos, insts, nbars, mode, False, initial, tabs[ei])
            files["Excerpts/%s/%s.mss" % (dirname, dirname)] = style_mss()
            files["Excerpts/%s/viewsettings.json" % dirname] = view_json(view)
            root_entries += ["Excerpts/%s/%s.mss" % (dirname, dirname), "Excerpts/%s/%s.mscx" % (dirname, dirname)]
            extra += ["Excerpts/%s/viewsettings.json" % dirname]
    root_entries += ["viewsettings.json"] + extra
    container = ['<?xml version="1.0" encoding="UTF-8"?>\n<container>\n  <rootfiles>\n']
    for r in root_entries:
        container.append('    <rootfile full-path="%s"/>\n' % r)
    container.append("    </rootfiles>\n  </container>\n")
    files["META-INF/container.xml"] = "".join(container)
    return files


def write_zip(path, files):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for name in sorted(files):
            zi = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
            zi.compress_type = zipfile.ZIP_DEFLATED
            zi.external_attr = 0o644 << 16
            z.writestr(zi, files[name].encode("utf-8"), compress_type=zipfile.ZIP_DEFLATED, compresslevel=6)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True, help="the .mscz to write")
    ap.add_argument("--bars", type=int, default=BARS_FULL)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--no-parts", action="store_true", help="no linked parts (excerpts)")
    ap.add_argument("--page-view", action="store_true", help="main score in page view (default: line view)")
    ap.add_argument("--part-tabs", choices=PART_TAB_MODES, default="production",
                    help="which part tabs open on load (default production: 15 of 16, full-score part open)")
    ap.add_argument("--scale", type=float, default=1.0, help="scales the number of bars (0.25: about 101 bars)")
    ap.add_argument("--instruments", default=default_instruments_path(), help="instruments.xml")
    args = ap.parse_args(argv)
    args.bars = max(8, int(round(args.bars * args.scale)))
    ids = sorted({i for i, _ in PARTS} | {n for _, n in INSTR_CHANGES})
    insts = load_instruments(args.instruments, ids)
    files = build_files(args, insts)
    write_zip(args.out, files)
    total = sum(len(v) for v in files.values())
    n_open = sum(1 for n, t in files.items() if n.startswith("Excerpts/") and n.endswith(".mscx")
                 and "<open>1</open>" in t)
    print("%s: %d parts, %d staves, %d bars, %d files, %d of %d part tabs open (%s), %.1f MB unzipped, %.1f MB zipped"
          % (args.out, N_PARTS, N_STAVES, args.bars, len(files), n_open, 0 if args.no_parts else N_EXCERPTS,
             args.part_tabs, total / 1e6, os.path.getsize(args.out) / 1e6))


if __name__ == "__main__":
    main()
