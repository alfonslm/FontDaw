#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# FontDaw — Copyright (C) 2026 FontDaw contributors
#
# Write FontDaw's adjusted copy of a SoundFont: the measured tune values from
# tools/fontdaw/sample_tunings.py written into the percussion samples' headers (the root key, the
# note nearest to the measured pitch relative to A4 = 440 Hz; with --with-correction also the
# pitch correction), a patch level added to the version in the name field, and a note appended to
# the comment. Every other byte of the file is kept. Design and the list of changed headers:
# docs/fontdaw/design/tuned-drums/sample-tunings.md, "The adjusted SoundFont".
#
# Usage:
#   python3 -I tools/fontdaw/soundfont_hotfix.py ORIGINAL --tunings JSON --out ADJUSTED
#           [--kinds kick,snare,tom] [--confidence clear] [--with-correction] [--report OUT.md]
#   python3 -I tools/fontdaw/soundfont_hotfix.py ORIGINAL --tunings JSON --check ADJUSTED
#
# --check rebuilds the adjusted file in memory and compares it byte for byte with ADJUSTED, then
# prints the structural diff. Python 3 standard library only, so a build could run it.
# The input is treated as untrusted: every chunk and record is bounds-checked.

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


def parse_shdr(data, lists):
    body, size = lists[b"pdta"]
    for cid, b, s, _ in chunks(data, body + 4, body + size):
        if cid == b"shdr":
            if s % SHDR_SIZE:
                raise HotfixError("shdr size is not a multiple of 46")
            return b, s
    raise HotfixError("missing shdr chunk")


