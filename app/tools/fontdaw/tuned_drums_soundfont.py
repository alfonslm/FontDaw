#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# FontDaw — Copyright (C) 2026 FontDaw contributors
#
# Write "FontDaw Tuned Drums", a small SoundFont of chromatic drum presets made from samples of
# MuseScore's MS Basic (FD-203): one preset per kick, tom and timpani sample with a clear pitch,
# each playing the written note at its pitch, plus a copy of MS Basic's GM Timpani. The samples
# are copied from MS Basic byte for byte (each SF3 sample is its own Ogg Vorbis stream), and each
# preset copies the zones of the kit key that plays its sample, with only the tuning, the key
# range, the pan, the exclusive class and a fixed key number changed. Design and lists:
# docs/fontdaw/design/tuned-drums/sample-tunings.md, "FontDaw Tuned Drums".
#
# Usage:
#   python3 -I tools/fontdaw/tuned_drums_soundfont.py MS_BASIC_ORIGINAL --tunings JSON \
#           --out "share/sound/FontDaw Tuned Drums.sf3" [--report OUT.md]
#   python3 -I tools/fontdaw/tuned_drums_soundfont.py MS_BASIC_ORIGINAL --tunings JSON \
#           --check "share/sound/FontDaw Tuned Drums.sf3"
#
# MS_BASIC_ORIGINAL is MuseScore's file, before FontDaw's hotfix (the JSON names its SHA-256).
# --check rebuilds the file in memory, compares it byte for byte, and repeats the proof. The proof
# parses the written file on its own and compares it with MS Basic: every sample stream and header,
# and every preset's zones. Python 3 standard library only. The input is treated as untrusted:
# every chunk, record and index is bounds-checked.

import argparse
import hashlib
import json
import os
import struct
import sys

# Run with python3 -I, which leaves the script's own directory off sys.path: the shared SoundFont
# parsing is in the sibling module, so its directory (this repository's tools/fontdaw) is added.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import soundfont_hotfix as sfh  # noqa: E402

NAME = "FontDaw Tuned Drums"     # the file's base name is the name FontDaw shows and scores store
VERSION = "0.1"
DATE = "2026-12-04"
REFERENCE = "A4 = 440 Hz"

# The presets (owner, 4 December 2026): one chromatic preset per kick, tom and timpani sample with
# a clear pitch, and MS Basic's GM Timpani, all in bank 0. FontDaw's sound menu groups them by
# kind (src/playback/qml/MuseScore/Playback/fontdawtuneddrumscategories.h). The bank and programs
# are fixed once released: a score stores "FontDaw Tuned Drums\bank\program". Programs leave room
# per kind (kicks 0-31, toms 32-95, timpani 96-127), so presets added later take free programs and
# none of these moves. Names: at most 19 ASCII characters (spec 7.2).
BANK = 0
KINDS = ("kick", "tom", "timpani")
CONFIDENCE = "clear pitch"
TUNED_PRESETS = [
    # program, preset name, sample
    (0, "Standard 3 Kick", "Std Kick 7"),
    (1, "Standard 6 Kick", "Std Kick 4"),
    (2, "Power Kick", "Power Bass Drum 2"),
    (3, "808 Kick 1", "808 Kick 1"),
    (4, "808 Kick 2", "808 Kick 2"),
    (32, "Studio Hi Tom", "Hi Studio"),
    (33, "Studio MidHi Tom", "MdHi Studio(L)"),
    (34, "Studio Mid Tom", "Md Studio(L)"),
    (35, "Studio Low Tom", "Low Studio"),
    (36, "Studio Floor Tom", "Flr Studio"),
    (37, "Studio Low Flr Tom", "Low Flr Studio"),
    (38, "Power Hi Tom", "Tom Hi"),
    (39, "Power Mid Tom", "Tom Med"),
    (40, "Power Low Tom", "Tom Low"),
    (41, "Power Floor Tom", "Tom Floor"),
    (42, "808 Tom 6", "808 Tom 6"),
    (43, "808 Tom 5", "808 Tom 5"),
    (44, "808 Tom 4", "808 Tom 4"),
    (45, "808 Tom 3", "808 Tom 3"),
    (46, "808 Tom 2", "808 Tom 2"),
    (47, "808 Tom 1", "808 Tom 1"),
    (96, "Orchestra Timpani", "Timpani 2"),
]
# Copied whole from MS Basic: (program here, MS Basic bank, MS Basic program). Already chromatic.
COPIED_PRESETS = [(97, 0, 47)]   # GM Timpani

