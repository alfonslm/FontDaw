#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# FontDaw — Copyright (C) 2026 FontDaw contributors
#
# Write FontDaw's adjusted copy of a SoundFont: the measured tune values from
# tools/fontdaw/sample_tunings.py written into the percussion samples' headers (the root key, the
# note nearest to the measured pitch relative to A4 = 440 Hz; with --with-correction also the
# pitch correction), a patch level added to the version in the name field, and a note appended to
# the comment. Every other byte of the file is kept. Design and the list of changed headers:
# docs/fontdaw/design/tuned-drums/sample-tunings.md, "The adjusted SoundFont". The parsing below
# is also used by tools/fontdaw/tuned_drums_soundfont.py.
#
# Usage:
#   python3 -I tools/fontdaw/soundfont_hotfix.py ORIGINAL --tunings JSON --out ADJUSTED
#           [--kinds kick,snare,tom] [--confidence clear] [--with-correction] [--report OUT.md]
#   python3 -I tools/fontdaw/soundfont_hotfix.py ORIGINAL --tunings JSON --check ADJUSTED
#
# --check rebuilds the adjusted file in memory and compares it byte for byte with ADJUSTED, then
# prints the structural diff. Python 3 standard library only, so a build could run it. The input is treated as untrusted: every chunk, record and index is
# bounds-checked.

import argparse
import hashlib
import json
import struct
import sys

# What this patch is called and how the version changes. Moving the label means changing these
# lines only (and the JSON's "version", written by sample_tunings.py --version-label).
LABEL = "FontDaw Hotfix №1"        # in documents and the user interface
FILE_LABEL = "FontDaw Hotfix No. 1"  # in the file: SoundFont text fields are ASCII (spec 5.1)
REFERENCE = "A4 = 440 Hz"
PATCH_LEVEL = "-fontdaw.1"
NOTE_DATE = "2026-11-30"
ORIGINAL_VERSION = "v0.2"   # as it appears in the original INAM, "MuseScore_General_HQ v0.2"

SHDR_SIZE = 46
SHDR_ROOT_OFFSET = 40        # byOriginalPitch, unsigned byte
SHDR_CORRECTION_OFFSET = 41  # chPitchCorrection, signed byte (cents)

# Snares, hi-hats and cymbals count as untuned (owner, 30 November 2026); the timpani's header
# was already right.
DEFAULT_KINDS = ("kick", "tom")
DEFAULT_CONFIDENCE = ("clear pitch",)

# Generator numbers (SoundFont 2.04, section 8.1.2).
GEN_PAN = 17
GEN_KEYNUM_TO_MODENV = (31, 32)
GEN_KEYNUM_TO_VOLENV = (39, 40)
GEN_INSTRUMENT = 41
GEN_KEYRANGE, GEN_VELRANGE = 43, 44
GEN_KEYNUM = 46
GEN_COARSE, GEN_FINE = 51, 52
GEN_SAMPLEID = 53
GEN_SCALETUNING = 56
GEN_EXCLUSIVECLASS = 57
GEN_ROOTKEY = 58

PDTA = [b"phdr", b"pbag", b"pmod", b"pgen", b"inst", b"ibag", b"imod", b"igen", b"shdr"]
RECORD_SIZE = {b"phdr": 38, b"pbag": 4, b"pmod": 10, b"pgen": 4, b"inst": 22, b"ibag": 4,
               b"imod": 10, b"igen": 4, b"shdr": SHDR_SIZE}


class HotfixError(Exception):
    pass


# ---------------------------------------------------------------------------------------------
# RIFF reading and writing


def chunks(data, start, end):
    """(id, body offset, body size, offset after padding) for each chunk in [start, end)."""
    off = start
    out = []
    while off < end:
        if off + 8 > end:
            raise HotfixError(f"truncated chunk header at {off}")
        cid = data[off:off + 4]
        size = struct.unpack_from("<I", data, off + 4)[0]
        body = off + 8
        nxt = body + size + (size & 1)
        if body + size > end:
            raise HotfixError(f"chunk {cid!r} at {off} runs past its parent")
        out.append((cid, body, size, min(nxt, end)))
        off = nxt
    return out


