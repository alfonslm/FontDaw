#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# FontDaw — Copyright (C) 2026 FontDaw contributors
#
# Measure a base pitch ("tune value") for the drum and cymbal samples of a SoundFont's
# percussion presets (bank 128), for the tuned-drums feature (FD-203), and for the kinds tuned by
# default (kicks, toms, timpani) the timing of the attack: the attack peak, where the attack ends
# and how long a crossfade into the decay should be. Design and results:
# docs/fontdaw/design/tuned-drums/sample-tunings.md.
#
# Usage:
#   python3 -I tools/fontdaw/sample_tunings.py SOUNDFONT --json OUT.json [--markdown OUT.md]
#                                             [--version-label LABEL]
#
# Reads SF2 (16-bit PCM) and SF3 (MuseScore's Ogg Vorbis variant) files. The SoundFont is
# treated as untrusted input: it is only parsed, every offset is bounds-checked, compressed
# samples are decoded in memory and nothing is written next to it or extracted to disk.
#
# Needs numpy, and soundfile (libsndfile, for Ogg Vorbis) for SF3 files; both from PyPI.
# Deterministic: the same SoundFont and package versions give the same output.

import argparse
import hashlib
import io
import json
import math
import os
import struct
import sys

import numpy as np

# Change only this line to move the mapping's label (the owner's name for it; see FD-203).
DEFAULT_VERSION_LABEL = "FontDaw Hotfix №2"
SCRIPT_FORMAT = 4

NOTE_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]

# GM percussion keys that are drums or cymbals, with their kind and the frequency range in
# which the "dominant pitch" is looked for. The ranges keep the search on the musically useful
# mode: a kick's fundamental, a tom's or snare's shell mode. Cymbals and hi-hats have no
# fundamental; their range is the one in which a user would write a tuned cymbal (about C4 to
# B6), so the tune value is the strongest partial there and a shift to the written note stays
# small. The strongest partial anywhere is recorded as well.
KINDS = {
    "kick":   (30.0, 160.0),
    "snare":  (100.0, 450.0),
    "tom":    (40.0, 450.0),
    "timpani": (60.0, 260.0),
    "hihat":  (250.0, 2000.0),
    "cymbal": (250.0, 2000.0),
}

GM_DRUMS = {
    35: ("Acoustic Bass Drum", "kick"),
    36: ("Bass Drum 1", "kick"),
    38: ("Acoustic Snare", "snare"),
    40: ("Electric Snare", "snare"),
    41: ("Low Floor Tom", "tom"),
    42: ("Closed Hi-Hat", "hihat"),
    43: ("High Floor Tom", "tom"),
    44: ("Pedal Hi-Hat", "hihat"),
    45: ("Low Tom", "tom"),
    46: ("Open Hi-Hat", "hihat"),
    47: ("Low-Mid Tom", "tom"),
    48: ("Hi-Mid Tom", "tom"),
    49: ("Crash Cymbal 1", "cymbal"),
    50: ("High Tom", "tom"),
    51: ("Ride Cymbal 1", "cymbal"),
    52: ("Chinese Cymbal", "cymbal"),
    53: ("Ride Bell", "cymbal"),
    55: ("Splash Cymbal", "cymbal"),
    57: ("Crash Cymbal 2", "cymbal"),
    59: ("Ride Cymbal 2", "cymbal"),
}

# Kinds that are tuned by default (owner, 30 November 2026): kicks, toms and timpani. Snares and
# hi-hats count as untuned, and a cymbal is tuned only where the user makes it a tuned cymbal, so
# their values are kept as data but marked as not used by default.
TUNED_BY_DEFAULT = {"kick", "tom", "timpani"}

# The settled pitch: where the note's pitch ends up, read later in the note than the tune value.
SETTLED_FROM_S = 0.15     # start this long after the envelope peak
SETTLED_END_DB = -40      # until the envelope has fallen this far below its peak
SETTLED_MAX_S = 3.0       # and at most this long after the peak
SETTLED_SEARCH_CENTS = 400  # follow the peak within this distance of the tune value

# The GS/GM2 Orchestra kit (bank 128, program 48) puts timpani on keys 41-53.
ORCHESTRA_PROGRAM = 48
TIMPANI_KEYS = range(41, 54)
# Marching kits do not follow the GM key layout (their keys are snare, tenor and bass strokes),
# so they are left out; see the design note, "Limits".
NON_GM_PROGRAMS = {56, 57, 58, 59, 95, 96}

VELOCITY = 100          # the zone chosen per key is the one that covers this velocity
ANALYSIS_SECONDS = 0.6  # longest window analysed after the attack
SKIP_SECONDS = 0.015    # transient skipped after the envelope peak

# The attack's timing (owner requirement for the tuned drums' playback, 4 December 2026; design
# section 6.1, "The attack keeps its timing"): measured for the kinds tuned by default, in
# milliseconds from the start of the sample. See the design note, "Method", "Attack timing".
TIMING_MIN_WINDOW_S = 0.005   # the envelope: RMS over one period of the tune value, at least this
TIMING_FIT_FROM_S = 0.06      # the decay line is fitted from this long after the attack peak ...
TIMING_FIT_END_DB = -30       # ... until the envelope has fallen this far below the peak ...
TIMING_FIT_MAX_S = 0.6        # ... or at most this long after it
TIMING_FIT_MIN_S = 0.03       # a shorter stretch gives no line
TIMING_EXCESS_DB = 3.0        # the body of the attack ends within this of the decay line
TIMING_ATTACK_MAX_S = 0.1     # the attack ends at most this long after its peak
CLICK_MIN_HZ = 1000.0         # the click: the band above this, or above 8 times the tune value
CLICK_F0_FACTOR = 8.0
CLICK_WINDOW_S = 0.002        # envelope window for the click
CLICK_SEARCH_S = 0.005        # the click is looked for up to this long after the attack peak
CLICK_END_DB = -20            # the click is over when its band has fallen this far
CLICK_CLEAR_DB = -12.0        # a distinct click: its band at most this far below the whole signal
CLICK_CLEAR_S = 0.03          # a clear transient: a distinct click over within this long
CROSSFADE_MS = {"clear": 10, "soft": 20, "unclear": 40}