# Left out of the tuned presets' zones: the key range (a tuned drum plays every key), the tuning
# (set from the tune value), the pan (each tuned drum has its own mixer channel), the exclusive
# class (a kit's choke groups) and a fixed key number.
DROPPED = {sfh.GEN_PAN, sfh.GEN_KEYRANGE, sfh.GEN_KEYNUM, sfh.GEN_COARSE, sfh.GEN_FINE,
           sfh.GEN_SCALETUNING, sfh.GEN_EXCLUSIVECLASS, sfh.GEN_ROOTKEY}
# Generators that make a zone sound different from key to key; a copy played over every key
# would not sound like the kit's drum. Refused rather than guessed.
REFUSED = set(sfh.GEN_KEYNUM_TO_MODENV) | set(sfh.GEN_KEYNUM_TO_VOLENV)
LINKS = (sfh.GEN_INSTRUMENT, sfh.GEN_SAMPLEID)
SAMPLE_TYPE_MONO_OGG = 0x11

SHDR_START, SHDR_END = 20, 28   # dwStart and dwEnd: byte offsets of the Ogg stream in smpl (SF3)
TERMINAL = {b"shdr": b"EOS"}


class TunedDrumsError(Exception):
    pass


# ---------------------------------------------------------------------------------------------
# Planning: which zones each preset copies


def _filtered(gens, where):
    out = []
    for op, amt in gens:
        if op in REFUSED:
            raise TunedDrumsError(f"{where}: generator {op} makes the sound depend on the key")
        if op not in DROPPED and op not in LINKS and op != sfh.GEN_VELRANGE:
            out.append((op, amt))
    return out


def _ordered(gens, keyrange, velrange, last):
    """keyRange first, velRange second, the instrument or sample last (spec 8.1.2)."""
    out = [(sfh.GEN_KEYRANGE, keyrange)] if keyrange is not None else []
    if velrange is not None:
        out.append((sfh.GEN_VELRANGE, velrange))
    return out + gens + ([last] if last else [])


def _tuning(tv):
    """Overriding root key R and fine tune F so that key k sounds at tune value + (k - R) + F/100
    = k: R is the tune value rounded, F = (R - tune value) x 100 cents. The tune value is the
    sample's own pitch with its header correction applied, so the correction is not added again."""
    root = int(round(tv))
    fine = int(round((root - tv) * 100.0))
    if not (0 <= root <= 127 and -99 <= fine <= 99):
        raise TunedDrumsError(f"tuning out of range ({root}, {fine})")
    return root, fine