def chunk_bytes(cid, body):
    pad = b"\0" if len(body) & 1 else b""
    return cid + struct.pack("<I", len(body)) + body + pad


def info_string(text):
    """An INFO text field: zero-terminated, padded to an even length (SoundFont 2.04, 5.1)."""
    raw = text.encode("utf-8") + b"\0"
    if len(raw) & 1:
        raw += b"\0"
    return raw


def read_layout(data):
    if len(data) < 12 or data[:4] != b"RIFF" or data[8:12] != b"sfbk":
        raise HotfixError("not a RIFF sfbk file")
    riff_end = 8 + struct.unpack_from("<I", data, 4)[0]
    if riff_end > len(data):
        raise HotfixError("RIFF size runs past the end of the file")
    top = chunks(data, 12, riff_end)
    lists = {}
    for cid, body, size, _ in top:
        if cid == b"LIST" and size >= 4:
            lists[data[body:body + 4]] = (body, size)
    for need in (b"INFO", b"sdta", b"pdta"):
        if need not in lists:
            raise HotfixError(f"missing LIST {need!r}")
    return riff_end, top, lists


def parse_info(data, lists):
    body, size = lists[b"INFO"]
    return [(cid, data[b:b + s]) for cid, b, s, _ in chunks(data, body + 4, body + size)]