# Generator numbers (SoundFont 2.04, section 8.1.2).
GEN_KEYRANGE, GEN_VELRANGE = 43, 44
GEN_INSTRUMENT, GEN_SAMPLEID = 41, 53
GEN_COARSE, GEN_FINE, GEN_SCALETUNING, GEN_ROOTKEY = 51, 52, 56, 58


class SoundFontError(Exception):
    pass


def note_name(midi):
    if not 0 <= midi <= 127:
        return "–"   # 255 in a sample header means "unpitched"
    return f"{NOTE_NAMES[midi % 12]}{midi // 12 - 1}"


def freq_to_note(freq):
    """Nearest MIDI note and the cents off it (A4 = 440 Hz)."""
    m = 69.0 + 12.0 * math.log2(freq / 440.0)
    n = int(round(m))
    return n, round((m - n) * 100.0, 1)


def midi_to_freq(m):
    return 440.0 * 2.0 ** ((m - 69.0) / 12.0)


# ---------------------------------------------------------------------------------------------
# SoundFont parsing


def _chunks(data, start, end):
    off = start
    while off + 8 <= end:
        cid = data[off:off + 4]
        size = struct.unpack_from("<I", data, off + 4)[0]
        body = off + 8
        if body + size > end:
            raise SoundFontError(f"chunk {cid!r} at {off} runs past its parent")
        yield cid, body, size
        off = body + size + (size & 1)


