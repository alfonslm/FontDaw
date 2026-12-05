# Export check: test project and design

Used by `tools/fontdaw/app_export_check.sh` (FD-038; Batch 2 workstream 06, part 2). The check
exports one small project from the command line to every format the app offers and checks that
each known hit lands at the same time (or, for notation formats, on the same bar and beat)
everywhere. Output: a table and exit status 0 or 1.

## The test project

Everything here was written for FontDaw; nothing is copied from elsewhere.

- `score.mscx`, written by `make_score.py`: one drum-set staff ("Kick", acoustic bass drum,
  MIDI 36), eighth-note hits with rests between, and the part ("Kick") stored inline so the
  per-part export has a part.
- The helper's `make-project` adds a **generated kick** as the audio clips: a cosine (so it starts
  at full level on its first sample) swept from 150 to 50 Hz, 60 ms decay, 0.25 s, 48 kHz mono.
  The app plays it at 44.1 kHz, so the resampler is in the path too. One clip per kick hit, at the
  hit's tick.
- Three projects from the same score: **full** (score + clips), **score only** (no
  `arrangement.json`), **clips only** (every chord turned into a rest of the same length, so
  timing is unchanged).

### Bars and hits

| Bar | Tempo and pauses | Hits (beat: kind) |
|---|---|---|
| 0 | pickup, one beat; ♩ = 120 | 1: both |
| 1 | | 1: both · 3: note |
| 2 | | 1: clip · 3: both |
| 3 | ♩ = 90 | 1: both · 3: note |
| 4 | rit. over the bar | 1: both · 3: note · 4: both |
| 5 | ♩ = 90 (a tempo); fermata on beat 3 | 1: note · 3: note (fermata) · 4: both |
| 6 | caesura (0.5 s pause) after beat 2 | 1: note · 2: note · 3: both |
| 7 | | 1: both |
| 8 | bar rest, end | — |

17 hits. **both**: a score note and a clip on the same beat. **note**: score only. **clip**:
clip only. Each tempo feature has a hit right after it, so an error in it moves a hit.

## What is compared