def parse_pdta(data, lists):
    """The nine pdta chunks as lists of raw records, in the file's order. Each chunk must appear
    once, hold whole records and end with its terminal record."""
    body, size = lists[b"pdta"]
    found = {}
    order = []
    for cid, b, s, _ in chunks(data, body + 4, body + size):
        if cid not in RECORD_SIZE:
            raise HotfixError(f"unknown pdta chunk {cid!r}")
        if cid in found:
            raise HotfixError(f"pdta chunk {cid!r} appears twice")
        n = RECORD_SIZE[cid]
        if s % n or s < n:
            raise HotfixError(f"{cid!r} size {s} is not a positive multiple of {n}")
        found[cid] = [data[b + i * n:b + (i + 1) * n] for i in range(s // n)]
        order.append(cid)
    if order != PDTA:
        raise HotfixError(f"pdta chunks missing or out of order: {order}")
    return found


def shdr_records(raws):
    out = []
    for i, r in enumerate(raws):
        name = r[:20].split(b"\0", 1)[0].decode("latin-1").strip()
        out.append(dict(index=i, name=name, root=r[SHDR_ROOT_OFFSET],
                        correction=struct.unpack_from("<b", r, SHDR_CORRECTION_OFFSET)[0],
                        raw=r))
    return out


def _name(raw):
    return raw[:20].split(b"\0", 1)[0].decode("latin-1").strip()


class Hydra:
    """The preset, instrument and sample tables, decoded and bounds-checked."""

    def __init__(self, pdta):
        self.raw = pdta
        u = struct.unpack
        self.phdr = [(_name(r),) + u("<HHH", r[20:26]) for r in pdta[b"phdr"]]  # name, prog, bank, bag
        self.pbag = [u("<HH", r) for r in pdta[b"pbag"]]
        self.pgen = [u("<HH", r) for r in pdta[b"pgen"]]
        self.inst = [(_name(r), u("<H", r[20:22])[0]) for r in pdta[b"inst"]]
        self.ibag = [u("<HH", r) for r in pdta[b"ibag"]]
        self.igen = [u("<HH", r) for r in pdta[b"igen"]]
        self.shdr = shdr_records(pdta[b"shdr"])
        # The terminal records must point one past the last real record (spec 7.2-7.9).
        if self.phdr[-1][3] != len(self.pbag) - 1 or self.inst[-1][1] != len(self.ibag) - 1:
            raise HotfixError("the terminal preset or instrument does not close the bag list")
        if self.pbag[-1] != (len(self.pgen) - 1, len(pdta[b"pmod"]) - 1):
            raise HotfixError("the terminal preset bag does not close the generator lists")
        if self.ibag[-1] != (len(self.igen) - 1, len(pdta[b"imod"]) - 1):
            raise HotfixError("the terminal instrument bag does not close the generator lists")

    def _zones(self, b0, b1, bags, gens, mods):
        """Zones of one preset or instrument: (generators as an ordered list of (op, amount),
        modulators as raw records)."""
        out = []
        if not (0 <= b0 <= b1 < len(bags)):
            raise HotfixError("bag index out of range")
        for b in range(b0, b1):
            g0, m0 = bags[b]
            g1, m1 = bags[b + 1]
            if not (0 <= g0 <= g1 <= len(gens) and 0 <= m0 <= m1 <= len(mods)):
                raise HotfixError("generator or modulator index out of range")
            out.append((list(gens[g0:g1]), list(mods[m0:m1])))
        return out

    def preset_zones(self, i):
        return self._zones(self.phdr[i][3], self.phdr[i + 1][3], self.pbag, self.pgen,
                           self.raw[b"pmod"])

    def instrument_zones(self, i):
        if not 0 <= i < len(self.inst) - 1:
            raise HotfixError("instrument index out of range")
        return self._zones(self.inst[i][1], self.inst[i + 1][1], self.ibag, self.igen,
                           self.raw[b"imod"])

    def preset_index(self, bank, prog):
        idx = [i for i, p in enumerate(self.phdr[:-1]) if p[2] == bank and p[1] == prog]
        return idx[0] if len(idx) == 1 else None


def _split(zones, terminal):
    """(global zone or None, local zones). The global zone is a first zone without the terminal
    generator (spec 7.3, 7.7)."""
    if zones and not any(op == terminal for op, _ in zones[0][0]):
        return zones[0], zones[1:]
    return None, zones


def _gen(zone, op, default=None):
    for o, a in zone[0] if zone else []:
        if o == op:
            return a
    return default


def _in_range(amount, v):
    return amount is None or (amount & 0xFF) <= v <= (amount >> 8)


def _signed(a):
    return a - 0x10000 if a >= 0x8000 else a


# ---------------------------------------------------------------------------------------------
# The patch: root keys


def plan(tunings, records, kinds, confidences, root_only):
    """The header changes: one entry per sample to retune, with the old and new values."""
    by_name = {}
    for r in records[:-1]:          # the last record is the terminal EOS
        by_name.setdefault(r["name"], []).append(r)
    changes = []
    for name, s in sorted(tunings["samples"].items()):
        if s["kind"] not in kinds or s["confidence"] not in confidences or "tune_value" not in s:
            continue
        recs = by_name.get(name, [])
        if len(recs) != 1:
            raise HotfixError(f"sample {name!r} found {len(recs)} times in the SoundFont")
        r = recs[0]
        if r["root"] != s["root_key"] or r["correction"] != s["correction_cents"]:
            raise HotfixError(f"sample {name!r}: header does not match the tunings file")
        tv = s["tune_value"]
        # The tune value includes the old correction. The new root key is the nearest note and the
        # new correction brings the sample onto it: played at its root key it then sounds exactly
        # that note, so a shift from the root key to a written note is exact.
        root = int(round(tv))
        corr = r["correction"] if root_only else int(round(-(tv - root) * 100.0 + r["correction"]))
        if not (0 <= root <= 127 and -99 <= corr <= 99):
            raise HotfixError(f"sample {name!r}: new values out of range ({root}, {corr})")
        changes.append(dict(index=r["index"], name=name, kind=s["kind"], tune_value=tv,
                            old_root=r["root"], new_root=root, old_correction=r["correction"],
                            new_correction=corr,
                            cents_off_root=round((tv - root) * 100.0),
                            playback_change_cents=corr - r["correction"]))
    return changes


def check_root_key_safe(hydra, changes):
    """A new root key in a sample header changes playback wherever a zone plays that sample
    without its own overridingRootKey and with a scale tuning other than 0. Fail if such a zone
    exists; return how many zones that play a changed sample were checked."""
    changed = {c["index"] for c in changes}
    users = {}   # instrument index -> preset scale-tuning offsets of the zones that use it
    for p in range(len(hydra.phdr) - 1):
        glob, local = _split(hydra.preset_zones(p), GEN_INSTRUMENT)
        for z in local:
            ii = _gen(z, GEN_INSTRUMENT)
            if ii is None:
                continue
            off = _signed(_gen(z, GEN_SCALETUNING, _gen(glob, GEN_SCALETUNING, 0)))
            users.setdefault(ii, set()).add(off)
    checked = 0
    for ii in range(len(hydra.inst) - 1):
        glob, local = _split(hydra.instrument_zones(ii), GEN_SAMPLEID)
        for z in local:
            si = _gen(z, GEN_SAMPLEID)
            if si not in changed:
                continue
            checked += 1
            if _gen(z, GEN_ROOTKEY, _gen(glob, GEN_ROOTKEY)) is not None:
                continue
            scale = _signed(_gen(z, GEN_SCALETUNING, _gen(glob, GEN_SCALETUNING, 100)))
            for off in users.get(ii, {0}):
                if scale + off != 0:
                    raise HotfixError(
                        f"instrument {hydra.inst[ii][0]!r} plays the changed sample "
                        f"{hydra.shdr[si]['name']!r} without an overridingRootKey and with a "
                        f"scale tuning of {scale + off}: the new root key would change its pitch")
    return checked


# ---------------------------------------------------------------------------------------------
# Building the file


def build(data, tunings, kinds, confidences, root_only):
    if hashlib.sha256(data).hexdigest() != tunings["soundfont"]["sha256"]:
        raise HotfixError("the SoundFont is not the file the tunings were measured on "
                          "(SHA-256 differs)")
    riff_end, top, lists = read_layout(data)
    hydra = Hydra(parse_pdta(data, lists))
    changes = plan(tunings, hydra.shdr, kinds, confidences, root_only)
    zones_checked = check_root_key_safe(hydra, changes) if root_only else None

    # INFO: same chunks in the same order; only INAM and ICMT change.
    info = parse_info(data, lists)
    new_info = []
    fields = {}
    for cid, body in info:
        text = body.split(b"\0", 1)[0].decode("latin-1")
        if cid == b"INAM":
            if ORIGINAL_VERSION not in text or "-fontdaw" in text:
                raise HotfixError(f"INAM {text!r} does not carry {ORIGINAL_VERSION!r} once")
            new = text.replace(ORIGINAL_VERSION, ORIGINAL_VERSION + PATCH_LEVEL, 1)
            fields["INAM"] = (text, new)
            body = info_string(new)
        elif cid == b"ICMT":
            note = ("percussion root keys set to the measured pitch"
                    if root_only else "percussion tune values adjusted")
            new = (f"{text} {FILE_LABEL}: {note}, relative to {REFERENCE} (FontDaw, {NOTE_DATE}); "
                   f"version {ORIGINAL_VERSION.lstrip('v')}{PATCH_LEVEL}.")
            if not new.isascii():
                raise HotfixError("ICMT must stay ASCII")
            if len(new.encode("utf-8")) + 1 > 65536:
                raise HotfixError("ICMT would exceed 65536 bytes")
            fields["ICMT"] = (text, new)
            body = info_string(new)
        new_info.append(chunk_bytes(cid, body))
    for need in ("INAM", "ICMT"):
        if need not in fields:
            raise HotfixError(f"the original has no {need} field")

    pd = {k: list(v) for k, v in hydra.raw.items()}
    shdr = pd[b"shdr"]
    for c in changes:
        r = bytearray(shdr[c["index"]])
        r[SHDR_ROOT_OFFSET] = c["new_root"]
        struct.pack_into("<b", r, SHDR_CORRECTION_OFFSET, c["new_correction"])
        shdr[c["index"]] = bytes(r)
    pdta = b"pdta" + b"".join(chunk_bytes(k, b"".join(pd[k])) for k in PDTA)

    out = bytearray()
    for cid, body, size, nxt in top:
        ltype = data[body:body + 4] if cid == b"LIST" else None
        if ltype == b"INFO":
            out += chunk_bytes(b"LIST", b"INFO" + b"".join(new_info))
        elif ltype == b"pdta":
            out += chunk_bytes(b"LIST", pdta)
        else:
            out += data[body - 8:nxt]   # copied as is, padding included
    result = b"RIFF" + struct.pack("<I", 4 + len(out)) + b"sfbk" + bytes(out)
    return result, changes, fields, zones_checked


# ---------------------------------------------------------------------------------------------
# The structural diff


def structure(data):
    """Every parsed part of a SoundFont, for comparison: INFO fields, the pdta records, and
    digests of the sample data and of anything outside the three lists."""
    riff_end, top, lists = read_layout(data)
    s = {"INFO": dict((cid.decode("latin-1"), body) for cid, body in parse_info(data, lists))}
    b, size = lists[b"sdta"]
    s["sdta"] = hashlib.sha256(data[b:b + size]).hexdigest()
    s["pdta"] = parse_pdta(data, lists)
    s["other"] = [cid.decode("latin-1") for cid, body, _, _ in top
                  if not (cid == b"LIST" and data[body:body + 4] in lists)]
    s["tail"] = hashlib.sha256(data[riff_end:]).hexdigest()
    return s


def diff(orig, new, changes):
    """Lines describing every difference; raises if one is not a planned change: every record
    must be unchanged and in place, apart from the planned root keys."""
    a, b = structure(orig), structure(new)
    lines, unexpected = [], []
    for part in ("sdta", "other", "tail"):
        (lines if a[part] == b[part] else unexpected).append(
            f"{part}: {'identical' if a[part] == b[part] else 'differs'}")
    for k in sorted(set(a["INFO"]) | set(b["INFO"])):
        if a["INFO"].get(k) != b["INFO"].get(k):
            old = a["INFO"].get(k, b"").split(b"\0")[0]
            new_ = b["INFO"].get(k, b"").split(b"\0")[0]
            msg = f"INFO/{k}: {old!r} -> {new_!r}"
            (lines if k in ("INAM", "ICMT") else unexpected).append(msg)
    for cid in PDTA:
        ra, rb = a["pdta"][cid], b["pdta"][cid]
        name = "pdta/" + cid.decode("latin-1")
        if cid == b"shdr":
            planned = {c["index"]: c for c in changes}
            if len(ra) != len(rb):
                unexpected.append("shdr record count differs")
                continue
            changed = 0
            for x, y in zip(shdr_records(ra), shdr_records(rb)):
                if x["raw"] == y["raw"]:
                    continue
                changed += 1
                c = planned.get(x["index"])
                rest_a = x["raw"][:SHDR_ROOT_OFFSET] + x["raw"][SHDR_CORRECTION_OFFSET + 1:]
                rest_b = y["raw"][:SHDR_ROOT_OFFSET] + y["raw"][SHDR_CORRECTION_OFFSET + 1:]
                if c is None or rest_a != rest_b or (y["root"], y["correction"]) != (
                        c["new_root"], c["new_correction"]):
                    unexpected.append(f"shdr[{x['index']}] {x['name']!r} changed unexpectedly")
                else:
                    lines.append(f"shdr[{x['index']}] {x['name']}: root {x['root']} -> "
                                 f"{y['root']}, correction {x['correction']:+d} -> "
                                 f"{y['correction']:+d} cents")
            if changed != len(changes):
                unexpected.append(f"{changed} shdr records changed, {len(changes)} planned")
            continue
        (lines if ra == rb else unexpected).append(
            f"{name}: {'identical' if ra == rb else 'differs'}")
    if unexpected:
        raise HotfixError("unexpected differences:\n  " + "\n  ".join(unexpected))
    return lines


def _note(m):
    return "C C# D D# E F F# G G# A A# B".split()[m % 12] + str(m // 12 - 1)


def report(changes, fields, diff_lines, digest_in, digest_out, zones_checked):
    out = [f"# {LABEL}: structural diff", "", f"Reference pitch: {REFERENCE}.", "",
           f"- original SHA-256: `{digest_in}`", f"- adjusted SHA-256: `{digest_out}`", "",
           "| Sample | Kind | Tune value | Root key | Measured, from the root key | Correction "
           "| Playback change |",
           "|---|---|---|---|---|---|---|"]
    for c in changes:
        out.append(f"| {c['name']} | {c['kind']} | {c['tune_value']:.2f} | {c['old_root']} → "
                   f"{c['new_root']} ({_note(c['new_root'])}) | {c['cents_off_root']:+d}¢ | "
                   f"{c['old_correction']:+d} → {c['new_correction']:+d}¢ | "
                   f"{c['playback_change_cents']:+d}¢ |")
    if zones_checked is not None:
        out += ["", f"Every instrument zone that plays a changed sample ({zones_checked} zones) "
                "sets its own root key or has a scale tuning of 0, so the new root keys do not "
                "change playback."]
    out += ["", "INFO:", ""]
    out += [f"- {k}: `{old}` → `{new}`" for k, (old, new) in fields.items()]
    out += ["", "Parsed structures compared:", "", "```"] + diff_lines + ["```", ""]
    return "\n".join(out)


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("original")
    ap.add_argument("--tunings", required=True)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--out", help="write the adjusted SoundFont here")
    g.add_argument("--check", help="verify that this file is the adjusted SoundFont")
    ap.add_argument("--kinds", default=",".join(DEFAULT_KINDS))
    ap.add_argument("--confidence", default=",".join(c.split()[0] for c in DEFAULT_CONFIDENCE),
                    help="clear, weak, noise (comma-separated)")
    ap.add_argument("--with-correction", action="store_true",
                    help="also write the pitch correction (the cents off the root key). Off by "
                         "default (owner, 30 November 2026): only the root key is written, so "
                         "playback through the existing kits does not change")
    ap.add_argument("--report", help="write the structural diff as Markdown here")
    args = ap.parse_args(argv)
    names = {"clear": "clear pitch", "weak": "weak pitch", "noise": "noise-like"}
    try:
        confidences = {names[c.strip()] for c in args.confidence.split(",") if c.strip()}
        kinds = {k.strip() for k in args.kinds.split(",") if k.strip()}
        with open(args.tunings, encoding="utf-8") as f:
            tunings = json.load(f)
        with open(args.original, "rb") as f:
            orig = f.read()
        new, changes, fields, zones_checked = build(
            orig, tunings, kinds, confidences, not args.with_correction)
        if args.check:
            with open(args.check, "rb") as f:
                if f.read() != new:
                    raise HotfixError(f"{args.check} is not the adjusted SoundFont these "
                                      "settings produce")
        lines = diff(orig, new, changes)
        if args.out:
            with open(args.out, "wb") as f:
                f.write(new)
    except KeyError as e:
        print(f"soundfont_hotfix: unknown value {e}", file=sys.stderr)
        return 2
    except (HotfixError, OSError, ValueError, struct.error, UnicodeError) as e:
        print(f"soundfont_hotfix: {e}", file=sys.stderr)
        return 1
    d_in, d_out = hashlib.sha256(orig).hexdigest(), hashlib.sha256(new).hexdigest()
    if args.report:
        with open(args.report, "w", encoding="utf-8") as f:
            f.write(report(changes, fields, lines, d_in, d_out, zones_checked))
    msg = (f"; the {zones_checked} zones that play them keep their pitch"
           if zones_checked is not None else "")
    print(f"{len(changes)} sample headers changed{msg}; INAM and ICMT changed; everything else "
          f"identical. {d_in[:12]} -> {d_out[:12]}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