def _records(data, off, size, fmt):
    rec = struct.calcsize(fmt)
    if size % rec:
        raise SoundFontError(f"record table of size {size} is not a multiple of {rec}")
    return [struct.unpack_from(fmt, data, off + i * rec) for i in range(size // rec)]


def _name(raw):
    return raw.split(b"\0", 1)[0].decode("latin-1").strip()


def parse_soundfont(data):
    if len(data) < 12 or data[:4] != b"RIFF" or data[8:12] != b"sfbk":
        raise SoundFontError("not a RIFF sfbk file")
    riff_end = min(len(data), 8 + struct.unpack_from("<I", data, 4)[0])
    sf = {"info": {}, "smpl": None}
    pdta = {}
    for cid, body, size in _chunks(data, 12, riff_end):
        if cid != b"LIST" or size < 4:
            continue
        ltype = data[body:body + 4]
        for sub, sbody, ssize in _chunks(data, body + 4, body + size):
            if ltype == b"INFO":
                if sub == b"ifil" and ssize >= 4:
                    sf["info"]["ifil"] = "%d.%02d" % struct.unpack_from("<HH", data, sbody)
                elif ssize:
                    sf["info"][sub.decode("latin-1")] = _name(data[sbody:sbody + ssize])
            elif ltype == b"sdta" and sub == b"smpl":
                sf["smpl"] = (sbody, ssize)
            elif ltype == b"pdta":
                pdta[sub] = (sbody, ssize)
    need = [b"phdr", b"pbag", b"pgen", b"inst", b"ibag", b"igen", b"shdr"]
    for k in need:
        if k not in pdta:
            raise SoundFontError(f"missing {k!r} chunk")
    if sf["smpl"] is None:
        raise SoundFontError("missing smpl chunk")

    phdr = [(_name(r[0]), r[1], r[2], r[3]) for r in _records(data, *pdta[b"phdr"], "<20sHHH12x")]
    pbag = _records(data, *pdta[b"pbag"], "<HH")
    pgen = _records(data, *pdta[b"pgen"], "<HH")
    inst = [(_name(r[0]), r[1]) for r in _records(data, *pdta[b"inst"], "<20sH")]
    ibag = _records(data, *pdta[b"ibag"], "<HH")
    igen = _records(data, *pdta[b"igen"], "<HH")
    shdr = [
        dict(name=_name(r[0]), start=r[1], end=r[2], loop_start=r[3], loop_end=r[4],
             rate=r[5], root_key=r[6], correction=r[7], link=r[8], type=r[9])
        for r in _records(data, *pdta[b"shdr"], "<20sIIIIIBbHH")
    ]
    sf.update(phdr=phdr, pbag=pbag, pgen=pgen, inst=inst, ibag=ibag, igen=igen, shdr=shdr)
    return sf


def _zones(hdr_bag_index, nxt_bag_index, bags, gens):
    """Zones of one preset or instrument, as dicts of generator -> raw amount; the global zone
    (first zone without the terminal generator) is returned separately."""
    zones = []
    for b in range(hdr_bag_index, nxt_bag_index):
        if b + 1 >= len(bags):
            raise SoundFontError("bag index out of range")
        g0, g1 = bags[b][0], bags[b + 1][0]
        if not (0 <= g0 <= g1 <= len(gens)):
            raise SoundFontError("generator index out of range")
        zones.append({op: amt for op, amt in gens[g0:g1]})
    return zones


def _range(amount):
    return amount & 0xFF, (amount >> 8) & 0xFF


def _signed(amount):
    return amount - 0x10000 if amount >= 0x8000 else amount


def _split_global(zones, terminal):
    glob = {}
    if zones and terminal not in zones[0]:
        glob, zones = zones[0], zones[1:]
    return glob, [z for z in zones if terminal in z]


def _in(rng, v):
    return rng is None or rng[0] <= v <= rng[1]


def resolve(sf, bank, program, key, velocity):
    """The sample zones that sound for one note: list of dicts with the sample index and the
    tuning generators that apply (instrument values plus preset offsets)."""
    phdr = sf["phdr"]
    idx = [i for i, p in enumerate(phdr[:-1]) if p[2] == bank and p[1] == program]
    if not idx:
        return None
    i = idx[0]
    pz = _zones(phdr[i][3], phdr[i + 1][3], sf["pbag"], sf["pgen"])
    pglob, pzones = _split_global(pz, GEN_INSTRUMENT)
    out = []
    for z in pzones:
        g = {**pglob, **z}
        kr = _range(g[GEN_KEYRANGE]) if GEN_KEYRANGE in g else None
        vr = _range(g[GEN_VELRANGE]) if GEN_VELRANGE in g else None
        if not (_in(kr, key) and _in(vr, velocity)):
            continue
        ii = g[GEN_INSTRUMENT]
        if ii + 1 >= len(sf["inst"]):
            raise SoundFontError("instrument index out of range")
        iz = _zones(sf["inst"][ii][1], sf["inst"][ii + 1][1], sf["ibag"], sf["igen"])
        iglob, izones = _split_global(iz, GEN_SAMPLEID)
        for zz in izones:
            h = {**iglob, **zz}
            kr2 = _range(h[GEN_KEYRANGE]) if GEN_KEYRANGE in h else None
            vr2 = _range(h[GEN_VELRANGE]) if GEN_VELRANGE in h else None
            if not (_in(kr2, key) and _in(vr2, velocity)):
                continue
            si = h[GEN_SAMPLEID]
            if si >= len(sf["shdr"]) - 1:
                raise SoundFontError("sample index out of range")
            s = sf["shdr"][si]
            # Preset-level tuning generators are offsets added to the instrument's (spec 9.4).
            coarse = _signed(h.get(GEN_COARSE, 0)) + _signed(g.get(GEN_COARSE, 0))
            fine = _signed(h.get(GEN_FINE, 0)) + _signed(g.get(GEN_FINE, 0))
            scale = _signed(h.get(GEN_SCALETUNING, 100)) + _signed(g.get(GEN_SCALETUNING, 0))
            root = h.get(GEN_ROOTKEY, 0xFFFF)
            root = s["root_key"] if root in (0xFFFF, -1) or root > 127 else root
            out.append(dict(sample=si, instrument=sf["inst"][ii][0], coarse=coarse, fine=fine,
                            scale_tuning=scale, zone_root_key=root))
    return out


def load_sample(data, sf, si):
    """Mono float32 audio of sample si and its rate. SF3 samples (type bit 0x10) are Ogg Vorbis
    streams whose start/end are byte offsets into smpl; SF2 samples are 16-bit PCM frames."""
    s = sf["shdr"][si]
    base, size = sf["smpl"]
    if s["type"] & 0x10:
        lo, hi = s["start"], s["end"]
        if not (0 <= lo < hi <= size):
            raise SoundFontError(f"sample {s['name']!r}: compressed data out of range")
        import soundfile  # only needed for SF3
        audio, rate = soundfile.read(io.BytesIO(data[base + lo:base + hi]), dtype="float32",
                                     always_2d=True)
        if rate <= 0 or audio.shape[0] == 0:
            raise SoundFontError(f"sample {s['name']!r}: empty or without a sample rate")
        return audio[:, 0], rate
    lo, hi = s["start"] * 2, s["end"] * 2
    if not (0 <= lo < hi <= size):
        raise SoundFontError(f"sample {s['name']!r}: PCM data out of range")
    if s["rate"] <= 0:
        raise SoundFontError(f"sample {s['name']!r}: no sample rate")
    pcm = np.frombuffer(data, dtype="<i2", count=(hi - lo) // 2, offset=base + lo)
    return pcm.astype(np.float32) / 32768.0, s["rate"]


# ---------------------------------------------------------------------------------------------
# Pitch analysis


def _local_peaks(freqs, mag, lo, hi):
    """Indices of the true local maxima of mag inside [lo, hi], strongest first. A maximum at
    the edge of the band is a slope, not a peak, and is left out."""
    idx = np.flatnonzero((freqs > lo) & (freqs < hi))
    if idx.size < 3:
        return []
    m = mag[idx]
    inner = (m[1:-1] > m[:-2]) & (m[1:-1] >= m[2:])
    peaks = idx[1:-1][inner]
    return list(peaks[np.argsort(mag[peaks])[::-1]])


def _interp(mag, k, bin_hz):
    """Sub-bin frequency of peak k by parabolic interpolation on the log magnitude."""
    if 0 < k < len(mag) - 1:
        a, b, c = (math.log(mag[k - 1] + 1e-12), math.log(mag[k] + 1e-12),
                   math.log(mag[k + 1] + 1e-12))
        den = a - 2 * b + c
        delta = 0.5 * (a - c) / den if den < 0 else 0.0
        return (k + max(-0.5, min(0.5, delta))) * bin_hz
    return k * bin_hz


def _spectrum(x, rate, nfft):
    mag = np.abs(np.fft.rfft(x * np.hanning(len(x)), n=nfft))
    return np.fft.rfftfreq(nfft, 1.0 / rate), mag


def _cents(f, ref):
    return 1200.0 * math.log2(f / ref)


def analyse(audio, rate, kind):
    """Dominant pitch in the kind's range over the attack-to-decay window.

    The window starts SKIP_SECONDS after the envelope peak and ends where the envelope has
    fallen 30 dB, or after ANALYSIS_SECONDS. The dominant pitch is the strongest true peak of
    the window's spectrum in the kind's range. The numbers the confidence rests on:
    - prominence: that peak over the median of the range, in dB;
    - flatness: spectral flatness of the range (0 tonal .. 1 white noise);
    - stability: the share of the window's energy in short frames whose own strongest peak
      lies within 150 cents of the dominant pitch;
    - glide: how far the peak near the dominant pitch moves from the first to the last frame
      (drums fall in pitch as they decay; a glide alone does not make a pitch unclear)."""
    lo, hi = KINDS[kind]
    x = np.asarray(audio, dtype=np.float64)
    if len(x) < 256 or not np.any(x):
        return None
    hop = max(1, int(rate * 0.005))
    env = np.sqrt(np.convolve(x * x, np.ones(hop) / hop, mode="same"))
    peak_i = int(np.argmax(env))
    start = min(len(x) - 1, peak_i + int(rate * SKIP_SECONDS))
    below = np.flatnonzero(env[start:] < env[peak_i] * 10 ** (-30 / 20))
    end = start + (int(below[0]) if below.size else len(x) - start)
    end = min(end, start + int(rate * ANALYSIS_SECONDS), len(x))
    # At least four periods of the range's lowest frequency, so a kick is resolved.
    end = min(len(x), max(end, start + int(rate * 4.0 / lo)))
    seg = x[start:end]
    if len(seg) < 256:
        return None
    nfft = 1 << (int(math.ceil(math.log2(max(len(seg), 2 * rate)))) + 1)
    freqs, mag = _spectrum(seg, rate, nfft)
    bin_hz = freqs[1] - freqs[0]
    peaks = _local_peaks(freqs, mag, lo, hi)
    if not peaks:
        return None
    k = peaks[0]
    f0 = _interp(mag, k, bin_hz)
    band = (freqs >= lo) & (freqs <= hi)
    bm = mag[band]
    prominence = 20 * math.log10((mag[k] + 1e-12) / (np.median(bm) + 1e-12))
    p = bm.astype(np.float64) ** 2 + 1e-20
    flatness = float(np.exp(np.mean(np.log(p))) / np.mean(p))

    # Frames: long enough for four periods of the range's lowest frequency, hop 10 ms.
    flen = min(len(seg), max(int(rate * 0.04), int(rate * 4.0 / lo)))
    fhop = max(1, int(rate * 0.01))
    on, total, track = 0.0, 0.0, []
    for s0 in range(0, len(seg) - flen + 1, fhop):
        fr = seg[s0:s0 + flen]
        e = float(np.sum(fr * fr))
        fh, mh = _spectrum(fr, rate, nfft)
        fp = _local_peaks(fh, mh, lo, hi)
        if not fp:
            continue
        total += e
        if abs(_cents(_interp(mh, fp[0], bin_hz), f0)) <= 150:
            on += e
        near = [q for q in fp if abs(_cents(max(fh[q], 1e-9), f0)) <= 300]
        if near:
            track.append((e, _interp(mh, near[0], bin_hz)))
    stability = round(on / total, 2) if total > 0 else None
    glide = None
    if len(track) >= 2:
        emax = max(e for e, _ in track)
        loud = [f for e, f in track if e >= emax * 0.01]   # frames within 20 dB of the loudest
        if len(loud) >= 2:
            glide = round(_cents(loud[-1], loud[0]), 1)

    alt = None
    if len(peaks) > 1:
        # The strongest peak more than a semitone away, as an alternative for cymbals.
        for q in peaks[1:]:
            fq = _interp(mag, q, bin_hz)
            if abs(_cents(fq, f0)) > 100:
                alt = (round(fq, 2), round(20 * math.log10(mag[q] / mag[k]), 1))
                break
    # A second method: autocorrelation of the same window. It is prone to octave errors (it
    # often finds twice the period), so the comparison is folded into one octave.
    acf_hz = acf_diff = None
    if kind not in ("hihat", "cymbal"):
        wseg = seg * np.hanning(len(seg))
        n2 = 1 << int(math.ceil(math.log2(2 * len(wseg))))
        ac = np.fft.irfft(np.abs(np.fft.rfft(wseg, n2)) ** 2)[: len(wseg)]
        l0, l1 = int(rate / hi), min(int(rate / lo) + 1, len(ac) - 1)
        if l1 > l0 + 2:
            lag = l0 + int(np.argmax(ac[l0:l1]))
            if 0 < lag < len(ac) - 1:
                a1, b1, c1 = ac[lag - 1], ac[lag], ac[lag + 1]
                den = a1 - 2 * b1 + c1
                lag = lag + (max(-0.5, min(0.5, 0.5 * (a1 - c1) / den)) if den < 0 else 0.0)
            acf_hz = round(rate / lag, 2)
            d = _cents(acf_hz, f0)
            acf_diff = round((d + 600.0) % 1200.0 - 600.0, 1)
    # The strongest peak anywhere from 30 Hz to 12 kHz, for reference.
    wide = _local_peaks(freqs, mag, 30.0, min(12000.0, rate / 2 - 1))
    return dict(freq=f0, prominence_db=round(prominence, 1), flatness=round(flatness, 3),
                stability=stability, glide_cents=glide,
                acf_hz=acf_hz, acf_diff_cents=acf_diff,
                second_peak_hz=alt[0] if alt else None, second_peak_db=alt[1] if alt else None,
                strongest_overall_hz=round(_interp(mag, wide[0], bin_hz), 1) if wide else None,
                window_s=[round(start / rate, 3), round(end / rate, 3)])


def settled(audio, rate, kind, f0):
    """The pitch where the note settles: the peak near the tune value (within
    SETTLED_SEARCH_CENTS, so a downward glide is followed), tracked in 100 ms frames from
    SETTLED_FROM_S after the envelope peak until it has fallen SETTLED_END_DB; the energy-weighted
    median of the later half of those frames. None if the note is too short."""
    lo, hi = KINDS[kind]
    x = np.asarray(audio, dtype=np.float64)
    hop = max(1, int(rate * 0.005))
    env = np.sqrt(np.convolve(x * x, np.ones(hop) / hop, mode="same"))
    peak_i = int(np.argmax(env))
    start = peak_i + int(rate * SETTLED_FROM_S)
    if start >= len(x):
        return None
    below = np.flatnonzero(env[start:] < env[peak_i] * 10 ** (SETTLED_END_DB / 20))
    end = start + (int(below[0]) if below.size else len(x) - start)
    end = min(end, peak_i + int(rate * SETTLED_MAX_S), len(x))
    flen = max(int(rate * 0.1), int(rate * 4.0 / lo))
    fhop = int(rate * 0.02)
    nfft = 1 << (int(math.ceil(math.log2(2 * rate))) + 1)
    bin_hz = rate / nfft
    frames = []
    for s0 in range(start, end - flen + 1, fhop):
        fr = x[s0:s0 + flen]
        fh, mh = _spectrum(fr, rate, nfft)
        near = [q for q in _local_peaks(fh, mh, lo, hi)
                if abs(_cents(max(fh[q], 1e-9), f0)) <= SETTLED_SEARCH_CENTS]
        if near:
            frames.append((float(np.sum(fr * fr)), _interp(mh, near[0], bin_hz)))
    if len(frames) < 4:
        return None
    late = frames[len(frames) // 2:]
    late.sort(key=lambda ef: ef[1])
    half, acc = sum(e for e, _ in late) / 2.0, 0.0
    for e, f in late:
        acc += e
        if acc >= half:
            return dict(hz=round(f, 3), frames=len(frames),
                        from_s=round((start - peak_i) / rate, 3),
                        to_s=round((end - peak_i) / rate, 3),
                        cents_from_attack=round(_cents(f, f0), 1))
    return None


def _envelope(x, n):
    """RMS over n samples, centred: e[i] covers x[i - n//2 : i - n//2 + n], zero outside."""
    xp = np.concatenate((np.zeros(n // 2), x * x, np.zeros(n)))
    c = np.concatenate(([0.0], np.cumsum(xp)))
    return np.sqrt(np.maximum(c[n:n + len(x)] - c[:len(x)], 0.0) / n)


def attack_timing(audio, rate, tune_value):
    """When the attack peaks, where it ends, and how clear its transient is (design note,
    "Attack timing"). Times are in milliseconds from the start of the sample.

    - attack peak: the maximum of the envelope (RMS over one period of the tune value, at least
      TIMING_MIN_WINDOW_S), where the stroke is loudest;
    - the attack's body ends where the envelope comes back within TIMING_EXCESS_DB of a straight
      line (an exponential decay) fitted to the log envelope of the tail;
    - the click: the band above max(CLICK_MIN_HZ, CLICK_F0_FACTOR x the tune value). It is
      distinct when that band is at most CLICK_CLEAR_DB below the whole signal at its own peak
      (found up to CLICK_SEARCH_S after the attack peak); it is over when the band has fallen
      CLICK_END_DB;
    - attack length: the later of the body's end and the end of a distinct click, at most
      TIMING_ATTACK_MAX_S after the peak;
    - transient: "clear" (a distinct click, over within CLICK_CLEAR_S), "soft" (a distinct click
      that lasts longer) or "unclear" (no distinct click); the crossfade length follows from it."""
    x = np.asarray(audio, dtype=np.float64)
    if len(x) < 64 or not np.any(x):
        return None
    period = int(round(rate / midi_to_freq(tune_value)))
    n = max(int(rate * TIMING_MIN_WINDOW_S), period, 1)
    env = _envelope(x, n)
    pk = int(np.argmax(env))
    level = 20.0 * np.log10(env + 1e-12) - 20.0 * math.log10(env[pk])
    below = np.flatnonzero(level[pk:] < TIMING_FIT_END_DB)
    fit_end = min(pk + (int(below[0]) if below.size else len(x) - pk),
                  pk + int(rate * TIMING_FIT_MAX_S))
    fit_from = pk + int(rate * TIMING_FIT_FROM_S)
    excess_db, body_end = None, pk
    if fit_end - fit_from >= int(rate * TIMING_FIT_MIN_S):
        slope, icpt = np.polyfit(np.arange(fit_from, fit_end, dtype=np.float64),
                                 level[fit_from:fit_end], 1)
        excess = level[pk:fit_from] - (slope * np.arange(pk, fit_from) + icpt)
        excess_db = round(float(np.max(excess)), 1)
        within = np.flatnonzero(excess <= TIMING_EXCESS_DB)
        body_end = pk + (int(within[0]) if within.size else fit_from - pk)

    spec = np.fft.rfft(x)
    spec[np.fft.rfftfreq(len(x), 1.0 / rate) < max(CLICK_MIN_HZ, CLICK_F0_FACTOR
                                                    * midi_to_freq(tune_value))] = 0
    nh = max(1, int(rate * CLICK_WINDOW_S))
    click = _envelope(np.fft.irfft(spec, len(x)), nh)
    whole = _envelope(x, nh)
    hp = int(np.argmax(click[:min(len(x), pk + int(rate * CLICK_SEARCH_S))]))
    click_db = round(20.0 * math.log10((click[hp] + 1e-12)
                                       / (max(whole[hp], env[pk] * 1e-3) + 1e-12)), 1)
    fall = np.flatnonzero(click[hp:] < click[hp] * 10 ** (CLICK_END_DB / 20.0))
    click_end = hp + (int(fall[0]) if fall.size else len(x) - 1 - hp)
    distinct = click_db >= CLICK_CLEAR_DB
    end = max(body_end, click_end) if distinct else body_end
    end = min(end, pk + int(rate * TIMING_ATTACK_MAX_S), len(x))
    if not distinct:
        transient = "unclear"
    elif (click_end - hp) / rate <= CLICK_CLEAR_S:
        transient = "clear"
    else:
        transient = "soft"

    def ms(i):
        return round(i * 1000.0 / rate, 1)
    return dict(attack_peak_ms=ms(pk), attack_length_ms=ms(end),
                crossfade_ms=CROSSFADE_MS[transient], transient=transient,
                envelope_window_ms=ms(n), body_end_ms=ms(body_end), excess_db=excess_db,
                click_db=click_db, click_ms=[ms(hp), ms(click_end)])


def confidence(a):
    """clear pitch / weak pitch / noise-like; thresholds in the design note, "Method"."""
    if a is None:
        return "noise-like"
    st = a["stability"] if a["stability"] is not None else 0.0
    agree = a["acf_diff_cents"] is None or abs(a["acf_diff_cents"]) <= 50
    if a["prominence_db"] >= 20 and a["flatness"] < 0.2 and st >= 0.7 and agree:
        return "clear pitch"
    if a["prominence_db"] >= 12 and st >= 0.4:
        return "weak pitch"
    return "noise-like"


# ---------------------------------------------------------------------------------------------


def targets(sf):
    """(bank 128 program, preset name, key, GM name, kind) for every drum or cymbal key."""
    out = []
    for name, prog, bank, _ in sf["phdr"][:-1]:
        if bank != 128 or prog in NON_GM_PROGRAMS:
            continue
        if prog == ORCHESTRA_PROGRAM:
            keys = {k: (f"Timpani {note_name(k)}", "timpani") for k in TIMPANI_KEYS}
            keys.update({k: v for k, v in GM_DRUMS.items() if k not in keys})
        else:
            keys = GM_DRUMS
        for key, (gm, kind) in sorted(keys.items()):
            out.append((prog, name, key, gm, kind))
    return sorted(out)


def sample_uses(sf):
    """For each sample index, the presets outside bank 128 that play it: {index: {(bank, program):
    [lowest key, highest key]}}, over every key and velocity. Bank 128 is covered key by key by
    targets(); this finds the melodic presets that use a drum sample (such as Melodic Tom)."""
    phdr, uses = sf["phdr"], {}
    for i, (_, prog, bank, _) in enumerate(phdr[:-1]):
        if bank == 128:
            continue
        pglob, pzones = _split_global(_zones(phdr[i][3], phdr[i + 1][3], sf["pbag"], sf["pgen"]),
                                      GEN_INSTRUMENT)
        for z in pzones:
            g = {**pglob, **z}
            pk = _range(g[GEN_KEYRANGE]) if GEN_KEYRANGE in g else (0, 127)
            ii = g.get(GEN_INSTRUMENT)
            if ii is None:      # a zone without an instrument link plays nothing
                continue
            if ii + 1 >= len(sf["inst"]):
                raise SoundFontError("instrument index out of range")
            iglob, izones = _split_global(_zones(sf["inst"][ii][1], sf["inst"][ii + 1][1],
                                                 sf["ibag"], sf["igen"]), GEN_SAMPLEID)
            for zz in izones:
                h = {**iglob, **zz}
                ik = _range(h[GEN_KEYRANGE]) if GEN_KEYRANGE in h else (0, 127)
                lo, hi = max(pk[0], ik[0]), min(pk[1], ik[1])
                if lo > hi:
                    continue
                if GEN_SAMPLEID not in h:   # a zone without a sample link plays nothing
                    continue
                r = uses.setdefault(h[GEN_SAMPLEID], {}).setdefault((bank, prog), [lo, hi])
                r[0], r[1] = min(r[0], lo), max(r[1], hi)
    return uses


def _decoder_version():
    mod = sys.modules.get("soundfile")
    return f"soundfile {mod.__version__}, {mod.__libsndfile_version__}" if mod else None


def _pitch(freq):
    n, cents = freq_to_note(freq)
    return dict(hz=round(freq, 2), note=note_name(n), cents=cents, midi=round(n + cents / 100.0, 2))


def run(path, version_label):
    with open(path, "rb") as f:
        data = f.read()
    sha = hashlib.sha256(data).hexdigest()
    sf = parse_soundfont(data)

    samples = {}  # sample name -> the sample's own measurement and tune value
    keys = []
    uses = sample_uses(sf)
    for prog, pname, key, gm, kind in targets(sf):
        zones = resolve(sf, 128, prog, key, VELOCITY)
        if not zones:
            continue
        # Where a key layers several zones (rare in percussion), the first zone is measured
        # and the others are listed.
        z = zones[0]
        s = sf["shdr"][z["sample"]]
        name = s["name"]
        if name not in samples:
            audio, rate = load_sample(data, sf, z["sample"])
            a = analyse(audio, rate, kind)
            entry = dict(kind=kind, root_key=s["root_key"], root_note=note_name(s["root_key"]),
                         correction_cents=s["correction"], sample_rate=rate,
                         seconds=round(len(audio) / rate, 3), confidence=confidence(a))
            if a is not None:
                # Pitches are the sample's own: what it sounds at when played unshifted, with
                # the sample header's pitch correction applied.
                entry["measured"] = _pitch(a["freq"])
                attack = _pitch(a["freq"] * 2 ** (s["correction"] / 1200.0))["midi"]
                entry["attack_value"] = attack
                entry["analysis"] = dict(a, freq=round(a["freq"], 3))
                st = settled(audio, rate, kind, a["freq"])
                if st is not None:
                    entry["settled"] = dict(_pitch(st["hz"] * 2 ** (s["correction"] / 1200.0)),
                                            **{k: v for k, v in st.items() if k != "hz"})
                # The tune value is where the note settles: a drum starts sharp and goes into
                # tune (owner, 30 November 2026). For the kinds tuned by default it is the
                # settled pitch where that reading is reliable, and otherwise the attack value,
                # marked. Untuned kinds keep the attack value as data.
                if kind not in TUNED_BY_DEFAULT:
                    entry["tune_value"], src = attack, "attack (kind not tuned by default)"
                elif st is None:
                    entry["tune_value"], src = attack, "attack (note too short for a settled reading)"
                elif entry["confidence"] != "clear pitch":
                    entry["tune_value"], src = attack, "attack (pitch not clear; settled reading not trusted)"
                else:
                    entry["tune_value"], src = entry["settled"]["midi"], "settled"
                entry["tune_value_source"] = src
                if kind in TUNED_BY_DEFAULT:
                    t = attack_timing(audio, rate, entry["tune_value"])
                    if t is not None:
                        # The three values playback needs sit beside attack_value; how they were
                        # found is in "timing".
                        entry["attack_peak_ms"] = t["attack_peak_ms"]
                        entry["attack_length_ms"] = t["attack_length_ms"]
                        entry["crossfade_ms"] = t["crossfade_ms"]
                        entry["timing"] = {k: v for k, v in t.items()
                                           if k not in ("attack_peak_ms", "attack_length_ms",
                                                        "crossfade_ms")}
            entry["tuned_by_default"] = kind in TUNED_BY_DEFAULT
            entry["used_by"] = []
            entry["used_by_other_banks"] = [
                f"{b}:{p} (keys {lo}-{hi})"
                for (b, p), (lo, hi) in sorted(uses.get(z["sample"], {}).items())]
            samples[name] = entry
        smp = samples[name]
        if smp["kind"] != kind:
            smp.setdefault("also_used_as", sorted({kind} | set(smp.get("also_used_as", []))))
        smp["used_by"].append(f"{prog}:{key}")
        # A zone transposes the sample by (key - root) * scaleTuning/100 + coarse + fine/100
        # semitones; the sample's own correction is already in its tune value.
        shift = round((key - z["zone_root_key"]) * z["scale_tuning"] / 100.0 + z["coarse"]
                      + z["fine"] / 100.0, 2)
        k = dict(preset=pname, program=prog, key=key, gm_name=gm, kind=kind, sample=name,
                 instrument=z["instrument"], zone_root_key=z["zone_root_key"],
                 zone_scale_tuning=z["scale_tuning"], zone_coarse=z["coarse"],
                 zone_fine_cents=z["fine"], playback_shift_semitones=shift,
                 other_zones=[sf["shdr"][o["sample"]]["name"] for o in zones[1:]])
        if "tune_value" in smp:
            k["sounding"] = _pitch(midi_to_freq(smp["tune_value"] + shift))
        keys.append(k)

    return {
        "version": version_label,
        "format": SCRIPT_FORMAT,
        "generated_by": "tools/fontdaw/sample_tunings.py",
        "soundfont": {"file": os.path.basename(path), "sha256": sha, "bytes": len(data),
                      "name": sf["info"].get("INAM"), "info": sf["info"]},
        "analysis": {"velocity": VELOCITY, "window_max_s": ANALYSIS_SECONDS,
                     "skip_after_peak_s": SKIP_SECONDS, "decay_end_db": -30,
                     "ranges_hz": {k: list(v) for k, v in KINDS.items()},
                     "left_out_programs": sorted(NON_GM_PROGRAMS),
                     "timing": {"unit": "ms from the start of the sample",
                                "kinds": sorted(TUNED_BY_DEFAULT),
                                "min_window_s": TIMING_MIN_WINDOW_S,
                                "fit_from_s": TIMING_FIT_FROM_S, "fit_end_db": TIMING_FIT_END_DB,
                                "fit_max_s": TIMING_FIT_MAX_S, "excess_db": TIMING_EXCESS_DB,
                                "attack_max_s": TIMING_ATTACK_MAX_S,
                                "click_min_hz": CLICK_MIN_HZ, "click_f0_factor": CLICK_F0_FACTOR,
                                "click_clear_db": CLICK_CLEAR_DB, "click_end_db": CLICK_END_DB,
                                "click_clear_s": CLICK_CLEAR_S, "crossfade_ms": CROSSFADE_MS},
                     "numpy": np.__version__, "decoder": _decoder_version()},
        "reference_pitch": "A4 = 440 Hz",
        "tune_value_unit": "MIDI note number with a fractional part (60.00 = C4, A4 = 440 Hz)",
        "tuned_by_default": sorted(TUNED_BY_DEFAULT),
        "samples": samples,
        "keys": keys,
    }


def _fmt(p):
    return f"{p['hz']:.1f} Hz, {p['note']} {p['cents']:+.0f}¢" if p else "–"


def markdown(result):
    """Three tables: the Standard kit key by key, every sample with its tune value, and the
    attack and settled pitch of the kinds tuned by default."""
    smp = result["samples"]
    out = ["### Standard kit (bank 128, program 0), key by key", "",
           "| Key | GM name | Sample | Root key / corr. | Tune value | Shift at this key "
           "| Sounds at | Confidence |", "|---|---|---|---|---|---|---|---|"]
    for k in result["keys"]:
        if k["program"] != 0:
            continue
        s = smp[k["sample"]]
        tv = f"{s['tune_value']:.2f}" if "tune_value" in s else "–"
        out.append(f"| {k['key']} | {k['gm_name']} | {k['sample']} | {s['root_note']} / "
                   f"{s['correction_cents']:+d}¢ | {tv} | {k['playback_shift_semitones']:+.2f} | "
                   f"{_fmt(k.get('sounding'))} | {s['confidence']} |")
    src_short = {"settled": "settled", "attack (kind not tuned by default)": "attack, not tuned",
                 "attack (note too short for a settled reading)": "attack, too short",
                 "attack (pitch not clear; settled reading not trusted)": "attack, not clear"}
    out += ["", "### Every sample: measured pitch and tune value", "",
            "| Sample | Kind | Root key / corr. | Attack pitch | Confidence | "
            "Tune value | From | Used by (program:key; also bank:program) |",
            "|---|---|---|---|---|---|---|---|"]
    order = {"kick": 0, "snare": 1, "tom": 2, "timpani": 3, "hihat": 4, "cymbal": 5}
    for name, s in sorted(smp.items(), key=lambda kv: (order[kv[1]["kind"]], kv[0].lower())):
        used = s["used_by"]
        u = ", ".join(used[:4]) + (f" (+{len(used) - 4})" if len(used) > 4 else "")
        if s.get("used_by_other_banks"):
            u += "; also " + ", ".join(o.split(" ")[0] for o in s["used_by_other_banks"])
        tv = f"{s['tune_value']:.2f}" if "tune_value" in s else "–"
        src = src_short.get(s.get("tune_value_source"), "–")
        out.append(f"| {name} | {s['kind']} | {s['root_note']} / {s['correction_cents']:+d}¢ | "
                   f"{_fmt(s.get('measured'))} | {s['confidence']} | {tv} | {src} | {u} |")
    out += ["", "### Kicks, toms and timpani: attack and settled pitch", "",
            "The tune value is the settled pitch where it is reliable (\"Method\"); the attack "
            "is the sharp start of the note.", "",
            "| Sample | Kind | Attack | Settled | Settled − attack | Read until | Tune value |",
            "|---|---|---|---|---|---|---|"]
    for name, s in sorted(smp.items(), key=lambda kv: (order[kv[1]["kind"]], kv[0].lower())):
        if s["kind"] not in TUNED_BY_DEFAULT or "tune_value" not in s:
            continue
        st = s.get("settled")
        stt = (f"{st['midi']:.2f} ({_fmt(st)}) | {st['cents_from_attack']:+.0f}¢ | "
               f"{st['to_s']:.2f} s") if st else "– | – | –"
        out.append(f"| {name} | {s['kind']} | {s['attack_value']:.2f} ({_fmt(s['measured'])}) | "
                   f"{stt} | {s['tune_value']:.2f} ({src_short[s['tune_value_source']]}) |")
    out += ["", "### Kicks, toms and timpani: attack timing", "",
            "Milliseconds from the start of the sample (\"Method\", \"Attack timing\").", "",
            "| Sample | Kind | Confidence | Attack peak | Attack length | Transient | Click "
            "| Crossfade |", "|---|---|---|---|---|---|---|---|"]
    for name, s in sorted(smp.items(), key=lambda kv: (order[kv[1]["kind"]], kv[0].lower())):
        if "attack_peak_ms" not in s:
            continue
        t = s["timing"]
        out.append(f"| {name} | {s['kind']} | {s['confidence']} | {s['attack_peak_ms']:.1f} | "
                   f"{s['attack_length_ms']:.1f} | {t['transient']} | {t['click_db']:+.1f} dB, "
                   f"{t['click_ms'][0]:.1f}–{t['click_ms'][1]:.1f} | {s['crossfade_ms']} |")
    return "\n".join(out) + "\n"


def to_json(result):
    """Indented JSON, with each sample and each key on one line so the file stays readable."""
    def one(v):
        return json.dumps(v, ensure_ascii=False, sort_keys=False)
    head = {k: v for k, v in result.items() if k not in ("samples", "keys")}
    lines = ["{"]
    for k, v in head.items():
        lines.append(f"  {one(k)}: {json.dumps(v, ensure_ascii=False, indent=2).replace(chr(10), chr(10) + '  ')},")
    lines.append('  "samples": {')
    items = list(result["samples"].items())
    for i, (name, smp) in enumerate(items):
        lines.append(f"    {one(name)}: {one(smp)}" + ("," if i < len(items) - 1 else ""))
    lines.append("  },")
    lines.append('  "keys": [')
    for i, key in enumerate(result["keys"]):
        lines.append(f"    {one(key)}" + ("," if i < len(result["keys"]) - 1 else ""))
    lines.append("  ]")
    lines.append("}")
    text = "\n".join(lines) + "\n"
    json.loads(text)  # the hand-made layout must still be valid JSON
    return text


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("soundfont")
    ap.add_argument("--json", required=True, help="write the mapping here")
    ap.add_argument("--markdown", help="also write the table (one row per sample) here")
    ap.add_argument("--version-label", default=DEFAULT_VERSION_LABEL)
    args = ap.parse_args(argv)
    try:
        result = run(args.soundfont, args.version_label)
    except (SoundFontError, struct.error, OSError, RuntimeError) as e:
        print(f"sample_tunings: {args.soundfont}: {e}", file=sys.stderr)
        return 1
    with open(args.json, "w", encoding="utf-8") as f:
        f.write(to_json(result))
    if args.markdown:
        with open(args.markdown, "w", encoding="utf-8") as f:
            f.write(markdown(result))
    by = {}
    for s in result["samples"].values():
        by[s["confidence"]] = by.get(s["confidence"], 0) + 1
    print(f"{len(result['samples'])} samples on {len(result['keys'])} keys: "
          + ", ".join(f"{v} {k}" for k, v in sorted(by.items())))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