| Export | Compared by |
|---|---|
| `spos` (full) | the app's own segment times (whole ms) must agree with the stored expected times within ±1 ms |
| WAV: full, score only, clips only | onsets per hit |
| FLAC, OGG (Opus), MP3, AAC (full) | onsets, against the full WAV |
| MP4 (video), if it exports | its audio track, as a lossy format |
| part (`-o 'full-*.mp3'`) | onsets of the note hits; must have **no** onset on a clip-only beat (decision 1: clip audio only in the full score's file) |
| `-P` (export score and parts) | finishes within the time limit |
| MIDI | note-on ticks and the tempo track → time per hit vs the clip onsets; ticks and time signatures → bar and beat per hit vs the written bar and beat |
| MusicXML (`.musicxml`, `.mxl`), MEI, MNX | bar and beat per hit; tempo marks (120, 90, 90), rit., fermata, caesura present |
| PDF, SVG, PNG, Braille, MSCZ, LRC | exported, non-empty |

## Expected times

The expected time of each hit is stored in `expected_times.json`, next to the score, so that a
fault that moves every export the same way (a tempo mark, the ritardando, the fermata or the
caesura ignored everywhere) still fails. The app's `spos`, its MIDI tempo track and its audio all
come from one tempo map, so none of them can serve as the reference for the others.

- **Computed** from the written tempo marks and the 0.5 s caesura pause alone: 12 of the 17 hits.
- **Measured**: the hits inside and at the end of the ritardando (H09–H11) and the hit after the
  fermata (H13). How long a ritardando or a fermata lasts is the app's own model, so these four
  were read from the MIDI export's tempo track on `main` at 9b0767fb (17 November 2026); the
  audio, `spos` and MIDI agreed on them within 0.5 ms. Later hits are computed from them.
- **Re-measure** only when the score changes, or in a PR that deliberately changes how a
  ritardando or a fermata is played, and say so in that PR. A PR that is not meant to change
  playback must not touch this file.

## Onset detection

Decode to float: WAV with the standard library (16, 24 or 32 bit), other formats with
`ffmpeg -f f32le` at the file's own rate. Per sample, the largest absolute value over the
channels. In 1 ms blocks: a hit starts at a block whose peak over the next 3 ms is at least 4×
(12 dB) the peak of the 30 ms before it, at least −40 dB of the file's peak, and at least 100 ms
after the previous hit. The onset sample is then the first sample from one block earlier that
reaches both 1.5× the peak of those 30 ms and 10 % of the hit's own peak over 30 ms.

This does not need silence between hits: the drum sample and the reverb ring for over a second
(a "silence, then a hit" gate found nothing on the first try). Because the threshold is relative
to each hit's own peak, the ringing of the previous hit does not move the onset.

A silent file (peak below 10⁻⁶) is a failure of its row, not a file with an onset everywhere.

## Tolerances and why

Measured on `main` (9b0767fb, release build, 17 November 2026):

| Comparison | Tolerance | Why |
|---|---|---|
| `spos` vs expected | ±1 ms | `spos` is rounded to whole ms |
| clip onset vs expected | ±0.6 ms | the clip starts at full level on its first sample. Measured: within 0.05 ms |
| score-note onset vs expected | lag *L* = median over the note hits, 0 ≤ *L* ≤ 5 ms; each hit within *L* ± 1.5 ms | the soundfont's kick sample rises over its first ms. Measured: *L* ≈ 3 ms, spread ±0.6 ms. *L* is printed |
| `<fmt>.spacing`, every audio format (WAV, FLAC, OGG, MP3, AAC, MP4): each of the 16 intervals between consecutive hits, against the expected intervals (a note-only hit expected *L* later, as in the WAV) | ±2 ms | the owner's direction (FD-038): catches jitter, a wrong tempo (1 % on a 500 ms interval is 5 ms) or a wrong sample rate in any format, lossy ones included, whatever the offset at the start. Measured largest: 0.6 ms (the note sample's spread); 1.7 ms in MP3 on the first interval (the first hit sits on the file's first sample, where the encoder smears it). Each interval may be up to 2 ms off, so the spacing rows alone would let a slow drift through: **the per-hit rows** (lossless and lossy against the WAV, MP3 and AAC against their known delay on every hit) are what catches drift, and must stay |
| "both" beats: note vs clip | the same *L* ± 1.5 ms | a note and a clip on one beat must coincide; the full mix's onset there must be the clip's (±1 sample) |
| FLAC vs WAV | 0 samples | the same audio, another container |
| lossy (OGG/Opus, MP3, AAC, MP4) vs WAV | ±1 ms per hit, **no offset removed** | codec smearing of the attack is small (Opus: 0.01 ms); a constant delay at the start (encoder delay, priming) is a fault, not a tolerance |
| MIDI time vs clip onset (both hits) or expected time (note hits) | ±0.6 ms | MIDI ticks are 1/480 of a quarter (about 1 ms at 120), rounded by the exporter |
| MIDI, MusicXML, MEI, MNX bar and beat | exact | positions are symbolic |

## MIDI caesura and pickup

Since V4 (FD-102, PR #186) the MIDI file gives the caesura as a hidden beat in its own bar (bar 6 is
one beat longer, so H16 is 6.4 in the file's ticks); `midi.caesura-bar` must pass.

FD-102 also says pickup bars are written with the notated time signature. With this project the
MIDI file has the pickup as 1/4, as written, so that is not on the list. Playback speed is not
tested (the command line exports at 100 %).

## Failed exports and old files

Every export's exit status is recorded. An export that ends non-zero is a `FAIL` row
(`export.<file>`) unless a known-fault row reports it, and its file is not used, even if one is
there. `--out` must be a new or empty directory, so no file from an earlier run can stand in for
an export that now writes nothing.

## Missing tools

A format whose decoder is missing (`ffmpeg` or `ffprobe`) is reported as
`not checked: <format>, <tool> missing`. It counts as a failure unless `--allow-missing-tools`
is given.

## Self-test

Two ways to show that the check fails when it should:

- `--break-offset MS` prepends MS ms of silence to the generated kick and runs the whole export
  again. The clips then sound late: the clip-vs-expected, "both" and MIDI-vs-audio checks must
  fail, and the run must exit 1.
- `--self-test` (after a normal run) breaks copies of the run's exports one way at a time and
  checks that each makes its rows `FAIL`:
  - a MIDI note an eighth late; a MIDI note written twice;
  - a MusicXML note a beat late;
  - a silent score-only WAV;
  - the OGG re-encoded 5 ms late; the OGG 1 % too fast; the MP3 300 ms late instead of the known 51 ms;
  - `spos` without the fermata's extra time (against the stored expected times);
  - `-P` crashing instead of hanging; Braille failing with another status;
  - a failed MIDI export with its old file left in place.

  It prints `SELF-TEST: PASS` or `FAIL (n)`; the script's exit status includes it.

The check is a tool to run when a change to exports or timing wants evidence; it is not required
on every PR.
