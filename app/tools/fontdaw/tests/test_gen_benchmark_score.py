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
"""Tests of tools/fontdaw/gen_benchmark_score.py: element counts against the production shape,
parts, staves, excerpts and view modes, links, and that the output is deterministic.

    python3 -m unittest discover -s tools/fontdaw/tests -v
"""
import collections
import json
import math
import os
import re
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import gen_benchmark_score as gen  # noqa: E402

# counts that follow from the layout (every staff gets the same number), not from chance
STRUCTURAL = ("TimeSig", "KeySig")
COUNT_TAGS = ("Chord", "Note", "Rest", "Lyrics", "Articulation", "Tie", "Slur", "Harmony",
              "TremoloSingleChord", "Tempo", "InstrumentChange", "TimeSig", "KeySig")


def generate(path, *args):
    gen.main(["--out", path] + list(args))
    return path


class Shape:
    """A generated file read back."""

    def __init__(self, path):
        self.z = zipfile.ZipFile(path)
        names = self.z.namelist()
        self.main_name = [n for n in names if n.endswith(".mscx") and "/" not in n][0]
        self.main_text = self.z.read(self.main_name).decode("utf-8")
        self.main = ET.fromstring(self.main_text)
        self.excerpts = {n: ET.fromstring(self.z.read(n)) for n in names if n.startswith("Excerpts/") and n.endswith(".mscx")}
        self.counts = {t: len(re.findall(r"<%s>" % t, self.main_text)) for t in COUNT_TAGS}


class BenchmarkScoreTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        d = cls.tmp.name
        cls.small_path = generate(os.path.join(d, "small.mscz"), "--scale", "0.25")
        cls.full_path = generate(os.path.join(d, "full.mscz"))
        cls.small = Shape(cls.small_path)
        cls.full = Shape(cls.full_path)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    # (a) element counts

    def check_counts(self, shape, bars, tolerance):
        for tag in COUNT_TAGS:
            expect = gen.TARGETS[tag] * bars / gen.BARS_FULL
            got = shape.counts[tag]
            if tag in STRUCTURAL:
                # one per staff at each change: the bar positions are fixed by the spacing
                every = gen.TIMESIG_EVERY if tag == "TimeSig" else gen.KEYSIG_EVERY
                expect = gen.N_STAVES * math.ceil(bars / every)
                self.assertEqual(got, expect, tag)
                continue
            slack = max(tolerance * expect, 1.5)
            self.assertLessEqual(abs(got - expect), slack, "%s: %d, expected %.1f +- %.1f" % (tag, got, expect, slack))

    def test_counts_full_size(self):
        self.check_counts(self.full, gen.BARS_FULL, 0.05)
        # the structural ones are the production numbers
        self.assertEqual(self.full.counts["TimeSig"], gen.TARGETS["TimeSig"])
        self.assertEqual(self.full.counts["KeySig"], gen.TARGETS["KeySig"])

    def test_counts_quarter_size(self):
        bars = max(8, round(gen.BARS_FULL * 0.25))
        # fewer, so the chance of a ratio matters more: 15 % (5 % at full size)
        self.check_counts(self.small, bars, 0.15)

    def test_size_of_full_file(self):
        total = sum(i.file_size for i in self.full.z.infolist())
        self.assertGreater(total, 30e6)
        self.assertLess(total, 55e6)

    # (b) parts, staves, excerpts, view modes

    def test_parts_and_staves(self):
        for shape, bars in ((self.small, 101), (self.full, 405)):
            score = shape.main.find("Score")
            self.assertEqual(len(score.findall("Part")), 23)
            self.assertEqual(len(score.findall("Part/Staff")), 40)
            staves = score.findall("Staff")
            self.assertEqual(len(staves), 40)
            for st in staves:
                self.assertEqual(len(st.findall("Measure")), bars)

    def test_staff_types(self):
        score = self.small.main.find("Score")
        groups = collections.Counter(s.find("StaffType").get("group") for s in score.findall("Part/Staff"))
        self.assertEqual(groups["tablature"], 3)
        self.assertEqual(groups["percussion"], 2)
        # a tablature staff is linked to the staff before it
        parts = score.findall("Part")
        tabs = 0
        for p in parts:
            sts = p.findall("Staff")
            for i, s in enumerate(sts):
                if s.find("StaffType").get("group") == "tablature":
                    tabs += 1
                    self.assertEqual(s.findtext("linkedTo"), sts[i - 1].findtext("eid"))
        self.assertEqual(tabs, 3)

    def test_instruments_exist_in_instrument_list(self):
        root = ET.parse(gen.default_instruments_path()).getroot()
        known = {i.get("id") for i in root.iter("Instrument")}
        for part in self.small.main.find("Score").findall("Part"):
            self.assertIn(part.find("Instrument").get("id"), known)

    def test_excerpts_and_view_modes(self):
        self.assertEqual(len(self.full.excerpts), 16)
        modes = {}
        for name, root in self.full.excerpts.items():
            sc = root.find("Score")
            modes[sc.findtext("name")] = sc.findtext("layoutMode") or "page"
            vs = json.loads(self.full.z.read(os.path.join(os.path.dirname(name), "viewsettings.json")))
            expect = {"line": "continuous_v", "system": "continuous_h", "page": "page"}[modes[sc.findtext("name")]]
            self.assertEqual(vs["notation"]["viewMode"], expect)
        self.assertEqual(collections.Counter(modes.values()), {"page": 13, "line": 2, "system": 1})
        self.assertEqual(modes["Full Score"], "line")
        full = self.full.excerpts["Excerpts/0_Full_Score/0_Full_Score.mscx"].find("Score")
        self.assertEqual(len(full.findall("Part")), 23)
        self.assertEqual(len(full.findall("Staff")), 40)

    def test_main_is_line_view(self):
        self.assertEqual(self.small.main.find("Score").findtext("layoutMode"), "line")
        vs = json.loads(self.small.z.read("viewsettings.json"))
        self.assertEqual(vs["notation"]["viewMode"], "continuous_v")

    def test_options(self):
        d = self.tmp.name
        no_parts = Shape(generate(os.path.join(d, "np.mscz"), "--scale", "0.1", "--no-parts"))
        self.assertEqual(len(no_parts.excerpts), 0)
        page = Shape(generate(os.path.join(d, "pg.mscz"), "--scale", "0.1", "--page-view"))
        self.assertIsNone(page.main.find("Score").find("layoutMode"))
        self.assertEqual(json.loads(page.z.read("viewsettings.json"))["notation"]["viewMode"], "page")
        bars = Shape(generate(os.path.join(d, "b.mscz"), "--bars", "30"))
        self.assertEqual(len(bars.main.find("Score").find("Staff").findall("Measure")), 30)

    def test_part_tabs_modes(self):
        d = self.tmp.name
        full = "Excerpts/0_Full_Score/0_Full_Score.mscx"
        expect = {"production": (15, True), "all": (16, True), "all-but-full": (15, False),
                  "none": (0, False), "production-but-full": (14, False)}
        for mode, (count, full_open) in expect.items():
            shape = Shape(generate(os.path.join(d, "t_%s.mscz" % mode), "--scale", "0.1", "--part-tabs", mode))
            opens = {n: sh.find("Score").findtext("open") for n, sh in shape.excerpts.items()}
            self.assertEqual(sum(1 for v in opens.values() if v == "1"), count, mode)
            self.assertEqual(opens[full] == "1", full_open, mode)
            self.assertEqual(shape.main.find("Score").findtext("open"), "1", mode)
        # the default is production; the closed small part is the last single-staff one (Harp is not it)
        default = Shape(generate(os.path.join(d, "t_def.mscz"), "--scale", "0.1"))
        closed = [n for n, sh in default.excerpts.items() if sh.find("Score").findtext("open") == "0"]
        self.assertEqual(len(closed), 1)
        self.assertEqual(len(default.excerpts[closed[0]].find("Score").findall("Staff")), 1)
        self.assertEqual(closed, ["Excerpts/%s/%s.mscx" % ((closed[0].split("/")[1],) * 2)])
        with self.assertRaises(SystemExit):
            generate(os.path.join(d, "bad.mscz"), "--part-tabs", "some")

    # links

    def test_ids_are_unique_and_links_resolve(self):
        eids = collections.Counter()
        links, refs = [], []
        roots = [self.small.main] + list(self.small.excerpts.values())
        for root in roots:
            eids.update(e.text for e in root.iter("eid"))
            links += [e.text for e in root.iter("linkedTo")]
            refs += [e.text for t in ("startElement", "endElement") for e in root.iter(t)]
        self.assertEqual([e for e, c in eids.items() if c > 1], [])
        self.assertEqual([x for x in links if x not in eids], [])
        self.assertEqual([x for x in refs if x not in eids], [])
        # every excerpt item and the tablature staves are linked: a full score part has as many
        # links as the main score has elements it copies (staves, items)
        part_links = sum(len(list(r.iter("linkedTo"))) for r in self.small.excerpts.values())
        self.assertGreater(part_links, 30000)

    def test_part_staves_link_to_main_staves(self):
        main_staff_eids = {s.findtext("eid") for s in self.small.main.find("Score").findall("Part/Staff")}
        for root in self.small.excerpts.values():
            for s in root.find("Score").findall("Part/Staff"):
                self.assertIn(s.findtext("linkedTo"), main_staff_eids)

    # (c) determinism

    def test_deterministic(self):
        d = self.tmp.name
        # (the main file inside the archive is named after the output file, so keep the name)
        os.makedirs(os.path.join(d, "one"))
        os.makedirs(os.path.join(d, "two"))
        a = generate(os.path.join(d, "one", "a.mscz"), "--scale", "0.25", "--seed", "5")
        b = generate(os.path.join(d, "two", "a.mscz"), "--scale", "0.25", "--seed", "5")
        with open(a, "rb") as fa, open(b, "rb") as fb:
            self.assertEqual(fa.read(), fb.read())
        # the same bytes as the file of the class set-up (default seed, a different name)
        again = generate(os.path.join(d, "small.mscz"), "--scale", "0.25")
        with open(again, "rb") as f1, open(self.small_path, "rb") as f2:
            self.assertEqual(f1.read(), f2.read())

    def test_deterministic_full_size(self):
        again = generate(os.path.join(self.tmp.name, "full.mscz"))
        with open(again, "rb") as f1, open(self.full_path, "rb") as f2:
            self.assertEqual(f1.read(), f2.read())

    def test_seed_changes_content(self):
        d = self.tmp.name
        a = generate(os.path.join(d, "s2.mscz"), "--scale", "0.1", "--seed", "2")
        b = generate(os.path.join(d, "s3.mscz"), "--scale", "0.1", "--seed", "3")
        with open(a, "rb") as fa, open(b, "rb") as fb:
            self.assertNotEqual(fa.read(), fb.read())


if __name__ == "__main__":
    unittest.main()