def _kit_key(hydra, sname, used_by):
    """The zones of the kit key that plays the sample first: (preset global zone, preset zone,
    instrument index, instrument global zone, the instrument zones on that key)."""
    kit, key = (int(v) for v in used_by.split(":"))
    pi = hydra.preset_index(128, kit)
    if pi is None:
        raise TunedDrumsError(f"{sname}: kit 128:{kit} not found once")
    pglob, plocal = sfh._split(hydra.preset_zones(pi), sfh.GEN_INSTRUMENT)
    found = []
    for pz in plocal:
        if not sfh._in_range(sfh._gen(pz, sfh.GEN_KEYRANGE, sfh._gen(pglob, sfh.GEN_KEYRANGE)), key):
            continue
        ii = sfh._gen(pz, sfh.GEN_INSTRUMENT)
        if ii is None:
            continue    # a zone without an instrument link plays nothing
        iglob, ilocal = sfh._split(hydra.instrument_zones(ii), sfh.GEN_SAMPLEID)
        zones = [z for z in ilocal
                 if sfh._in_range(sfh._gen(z, sfh.GEN_KEYRANGE, sfh._gen(iglob, sfh.GEN_KEYRANGE)),
                                  key)]
        if zones:
            found.append((pglob, pz, ii, iglob, zones))
    if len(found) != 1:
        raise TunedDrumsError(f"{sname}: kit 128:{kit} key {key} reaches {len(found)} instruments")
    samples = {sfh._gen(z, sfh.GEN_SAMPLEID) for z in found[0][4]}
    if any(si is None or not 0 <= si < len(hydra.shdr) - 1 for si in samples):
        raise TunedDrumsError(f"{sname}: kit 128:{kit} key {key} has a zone without a valid sample")
    if len(samples) != 1 or hydra.shdr[next(iter(samples))]["name"] != sname:
        raise TunedDrumsError(f"{sname}: kit 128:{kit} key {key} plays other samples too")
    return found[0], f"128:{kit} key {key}"


def plan(tunings, hydra):
    """Every preset to write, with its zones as they will be written; sample and instrument
    links still point into MS Basic and are renumbered when the file is written."""
    want = {n for n, s in tunings["samples"].items()
            if s["kind"] in KINDS and s["confidence"] == CONFIDENCE}
    listed = [smp for _, _, smp in TUNED_PRESETS]
    if sorted(listed) != sorted(want):
        raise TunedDrumsError("TUNED_PRESETS does not list exactly the kick, tom and timpani "
                              f"samples with a clear pitch: missing {sorted(want - set(listed))}, "
                              f"extra {sorted(set(listed) - want)}")
    programs = [p for p, _, _ in TUNED_PRESETS] + [p for p, _, _ in COPIED_PRESETS]
    if len(set(programs)) != len(programs) or not all(0 <= p <= 127 for p in programs):
        raise TunedDrumsError("a program is repeated or out of range")
    presets = []
    for prog, pname, sname in TUNED_PRESETS:
        if not (pname.isascii() and 0 < len(pname) <= 19):
            raise TunedDrumsError(f"preset name {pname!r} not allowed")
        s = tunings["samples"][sname]
        (pglob, pz, ii, iglob, zones), source = _kit_key(hydra, sname, s["used_by"][0])
        si = sfh._gen(zones[0], sfh.GEN_SAMPLEID)
        root, fine = _tuning(s["tune_value"])
        tuning = [(sfh.GEN_ROOTKEY, root)] + ([(sfh.GEN_FINE, fine & 0xFFFF)] if fine else [])
        where = f"{sname} ({source})"
        inst = []
        if iglob is not None:
            inst.append((_filtered(iglob[0], where), iglob[1]))
        for z in zones:
            inst.append((_ordered(_filtered(z[0], where) + tuning, 0x7F00,
                                  sfh._gen(z, sfh.GEN_VELRANGE), (sfh.GEN_SAMPLEID, si)), z[1]))
        pzones = []
        if pglob is not None:
            pzones.append((_filtered(pglob[0], where), pglob[1]))
        pzones.append((_ordered(_filtered(pz[0], where), None, None, (sfh.GEN_INSTRUMENT, 0)),
                       pz[1]))
        presets.append(dict(program=prog, name=pname, sample=sname, kind=s["kind"],
                            tune_value=s["tune_value"], root=root, fine=fine, source=source,
                            source_instrument=hydra.inst[ii][0], layers=len(zones),
                            instruments=[(pname, inst)], preset_zones=pzones))
    for prog, bank, src in COPIED_PRESETS:
        pi = hydra.preset_index(bank, src)
        if pi is None:
            raise TunedDrumsError(f"MS Basic preset {bank}:{src} not found once")
        pzones, instruments, order = [], [], {}
        for gens, mods in hydra.preset_zones(pi):
            ii = sfh._gen((gens, mods), sfh.GEN_INSTRUMENT)
            if ii is not None:
                if not 0 <= ii < len(hydra.inst) - 1:
                    raise TunedDrumsError(f"MS Basic preset {bank}:{src}: instrument index out "
                                          "of range")
                if ii not in order:
                    order[ii] = len(instruments)
                    instruments.append((hydra.inst[ii][0], hydra.instrument_zones(ii)))
                gens = [(op, order[ii] if op == sfh.GEN_INSTRUMENT else amt) for op, amt in gens]
            pzones.append((gens, mods))
        presets.append(dict(program=prog, name=hydra.phdr[pi][0], copied=f"{bank}:{src}",
                            instruments=instruments, preset_zones=pzones))
    return sorted(presets, key=lambda p: p["program"])


