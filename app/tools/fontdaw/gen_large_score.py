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
"""Make a large .mscx score for measuring how long saving takes (FD-213).

Takes the Parts and the Score-level settings of a template, drops the measures of every staff
and writes N measures of 4/4 per staff instead, each with eight eighth-note chords (rests for
percussion staves). The first measure of each staff (time signature, key, clef) is kept as the
template has it.

    gen_large_score.py --template <template.mscx> --measures 800 --out <file.mscx>
"""
import argparse
import os
import re
import sys

# C major scale: (pitch class semitone offset, tpc)
SCALE = [(0, 14), (2, 16), (4, 18), (5, 13), (7, 15), (9, 17), (11, 19)]

REST_MEASURE = ("      <Measure>\n        <voice>\n          <Rest>\n            <durationType>measure</durationType>\n"
                "            <duration>4/4</duration>\n            </Rest>\n{bar}          </voice>\n        </Measure>\n")
END_BAR = "          <BarLine>\n            <subtype>end</subtype>\n            </BarLine>\n"


def note(pitch_c4_based, step):
    """pitch for the scale step (any integer) counted from middle C (60)"""
    octave, deg = divmod(step, 7)
    off, tpc = SCALE[deg]
    return 60 + 12 * octave + off, tpc


def chord(p, t):
    return ("          <Chord><durationType>eighth</durationType><Note><pitch>%d</pitch><tpc>%d</tpc></Note></Chord>\n" % (p, t))


def pitched_measure(base_step, index, last):
    chords = []
    for i in range(8):
        # a slow up and down walk of a fifth around the staff's base step
        walk = (index * 3 + i * 2) % 10
        walk = walk if walk <= 5 else 10 - walk
        chords.append(chord(*note(60, base_step + walk)))
    return "      <Measure>\n        <voice>\n" + "".join(chords) + (END_BAR if last else "") + "          </voice>\n        </Measure>\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--template", required=True)
    ap.add_argument("--measures", type=int, default=800)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    with open(args.template, encoding="utf-8") as f:
        text = f.read()

    # Top-level staves start at four spaces of indent; the staves inside a Part are indented more.
    pieces = re.split(r'(?m)^(?=    <Staff id="\d+">)', text)
    head, staves = pieces[0], pieces[1:]
    if not staves:
        sys.exit("no staves found in the template")

    # which staves are percussion: the Part-level Staff elements say so
    percussion = set()
    for m in re.finditer(r'(?m)^      <Staff id="(\d+)">\s*<StaffType group="percussion"', head):
        percussion.add(m.group(1))
    # pitch range of each staff from its Part's instrument
    centers = {}
    for part in re.findall(r"<Part>.*?</Part>", head, re.S):
        lo = re.search(r"<minPitchP>(\d+)</minPitchP>", part)
        hi = re.search(r"<maxPitchP>(\d+)</maxPitchP>", part)
        mid = (int(lo.group(1)) + int(hi.group(1))) // 2 if lo and hi else 60
        for sid in re.findall(r'(?m)^      <Staff id="(\d+)">', part):
            centers[sid] = mid

    out = [head]
    for piece in staves:
        sid = re.match(r'    <Staff id="(\d+)">', piece).group(1)
        first = piece.index("      <Measure>")
        second = piece.index("      <Measure>", first + 1)
        prefix = piece[:second]  # VBox (if any) and the first measure, as the template has them
        out.append(prefix)
        is_perc = sid in percussion
        base = round((centers.get(sid, 60) - 60) / 12 * 7) - 2  # scale steps from middle C, a bit below the middle
        for n in range(1, args.measures):
            last = n == args.measures - 1
            if is_perc:
                out.append(REST_MEASURE.format(bar=END_BAR if last else ""))
            else:
                out.append(pitched_measure(base, n, last))
        out.append("      </Staff>\n")
    tail_start = text.rindex("  </Score>")
    out.append(text[tail_start:])

    with open(args.out, "w", encoding="utf-8") as f:
        f.write("".join(out))
    print("%s: %d staves x %d measures, %.1f MB" % (args.out, len(staves), args.measures, os.path.getsize(args.out) / 1e6))


if __name__ == "__main__":
    main()