def shdr_records(data, b, s):
    out = []
    for i in range(s // SHDR_SIZE):
        r = data[b + i * SHDR_SIZE:b + (i + 1) * SHDR_SIZE]
        name = r[:20].split(b"\0", 1)[0].decode("latin-1").strip()
        out.append(dict(index=i, name=name, root=r[SHDR_ROOT_OFFSET],
                        correction=struct.unpack_from("<b", r, SHDR_CORRECTION_OFFSET)[0],
                        raw=r))
    return out


# ---------------------------------------------------------------------------------------------
# The patch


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


def build(data, tunings, kinds, confidences, root_only):
    if hashlib.sha256(data).hexdigest() != tunings["soundfont"]["sha256"]:
        raise HotfixError("the SoundFont is not the file the tunings were measured on "
                          "(SHA-256 differs)")
    riff_end, top, lists = read_layout(data)
    sb, ss = parse_shdr(data, lists)
    records = shdr_records(data, sb, ss)
    changes = plan(tunings, records, kinds, confidences, root_only)

    # INFO: same chunks in the same order; only INAM and ICMT change.
    info = parse_info(data, lists)
    new_info = []
    fields = {}
    for cid, body in info:
        text = body.split(b"\0", 1)[0].decode("latin-1")
        if cid == b"INAM":
            if ORIGINAL_VERSION not in text or PATCH_LEVEL in text:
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

    # pdta: byte-identical except the changed shdr records.
    pdta = bytearray(data[lists[b"pdta"][0]:lists[b"pdta"][0] + lists[b"pdta"][1]])
    rel = sb - lists[b"pdta"][0]
    for c in changes:
        o = rel + c["index"] * SHDR_SIZE
        pdta[o + SHDR_ROOT_OFFSET] = c["new_root"]
        struct.pack_into("<b", pdta, o + SHDR_CORRECTION_OFFSET, c["new_correction"])

    out = bytearray()
    for cid, body, size, nxt in top:
        ltype = data[body:body + 4] if cid == b"LIST" else None
        if ltype == b"INFO":
            out += chunk_bytes(b"LIST", b"INFO" + b"".join(new_info))
        elif ltype == b"pdta":
            out += chunk_bytes(b"LIST", bytes(pdta))
        else:
            out += data[body - 8:nxt]   # copied as is, padding included
    result = b"RIFF" + struct.pack("<I", 4 + len(out)) + b"sfbk" + bytes(out)
    return result, changes, fields


# ---------------------------------------------------------------------------------------------
# The structural diff


def structure(data):
    """Every parsed part of a SoundFont, for comparison: INFO fields, each pdta chunk (shdr as
    records), and digests of the sample data and of anything outside the three lists."""
    riff_end, top, lists = read_layout(data)
    s = {"INFO": dict((cid.decode("latin-1"), body) for cid, body in parse_info(data, lists))}
    b, size = lists[b"sdta"]
    s["sdta"] = hashlib.sha256(data[b:b + size]).hexdigest()
    b, size = lists[b"pdta"]
    for cid, cb, cs, _ in chunks(data, b + 4, b + size):
        key = "pdta/" + cid.decode("latin-1")
        if cid == b"shdr":
            s[key] = shdr_records(data, cb, cs)
        else:
            s[key] = hashlib.sha256(data[cb:cb + cs]).hexdigest()
    s["other"] = [cid.decode("latin-1") for cid, body, _, _ in top
                  if not (cid == b"LIST" and data[body:body + 4] in lists)]
    s["tail"] = hashlib.sha256(data[riff_end:]).hexdigest()
    return s


def diff(orig, new, changes):
    """Lines describing every difference; raises if one is not a planned change."""
    a, b = structure(orig), structure(new)
    lines, unexpected = [], []
    if set(a) != set(b):
        unexpected.append(f"parts differ: {sorted(set(a) ^ set(b))}")
    for part in sorted(set(a) & set(b)):
        if part == "INFO":
            for k in sorted(set(a[part]) | set(b[part])):
                if a[part].get(k) != b[part].get(k):
                    old = a[part].get(k, b"").split(b"\0")[0]
                    new_ = b[part].get(k, b"").split(b"\0")[0]
                    msg = f"INFO/{k}: {old!r} -> {new_!r}"
                    (lines if k in ("INAM", "ICMT") else unexpected).append(msg)
        elif part == "pdta/shdr":
            planned = {c["index"]: c for c in changes}
            if len(a[part]) != len(b[part]):
                unexpected.append("shdr record count differs")
                continue
            for ra, rb in zip(a[part], b[part]):
                if ra["raw"] == rb["raw"]:
                    continue
                c = planned.get(ra["index"])
                rest_a = ra["raw"][:SHDR_ROOT_OFFSET] + ra["raw"][SHDR_CORRECTION_OFFSET + 1:]
                rest_b = rb["raw"][:SHDR_ROOT_OFFSET] + rb["raw"][SHDR_CORRECTION_OFFSET + 1:]
                if c is None or rest_a != rest_b or (rb["root"], rb["correction"]) != (
                        c["new_root"], c["new_correction"]):
                    unexpected.append(f"shdr[{ra['index']}] {ra['name']!r} changed unexpectedly")
                else:
                    lines.append(f"shdr[{ra['index']}] {ra['name']}: root {ra['root']} -> "
                                 f"{rb['root']}, correction {ra['correction']:+d} -> "
                                 f"{rb['correction']:+d} cents")
            changed = sum(1 for ra, rb in zip(a[part], b[part]) if ra["raw"] != rb["raw"])
            if changed != len(changes):
                unexpected.append(f"{changed} shdr records changed, {len(changes)} planned")
        elif a[part] != b[part]:
            unexpected.append(f"{part} differs")
        else:
            lines.append(f"{part}: identical")
    if unexpected:
        raise HotfixError("unexpected differences:\n  " + "\n  ".join(unexpected))
    return lines


def _note(m):
    return "C C# D D# E F F# G G# A A# B".split()[m % 12] + str(m // 12 - 1)


def report(changes, fields, diff_lines, digest_in, digest_out):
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
        new, changes, fields = build(orig, tunings, kinds, confidences,
                                     not args.with_correction)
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
    except (HotfixError, OSError, ValueError, struct.error) as e:
        print(f"soundfont_hotfix: {e}", file=sys.stderr)
        return 1
    d_in, d_out = hashlib.sha256(orig).hexdigest(), hashlib.sha256(new).hexdigest()
    if args.report:
        with open(args.report, "w", encoding="utf-8") as f:
            f.write(report(changes, fields, lines, d_in, d_out))
    print(f"{len(changes)} sample headers changed; INAM and ICMT changed; "
          f"everything else identical. {d_in[:12]} -> {d_out[:12]}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