# ---------------------------------------------------------------------------------------------
# Writing


def _record(name, fmt_and_values):
    """A name field (20 bytes, zero-padded ASCII) followed by packed values."""
    fmt, *values = fmt_and_values
    return name.encode("ascii").ljust(20, b"\0") + struct.pack(fmt, *values)


def build(data, tunings):
    if hashlib.sha256(data).hexdigest() != tunings["soundfont"]["sha256"]:
        raise TunedDrumsError("this is not the MS Basic file the tunings were measured on "
                              "(SHA-256 differs)")
    riff_end, top, lists = sfh.read_layout(data)
    hydra = sfh.Hydra(sfh.parse_pdta(data, lists))
    presets = plan(tunings, hydra)
    smpl_body, smpl_size = None, None
    sb, ss = lists[b"sdta"]
    for cid, b, s, _ in sfh.chunks(data, sb + 4, sb + ss):
        if cid == b"smpl":
            smpl_body, smpl_size = b, s
    if smpl_body is None:
        raise TunedDrumsError("MS Basic has no smpl chunk")

    # Samples: every sample a zone uses, in MS Basic's order, each Ogg stream copied as it is.
    used = sorted({amt for p in presets for _, zones in p["instruments"] for gens, _ in zones
                   for op, amt in gens if op == sfh.GEN_SAMPLEID})
    new_index, smpl, shdr = {}, bytearray(), []
    for si in used:
        if not 0 <= si < len(hydra.shdr) - 1:
            raise TunedDrumsError("sample index out of range")
        rec = hydra.shdr[si]["raw"]
        start, end = struct.unpack_from("<II", rec, SHDR_START)
        stype = struct.unpack_from("<H", rec, 44)[0]
        if stype != SAMPLE_TYPE_MONO_OGG:
            raise TunedDrumsError(f"sample {hydra.shdr[si]['name']!r}: type {stype}, only mono "
                                  "Ogg Vorbis samples are copied")
        if not 0 <= start < end <= smpl_size:
            raise TunedDrumsError(f"sample {hydra.shdr[si]['name']!r}: data out of range")
        new_index[si] = len(shdr)
        # Ogg loop points are relative to the sample, so only the stream's place changes.
        shdr.append(rec[:SHDR_START] + struct.pack("<II", len(smpl), len(smpl) + end - start)
                    + rec[SHDR_END:])
        smpl += data[smpl_body + start:smpl_body + end]
    shdr.append(TERMINAL[b"shdr"].ljust(sfh.SHDR_SIZE, b"\0"))

    pd = {k: [] for k in sfh.PDTA}
    for p in presets:
        first_inst = len(pd[b"inst"])
        for iname, zones in p["instruments"]:
            pd[b"inst"].append(_record(iname[:19], ("<H", len(pd[b"ibag"]))))
            for gens, mods in zones:
                pd[b"ibag"].append(struct.pack("<HH", len(pd[b"igen"]), len(pd[b"imod"])))
                pd[b"igen"] += [struct.pack("<HH", op, new_index[amt] if op == sfh.GEN_SAMPLEID
                                            else amt) for op, amt in gens]
                pd[b"imod"] += mods
        pd[b"phdr"].append(_record(p["name"], ("<HHHIII", p["program"], BANK, len(pd[b"pbag"]),
                                               0, 0, 0)))
        for gens, mods in p["preset_zones"]:
            pd[b"pbag"].append(struct.pack("<HH", len(pd[b"pgen"]), len(pd[b"pmod"])))
            pd[b"pgen"] += [struct.pack("<HH", op, first_inst + amt if op == sfh.GEN_INSTRUMENT
                                        else amt) for op, amt in gens]
            pd[b"pmod"] += mods
    pd[b"phdr"].append(_record("EOP", ("<HHHIII", 0, 0, len(pd[b"pbag"]), 0, 0, 0)))
    pd[b"pbag"].append(struct.pack("<HH", len(pd[b"pgen"]), len(pd[b"pmod"])))
    pd[b"pmod"].append(bytes(10))
    pd[b"pgen"].append(bytes(4))
    pd[b"inst"].append(_record("EOI", ("<H", len(pd[b"ibag"]))))
    pd[b"ibag"].append(struct.pack("<HH", len(pd[b"igen"]), len(pd[b"imod"])))
    pd[b"imod"].append(bytes(10))
    pd[b"igen"].append(bytes(4))
    pd[b"shdr"] = shdr
    for k, recs in pd.items():
        if len(recs) > 0xFFFF:
            raise TunedDrumsError(f"{k!r} would exceed 65535 records")

    # INFO: the format and engine fields as in MS Basic; the name, the credit and a note.
    info = dict((cid, body) for cid, body in sfh.parse_info(data, lists))
    if b"ifil" not in info or b"isng" not in info or b"ICOP" not in info:
        raise TunedDrumsError("MS Basic lacks ifil, isng or ICOP")
    icop = info[b"ICOP"].split(b"\0", 1)[0].decode("latin-1")
    fields = [
        (b"ifil", info[b"ifil"]),
        (b"isng", info[b"isng"]),
        (b"INAM", f"{NAME} v{VERSION}"),
        (b"IENG", "FontDaw contributors, from MuseScore's MS Basic (see the licence file)"),
        (b"ICRD", DATE),
        (b"ICOP", f"{icop}; FontDaw changes 2026 FontDaw contributors"),
        (b"ICMT", f"Chromatic drum presets made from samples of MuseScore's MS Basic 0.2 "
                  f"(MuseScore_General by S. Christian Collins, FluidR3Mono by Michael Cowgill, "
                  f"FluidR3 by Frank Wen): one per kick, tom and timpani sample with a clear "
                  f"pitch, tuned relative to {REFERENCE}, and MS Basic's Timpani. Released under "
                  f"the MIT license; see \"{NAME}_License.md\". Version {VERSION}."),
        (b"ISFT", "FontDaw tools/fontdaw/tuned_drums_soundfont.py"),
    ]
    info_body = b""
    for cid, v in fields:
        if isinstance(v, str):
            if not v.isascii():
                raise TunedDrumsError(f"{cid!r} must be ASCII")
            v = sfh.info_string(v)
        info_body += sfh.chunk_bytes(cid, v)
    body = (sfh.chunk_bytes(b"LIST", b"INFO" + info_body)
            + sfh.chunk_bytes(b"LIST", b"sdta" + sfh.chunk_bytes(b"smpl", bytes(smpl)))
            + sfh.chunk_bytes(b"LIST", b"pdta" + b"".join(sfh.chunk_bytes(k, b"".join(pd[k]))
                                                         for k in sfh.PDTA)))
    return b"RIFF" + struct.pack("<I", 4 + len(body)) + b"sfbk" + body, presets


# ---------------------------------------------------------------------------------------------
# The proof: the written file, parsed on its own, against MS Basic


def _without(gens, ops):
    return sorted((op, amt) for op, amt in gens if op not in ops)


def prove(orig, new, tunings):
    """Checks that the written file is what this note says it is, from the file itself. Returns
    report lines; raises on any difference."""
    _, _, ol = sfh.read_layout(orig)
    _, _, nl = sfh.read_layout(new)
    oh, nh = sfh.Hydra(sfh.parse_pdta(orig, ol)), sfh.Hydra(sfh.parse_pdta(new, nl))

    def smpl(data, lists):
        b, s = lists[b"sdta"]
        for cid, cb, cs, _ in sfh.chunks(data, b + 4, b + s):
            if cid == b"smpl":
                return cb, cs
        raise TunedDrumsError("no smpl chunk")
    ob, _ = smpl(orig, ol)
    nb, ns = smpl(new, nl)
    by_name = {}
    for r in oh.shdr[:-1]:
        by_name.setdefault(r["name"], []).append(r)
    errors, lines = [], []

    # INFO: the format version and the engine as in MS Basic.
    oi = dict(sfh.parse_info(orig, ol))
    ni_ = dict(sfh.parse_info(new, nl))
    for cid in (b"ifil", b"isng"):
        if cid not in oi or ni_.get(cid) != oi[cid]:
            errors.append(f"INFO {cid.decode()} differs from MS Basic's")
    lines.append("INFO: ifil and isng as in MS Basic")

    # Generator order (spec 8.1.2): keyRange first, velRange next, the sample or instrument last.
    def order_ok(gens, last):
        ops = [op for op, _ in gens]
        if sfh.GEN_KEYRANGE in ops and ops.index(sfh.GEN_KEYRANGE) != 0:
            return False
        if sfh.GEN_VELRANGE in ops:
            vi = ops.index(sfh.GEN_VELRANGE)
            if vi != (1 if sfh.GEN_KEYRANGE in ops else 0):
                return False
        if last in ops and ops.index(last) != len(ops) - 1:
            return False
        return all(ops.count(op) == 1 for op in ops)
    bad = []
    for pi in range(len(nh.phdr) - 1):
        for gens, _ in nh.preset_zones(pi):
            if not order_ok(gens, sfh.GEN_INSTRUMENT):
                bad.append(f"preset {nh.phdr[pi][0]!r}")
    for ii in range(len(nh.inst) - 1):
        for gens, _ in nh.instrument_zones(ii):
            if not order_ok(gens, sfh.GEN_SAMPLEID):
                bad.append(f"instrument {nh.inst[ii][0]!r}")
    if bad:
        errors.append("generators out of the specification's order in " + ", ".join(sorted(set(bad))))
    lines.append("every zone: keyRange first, velRange next, the instrument or sample last, no "
                 "generator twice")

    # Samples: each stream byte-identical to MS Basic's, each header identical but its offsets.
    covered = 0
    for r in nh.shdr[:-1]:
        src = by_name.get(r["name"], [])
        if len(src) != 1:
            errors.append(f"sample {r['name']!r} is not in MS Basic exactly once")
            continue
        o = src[0]["raw"]
        os_, oe = struct.unpack_from("<II", o, SHDR_START)
        ns_, ne = struct.unpack_from("<II", r["raw"], SHDR_START)
        if not 0 <= ns_ < ne <= ns:
            errors.append(f"sample {r['name']!r}: data out of range")
            continue
        if new[nb + ns_:nb + ne] != orig[ob + os_:ob + oe]:
            errors.append(f"sample {r['name']!r}: stream differs from MS Basic's")
        if o[:SHDR_START] + o[SHDR_END:] != r["raw"][:SHDR_START] + r["raw"][SHDR_END:]:
            errors.append(f"sample {r['name']!r}: header differs beyond its offsets")
        covered += ne - ns_
    if covered != ns:
        errors.append(f"smpl holds {ns - covered} bytes that belong to no sample")
    lines.append(f"{len(nh.shdr) - 1} samples: each Ogg stream byte-identical to MS Basic's, each "
                 f"header identical apart from its offsets; smpl holds nothing else ({ns} bytes)")

    def sample_name(h, si):
        return h.shdr[si]["name"] if 0 <= si < len(h.shdr) - 1 else None

    def zones_of(h, pi):
        """(preset zones, {instrument index: zones}) with links resolved to names."""
        out, insts = [], {}
        for gens, mods in h.preset_zones(pi):
            ii = sfh._gen((gens, mods), sfh.GEN_INSTRUMENT)
            if ii is not None and ii not in insts:
                insts[ii] = [([(op, sample_name(h, a) if op == sfh.GEN_SAMPLEID else a)
                               for op, a in g], m) for g, m in h.instrument_zones(ii)]
            out.append((gens, mods, ii))
        return out, insts

    tuned = {p: (n, s) for p, n, s in TUNED_PRESETS}
    copied = {p: (b, s) for p, b, s in COPIED_PRESETS}
    seen = set()
    for pi, (pname, prog, bank, _) in enumerate(nh.phdr[:-1]):
        seen.add(prog)
        if bank != BANK:
            errors.append(f"{pname}: bank {bank}")
            continue
        new_zones, new_insts = zones_of(nh, pi)
        if prog in copied:
            b, s = copied[prog]
            opi = oh.preset_index(b, s)
            old_zones, old_insts = zones_of(oh, opi)
            same = (pname == oh.phdr[opi][0] and len(new_zones) == len(old_zones)
                    and all(_without(ng, {sfh.GEN_INSTRUMENT}) == _without(og, {sfh.GEN_INSTRUMENT})
                            and nm == om and new_insts.get(ni) == old_insts.get(oi)
                            for (ng, nm, ni), (og, om, oi) in zip(new_zones, old_zones)))
            if not same:
                errors.append(f"{prog} {pname}: not identical to MS Basic {b}:{s}")
            else:
                lines.append(f"{bank}:{prog} {pname}: identical to MS Basic {b}:{s} (zones, "
                             f"generators, modulators, samples), apart from its links")
            continue
        if prog not in tuned or tuned[prog][0] != pname:
            errors.append(f"unexpected preset {bank}:{prog} {pname!r}")
            continue
        sname = tuned[prog][1]
        s = tunings["samples"][sname]
        (pglob, pz, oi, iglob, zones), source = _kit_key(oh, sname, s["used_by"][0])
        root, fine = _tuning(s["tune_value"])
        # Preset level: the kit's global zone and key zone, without the dropped generators.
        want_p = ([_without(pglob[0], DROPPED | set(LINKS) | {sfh.GEN_VELRANGE})]
                  if pglob else []) + [_without(pz[0], DROPPED | set(LINKS) | {sfh.GEN_VELRANGE})]
        got_p = [_without(g, set(LINKS)) for g, _, _ in new_zones]
        mods_ok = [m for _, m, _ in new_zones] == ([pglob[1]] if pglob else []) + [pz[1]]
        # Instrument level: one instrument; its global zone and one zone per velocity layer.
        ni = [i for _, _, i in new_zones if i is not None]
        if got_p != want_p or not mods_ok or len(set(ni)) != 1:
            errors.append(f"{prog} {pname}: preset zones differ from {source}")
            continue
        got_i = new_insts[ni[0]]
        want_i = ([(_without(iglob[0], DROPPED | set(LINKS) | {sfh.GEN_VELRANGE}), iglob[1])]
                  if iglob else [])
        for z in zones:
            g = _without(z[0], DROPPED | set(LINKS) | {sfh.GEN_VELRANGE})
            g += [(sfh.GEN_KEYRANGE, 0x7F00), (sfh.GEN_ROOTKEY, root), (sfh.GEN_SAMPLEID, sname)]
            if fine:
                g.append((sfh.GEN_FINE, fine & 0xFFFF))
            if sfh._gen(z, sfh.GEN_VELRANGE) is not None:
                g.append((sfh.GEN_VELRANGE, sfh._gen(z, sfh.GEN_VELRANGE)))
            want_i.append((sorted(g, key=lambda x: (x[0], str(x[1]))), z[1]))
        got_i = [(sorted(g, key=lambda x: (x[0], str(x[1]))), m) for g, m in got_i]
        if got_i != want_i:
            errors.append(f"{prog} {pname}: instrument zones differ from {source}")
            continue
        lines.append(f"{bank}:{prog} {pname}: the zones of {source} ({len(zones)} velocity "
                     f"layer{'s' if len(zones) > 1 else ''}), all keys, root key {root}, fine "
                     f"{fine:+d} cents; nothing else changed but the pan, exclusive class and "
                     f"key number dropped")
    missing = (set(tuned) | set(copied)) - seen
    if missing:
        errors.append(f"presets missing: {sorted(missing)}")
    if errors:
        raise TunedDrumsError("the written file is not as planned:\n  " + "\n  ".join(errors))
    return lines


def report(presets, lines, digest_in, digest_out, size):
    out = [f"# {NAME} v{VERSION}", "",
           f"- MS Basic (original) SHA-256: `{digest_in}`",
           f"- {NAME}.sf3 SHA-256: `{digest_out}` ({size} bytes)", "",
           "| Program | Preset | Sample | Kind | Tune value | Root key | Fine tune | Copied from "
           "| Velocity layers |", "|---|---|---|---|---|---|---|---|---|"]
    for p in presets:
        if "copied" in p:
            out.append(f"| {p['program']} | {p['name']} | (MS Basic's preset, whole) | timpani "
                       f"| – | – | – | MS Basic {p['copied']} | – |")
        else:
            out.append(f"| {p['program']} | {p['name']} | {p['sample']} | {p['kind']} | "
                       f"{p['tune_value']:.2f} | {p['root']} ({sfh._note(p['root'])}) | "
                       f"{p['fine']:+d}¢ | {p['source']} ({p['source_instrument']}) | "
                       f"{p['layers']} |")
    out += ["", "Proof (the written file, parsed on its own, against MS Basic):", "", "```"]
    out += lines + ["```", ""]
    return "\n".join(out)


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("original", help="MuseScore's MS Basic, before FontDaw's hotfix")
    ap.add_argument("--tunings", required=True)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--out", help=f"write {NAME}.sf3 here")
    g.add_argument("--check", help=f"verify that this file is {NAME}.sf3 as this script makes it")
    ap.add_argument("--report", help="write the preset table and the proof as Markdown here")
    args = ap.parse_args(argv)
    try:
        with open(args.tunings, encoding="utf-8") as f:
            tunings = json.load(f)
        with open(args.original, "rb") as f:
            orig = f.read()
        new, presets = build(orig, tunings)
        if args.check:
            with open(args.check, "rb") as f:
                if f.read() != new:
                    raise TunedDrumsError(f"{args.check} is not the file this script makes")
        lines = prove(orig, new, tunings)
        if args.out:
            with open(args.out, "wb") as f:
                f.write(new)
    except KeyError as e:
        print(f"tuned_drums_soundfont: missing value {e}", file=sys.stderr)
        return 2
    except (TunedDrumsError, sfh.HotfixError, OSError, ValueError, struct.error,
            UnicodeError) as e:
        print(f"tuned_drums_soundfont: {e}", file=sys.stderr)
        return 1
    d_in, d_out = hashlib.sha256(orig).hexdigest(), hashlib.sha256(new).hexdigest()
    if args.report:
        with open(args.report, "w", encoding="utf-8") as f:
            f.write(report(presets, lines, d_in, d_out, len(new)))
    print(f"{NAME} v{VERSION}: {len(presets)} presets, proof passed. {len(new)} bytes, "
          f"{d_out[:12]}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
