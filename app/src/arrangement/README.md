# arrangement module

Owns everything on the timeline that is **not** notation: audio tracks, audio clips and the
audio files they use.

**Status:** the module is in the build (`MUE_BUILD_ARRANGEMENT_MODULE`,
default ON; tests: `MUE_BUILD_ARRANGEMENT_TESTS`). **File > Import audio track…** puts a WAV on
its own track at the start of the score: it plays with the score, has a mixer strip, is in the
mixdown export and is saved in the project. Built and tested: the asset store, the model,
`arrangement.json`, the controller that keeps the audio engine in step, the import command.
`automationtypes.h` and `qml/` are drafts and not built. The engine plays every track's clips
where the model puts them.

## The idea in one paragraph

The score stays the master of musical time (bars, beats, tempo). The arrangement is a second
data model that sits **beside** the score, not inside `engraving`. Every score part already is
an engine track; the arrangement adds *audio tracks* to the same engine sequence, so they share
the transport, the mixer, the effects and the export path for free.

## Pieces

| File | Role |
|---|---|
| `arrangementtypes.h` | Plain data: tracks, clips, assets, fades, time map, project-entry access |
| `iarrangement.h` | The model: edit tracks and clips, load/save |
| `iaudioassetstore.h` | Import audio files, decode, waveform peaks, embedded/referenced storage |
| `iarrangementconfiguration.h` | Preferences: default storage for imports; linked audio in copies; session folder |
| `internal/arrangementjson.*` | `arrangement.json` reader/writer (pure functions) |
| `internal/waveformpeaks.*` | Waveform overview, built from the engine's clip decoders (`muse_audio_codecs`, F4): WAV, FLAC, MP3, OGG |
| `tests/` | Unit tests (`arrangement_test`) |
| `iarrangementcontroller.h`, `internal/arrangementcontroller.*` | Keeps the audio engine in step with the model; import; the "embed linked audio?" prompt |
| `arrangementcommands.h`, `internal/arrangementcommands*` | The module's commands (File > Import audio track…) |
| `internal/workerqueue.*`, `internal/mappedfile.*` | Background jobs (two threads); audio files as bytes without a heap copy |
| `automationtypes.h` | *Draft, not built:* automation lanes for audio tracks |
| `qml/MuseScore/Arrangement/*` | *Draft, not built:* the Arrangement dock panel |

## Decisions already made (change only with a reason)

1. **Separate model, same engine.** No audio data in `engraving`. One engine track per audio track.
2. **Clips are anchored to musical time by default** (`TimeBase::Musical`): a clip starts at a
   tick, so it stays on its bar when the tempo changes. Tracks can opt into
   `TimeBase::Absolute` (film cues, sound effects).
   A clip's *length* is real time unless it is **beat-matched**: the
   clip records the tempo it was played at (`sourceTempoBpm`) and is time-stretched by
   `projectTempo / sourceTempoBpm` so its beats line up with the score, **pitch unchanged**.
   Stretching is non-destructive: the asset is never rewritten (decision 4).
3. **No overlapping clips on one track in v1.** Later edits trim the earlier clip.
4. **Assets are immutable and content-addressed.** Editing never rewrites audio files; a clip is
   a window (`sourceOffset`, `length`) onto an asset. This makes undo cheap.
5. **The file stays a valid `.mscz`.** Extra entries `arrangement.json` and `audio/*` are ignored
   by MuseScore Studio. See "Project file".
6. **Audio can be embedded or referenced** (owner's decision, 15 November 2026). Embedded
   audio lives inside the `.mscz`; referenced audio stays where it is on disk and the project
   stores its path. A preference sets the default for newly imported audio; each asset can be
   switched later. When the project is exported or shared and it references audio, FontDaw
   asks whether to embed it. See "Project file".

## Where C1 changed the draft, and why

- **No engine ids or notation rows in the model.** `Track::engineTrackId` moved out: engine
  ids are per session, so the controller (C2) keeps the map. `TrackKind::Notation` and
  `notationTrack` went too: the score owns its parts; where they sit among audio tracks is a
  panel question (step 7). The model depends on nothing from `engraving` except the
  header-only `Fraction`, and on nothing from the audio engine.
- **Persistence through two small callbacks** (`ReadProjectEntry` / `WriteProjectEntry`)
  instead of `MscReader`/`MscWriter`: C2 binds them to the container, the tests to a map. The
  asset table lives in `arrangement.json`; the arrangement writes it, the store fills it
  (`IAudioAssetStore::save`/`load`). Only assets that clips use are saved. A project without
  audio tracks gets no `arrangement.json` at all, so plain scores stay byte-for-byte MuseScore files.
- **JSON precision.** `muse::JsonDocument` writes fractional numbers with 6 decimals and whole
  numbers through `int`. Seconds therefore round-trip to 1 µs (well under a sample at 192 kHz;
  compare with `SECS_EPSILON`), and `frames` is written as a string so recordings longer than
  2^31 frames survive.
- **Embedded audio while the project is open** lives in a per-project session folder under
  `<user app data>/audio_sessions/` (removed when the project closes), so the engine always
  has a file path (FD-015 question 3). `load()` extracts it, because the container is only
  readable while loading.
- **Asset ids and formats are checked before they become file names.** A project file names
  them, and they build `<session>/<id>.<format>` and `audio/<id>.<format>`: only a 40-character
  lower-case hex id, a known format (`wav`, `flac`, `mp3`, `ogg`) and the matching `audio/` name are accepted, both in
  `arrangement.json` and in `IAudioAssetStore::load`.
- **Gain, fades and mute never fail for overlap.** After a tempo change Musical clips may overlap;
  only edits that add, move or resize a clip check overlap and the asset window.
- **Loaded clips are kept inside their audio** (shortened if longer; a clip that starts after the
  end of its audio makes the file damaged). Saving fails rather than drop embedded audio whose
  session copy vanished.
- **Hashes are checked off the main thread.** Opening a project only extracts embedded audio;
  hashing and peak building run on worker threads. A referenced file whose hash changed gets
  `modifiedOnDisk`; a missing one is `offline`. Neither is an error, and clips are never deleted.
- **Trim keeps the audio in place.** `trimClip` moves the clip start with the source offset. On a
  Musical track the start snaps to a MIDI tick and the offset follows the snapped edge.
- **Undo (Batch 2 03a):** every user edit goes through `IArrangementUndo::edit()` and is one step in
  the score's own undo history: see "Undo".
## Where C2 changed the draft, and why

- **The controller owns the engine tracks of audio tracks, and nothing else of playback.** The
  draft said so; what it did not say is how much of the app keys on `InstrumentTrackId`: the
  mixer, the solo/mute state per score and part, and `audiosettings.json`. So an audio track
  gets a key of that type (`audioTrackKey()`: a part id no part has, plus the arrangement
  track id) and reuses all three unchanged. `PlaybackController` has three small hooks: the
  duration is `max(score, audio)`, a solo on either kind of track silences the other kind, and
  it redoes solo/mute when an audio track arrives. No `engineTrackId(id)` lookup, no draft
  `isLoaded` semantics: `audioTracks()` lists what is in the engine, in arrangement order.
- **PlaybackController resets the sequence** (project or audio system changed) and removes
  every engine track when it sets it up again. The controller follows `playbackInitedChanged`:
  it forgets its tracks on reset and adds them again after set-up. An answer from the engine
  for a track that was removed meanwhile removes that engine track.
- **One whole file per track for now** (framework F1 step 1). `planTrack()` decides from the
  model alone; anything else is silent rather than played in the wrong place (FD-039).
- **The engine reads the file itself, once.** The controller hands `IPlayback::addTrack` an
  `io::IODevice` over the asset's file (session copies are memory-mapped) and keeps it alive
  until the engine answers. See FD-015 question 3 for why a pointer is enough.
- **Which project the arrangement belongs to.** A window has one arrangement and one asset
  store, but project objects come and go (and the converter loads one after another). The
  project that was created or loaded last owns the arrangement (`IArrangement::setOwner`);
  only the owner writes it, sets the store's project path, and clears it when it goes away.
- **Reading and writing** go through `MscReader::readExtraFile` / `MscWriter::writeExtraFile`.
  A project whose `arrangement.json` cannot be read is **not opened** (saving it later would
  drop its audio). The single-file `.mscx` format cannot hold audio: it is saved without, with a
  log line. "Save selection" does not take the audio along. In the folder format, entries of an
  earlier save are removed when the audio tracks are gone.
- **Links are written relative to where the file is saved** (`WriteOptions::projectDir`), so
  "Save as" into another folder writes correct relative paths at once. An autosave keeps the
  project's own folder.
- **"Embed linked audio?"** is asked when a copy is saved (File > Save other > Save a copy):
  Embed / Keep links / Cancel, with "don't show again" storing the answer as the preference
  `LinkedAudioInCopies`. Embedding happens in the copy only (`WriteOptions::embedReferenced`).
  Not asked for audio export (nothing to embed) or for the cloud paths (being removed, FD-004).
- **A project file cannot make FontDaw contact a network share** (FD-031): linked paths on
  `\\server\share` are not looked at unless the project was opened from that share.
- **Background work** runs on a queue of two threads; `clear()` waits for it (FD-030).
- **Time**: the model's time map is the score's (`INotationPlayback::playedTickToSec` /
  `secToTick`), rebound when the project changes and refreshed when the score's play time
  changes. With repeats, "tick" here means the played (unrolled) tick.

## Where Batch 2 01a changed the draft, and why

- **Every audio track is a clip list in the engine** (framework F1 step 2). `planTrack()` turns the
  track's clips into `muse::audio::AudioClip`s keyed by asset id, one source per asset; the plan is
  Playing, Empty (no clip sounds) or Offline (clips would sound but none of their audio is there).
  Clips whose audio is offline are left out; the rest play. `NotSupportedYet` is gone (FD-039).
- **Edits are list updates, not new tracks.** A track whose assets and name stay the same gets a new
  list on its stream (`AudioClipTrackData::clipsChanged`); an equal list sends nothing. Muted clips
  are in the list (marked muted), so muting is an update too. A new set of assets adds the track
  again, because the engine decodes a track's files only when it is added (01b changes that).
- **Tempo changes** reach the controller as `TracksReset` with new `startSecs` for Musical clips,
  and become one list update per track that moved.
- **Overlap** (after a tempo change; edits never make one, decision 3 and Batch 2 decision 5): the
  engine plays the later-starting clip and stops the earlier one at its start with a 5 ms fade-out.
  Muted clips neither sound nor cut.
- **Clip length** is sent in source seconds (`AudioClip::length`).
- **How the engine plays clips:**
  - A short clip that starts inside a long one cuts the long one for good: the long clip does not
    resume after the short one ends (decision 5: "playback trims the earlier one").
  - A mono file plays at full level on every channel; of a file with more than two channels only the
    first two play.
  - A clip that starts before zero is dropped, not trimmed (the model never makes one).
  - A file the engine cannot decode is left out of its track; the other files play, and the engine
    logs which. A track the engine refuses altogether (or whose files cannot be opened) is shown
    Offline and not tried again until its set of files changes or the sequence is set up again.
  - Each refused clip in a list is logged once per list; with dragging (03b) that can flood the log.
## Where Batch 2 S1 changed the draft, and why

- **An audio track is shown in the score as a part** with one audio staff: an ordinary MuseScore
  part (instrument id `fontdaw-audio-track`) from existing settings only (clef, key and time
  signature off, invisible lines and rests, never hidden when empty). `internal/audiopart.*`
  creates it; `src/engraving/dom/fontdawaudiostaff.h` is the one "is this an audio staff" check.
  Import adds it in one undo step; a project from before S1 gets one per track when it opens, all
  in one undo step, in the app only (never in a command-line conversion, FD-095).
- **`Track::partId`** links a track to its part (`"partId"` in `arrangement.json`, a string,
  optional; a malformed one is ignored). A track whose part was deleted keeps its id and gets no
  new part, until a new part is given that freed id: then the old link is cleared, and
  `resolveAudioParts()` never gives one part to two tracks.
- **The mixer key of a track with a part is the part's own track id** (`{ part id,
  "fontdaw-audio-track" }`); settings saved under the old key move over. The playback model makes
  no instrument track for an audio part, so the mixer shows one strip.
- **Clips are painted by `internal/audiostaffpainter.*`**, registered as
  `notation::IAudioStaffPainter` and called by `NotationPainting` after the score, in continuous
  view on screen only (S4 brought every view and print; see below). It runs on the render thread with the GUI
  thread blocked and only reads; it subscribes in `init()` on the GUI thread.
- **Band peaks** (low, mid, high at 600 Hz / 4 kHz) are built with the peaks for the RGB colour
  profile (design 06).
- **Notes are kept off audio staves** by guards in note input (start, `addNote`, `putNote`
  before anything changes), MIDI input and paste, with a message. Not guarded yet: FD-094.

## Where Batch 2 S4 changed the draft, and why

- **The painter is called once per page**, inside that page's drawing, through
  `ScorePaintOptions::onPaintPageEnd` (engraving). Print and PDF draw their pages one after
  another, so a single call after the whole score, as in S1, would have put everything on the last
  page. It draws in the page's coordinates. The SVG writer, which paints items itself, calls it
  per page too.
- **Every view and every output:** page view, continuous vertical and horizontal, print, PDF, PNG
  and SVG.
  - `clipPieces()` (`internal/scorepositions.*`) splits a clip at system breaks, a pure function
    with its own tests. A continued piece starts where the system's notes start.
  - A loaded clip's continued piece carries no name; a missing clip's keeps it.
- **Print** is black on white whatever the theme; the waveform keeps its colour profile.
  - A greyscale printer (`ScorePaintOptions::monochrome`) gets the Black and white profile: mid
    grey, a 1 pt black outline, and a light-grey frame without fill.
  - One waveform value per output dot: in print the column width comes from the output's dpi
    (SVG: 300 dpi).
  - Clip-name sizes stay S1's (7, 9 and 11 pt), as named values in one place.
- **The audio staff shows no notation:** `isHiddenOnAudioStaff()` leaves every item on it out of
  painting and hit-testing except its bar lines, its name, measure numbers and system markings
  (stored on the top staff, which can be the audio staff). A stopgap: the owner's direction is no
  note or rest layer at all (FD-127).
- **"A real output"** (print, PDF, PNG, SVG) is told to the painter explicitly; publish mode and
  read-only views, which set `isPrinting` on screen, keep the screen look.
- **Before an output is painted**, each writer calls `prepareAudioStavesForOutput()` once, before
  its painter exists: it waits until the clips' peaks are built and the audio tracks are loaded
  (without the second part a command-line PDF export crashed: FD-123). It runs on the GUI thread
  only, holds back user input, and remembers what it gave up on, so a file without peaks costs
  one timeout, not one per page or frame.
- **The time-left mark** after the final bar line keeps its place for now (FD-124).

## Where Batch 2 04 changed the draft, and why

- **One decoder.** `internal/wavreader.*` is gone. Import, peaks and playback all decode through the
  engine's clip decoders (`muse/framework/audio/engine/internal/codecs/`, library
  `muse_audio_codecs`, linked by this module): `AudioAssetStore::decodeFile` = `codec::makeDecoder`
  plus `WaveformPeaks::build(IAudioDecoder&)`, which reads through `codec::readAll`, the loop the
  engine's `decodeAll` uses. The frame count saved for an asset is what the decoder actually gave
  (FD-050). Only FontDaw's v1 limits (mono/stereo, 8–192 kHz) are checked here.
- **Formats:** `wav`, `flac`, `mp3`, `ogg` (Vorbis or Opus), recognised by content. Still a fixed
  list, because formats become file names. Embedded audio stays the original bytes.
- **Unreadable files:** an asset whose file is there but cannot be decoded is marked `unreadable`
  (and `offline`) by the peaks job, so its clips are drawn as missing and printing does not wait
  for its peaks.
- **`arrangement.json` version 2** is written only when an asset is not WAV (option (b) of the
  workstream): WAV-only projects stay version 1, readable by older builds; the others are refused
  by older builds as "saved by a newer version of FontDaw". Ids, sample rate and frames are written
  as numbers (FD-032).

## Where Batch 2 S2 changed the draft, and why

- **An audio part and its track are made, renamed and deleted together.** `internal/audiopartrule.*`
  (`AudioPartRule`) is a second observer of the master score's transactions, beside FD-151's
  `BarShift`, owned by `ArrangementUndo` and registered before it. At "about to commit" it compares
  the score's audio parts, by (id, object), with those of the start of the transaction:
  - a new audio part that no track shows gets an empty Musical track named `Part::partName()` (with
    MuseScore's number); a track that named its id when the edit began holds a stale link
    (`Score::newPartId` reuses freed ids) and loses it; a track linked during the edit (import,
    `addMissingAudioParts`) is the part's track;
  - a part renamed in the score renames its track;
  - a part that was an audio part and is not one now takes its track with it; the controller
    parks the track's mixer settings (03a), so one undo brings back the part, the track with its
    clips and the strip. A part removed from a part score leaves the track.
  It is one arrangement edit in the score's transaction, so one undo step. It never runs on undo
  or redo. An edit while the stack is locked opens no transaction: such a part gets its track at
  the next open (`ArrangementController::addMissingTracks`, the same `audioPartsWithoutTrack`
  test), in the app only, as `addMissingAudioParts` (FD-095).
- **The staff settings live in engraving:** `applyAudioStaffSettings` (`fontdawaudiostaff.*`),
  called from `EditPart::appendStaves` (New score dialog, instruments dialog, Add menu) and from
  `addAudioPart` (import). One code path.
- **The "Audio track" template** and its group and family "Audio" are registered by
  `InstrumentsRepository::load` (`engraving/dom/fontdawaudiotemplate.*`), not written into
  upstream's `instruments.xml`. Replace and Change instrument do not offer it.
- **Score orders:** the library orders get the Audio family first; a score whose saved order is a
  library order without it gets it when the score is read (`MscLoader`), so audio tracks sort
  first everywhere. A score made before S2 whose audio part is at the end shows "customised" until
  it is sorted again (FD-169). `ScoreOrder::write` writes the family into the score's `<Order>`;
  upstream MuseScore and FontDaw 0.1 read it as an unknown family, harmlessly.
- **The mixer** lists an audio track's strip where its part is in the score; tracks without a part
  come after the instruments.
- **The time-left mark (FD-124):** a clip past the end of the score stops 0.2 sp before the final bar
  line with a dashed right side; the time left is a pointer inside the margin, above the staff, or
  below when the clip's `"timeLeftBelow": true` is set (absent: above; written only when set).
  FontDaw 0.1 ignores the field, and a save in 0.1 drops it.

## Undo

Arrangement edits are
`engraving::UndoableCommand`s in the master score's own transaction: one undo stack, one Undo
  menu and history panel for notes and clips.
  - `IArrangementUndo::edit(name, fn)` records one step: it joins an open score transaction (an
    import and its audio part are one step) or opens one through the current notation's undo
    stack. A failed edit, or one that changes nothing, records nothing; without a score or on a
    locked stack it runs unrecorded. `fn` must never open or commit a transaction itself.
  - The command (`ArrangementSnapshotCommand`) stores the track list before and after; undo and
    redo call `restoreTracks`. Only history fields are restored: arming, monitoring, input and
    the part link stay with the live track (`sameHistory` in `arrangementtypes.h`). A command
    from another epoch (another project in the window) does nothing.
  - Measured (FD-015 checks 1 and 2): an arrangement-only step, and its undo and redo, lay
    nothing out, make playback re-render nothing, and are named in the history.
  - Assets stay in the store for the whole session, so undo and redo can always bring a clip
    back; a save writes only the audio clips use. A removed track's mixer settings are parked in
    the controller for the session and put back on undo.
  - "Project modified" comes from the undo stack; the controller marks the project unsaved only
    for changes outside a recorded edit (arming, the part link).
  - Engraving tells observers about every transaction (`ITransactionObserver`: began, about to
    commit, closed). The first user is the bar shift (`internal/barshift.*`, FD-151): clips on
    Musical tracks move with their bars when bars are inserted, deleted or rewritten, in the same
    undo step as the score edit.

## Project file

```
project.mscz (zip)
├── score.mscx, audiosettings.json, viewsettings.json, …   (unchanged)
├── arrangement.json        version, tracks, clips, automation, asset table
└── audio/<assetId>.<ext>   embedded assets only: original file bytes, never re-encoded
```

**Embedded vs referenced audio** (decision 6):
- **Embedded**: bytes in `audio/`, as above. The project is self-contained.
- **Referenced**: nothing in `audio/`; the asset entry stores the path **relative to the
  project file** plus the absolute path as a fallback, and the content hash. Small project
  files, no copying of large recordings.
- **Default for new imports**: a preference ("When importing audio: Embed / Reference"),
  default **Embed**.
- **On export / "Save a copy" / sharing** a project that references audio: ask "This project
  links to N audio files outside it. Embed them in the copy?" (Embed / Keep links / Cancel),
  with a "don't ask again" that sets a second preference.
- **Missing references** on open: the project still opens; affected clips are shown as
  offline and silent, and a dialog offers to locate the files (match by hash, so a moved folder
  can be relinked in one go). Never delete clips because their file is missing.
- **Integrity**: when a referenced file's hash no longer matches, warn (the recording was
  edited outside FontDaw) and let the user accept the new contents or relink.
- **Large projects**: referencing avoids rewriting large recordings inside the zip on every
  save.

`arrangement.json` as written by `internal/arrangementjson.cpp` (unknown keys are ignored when
reading; a newer `version` is refused with a message):

```json
{
  "version": 1,
  "assets": [{ "id": "sha1…", "name": "Vocals take 3", "format": "wav", "storage": "embedded",
               "file": "audio/sha1….wav", "originalPath": "/home/me/Takes/vocals 3.wav",
               "sampleRate": 48000, "channels": 2, "frames": "1234567" },
             { "id": "sha1…", "name": "Guitar", "format": "wav", "storage": "referenced",
               "relativePath": "../Recordings/gtr.wav", "absolutePath": "/home/me/Recordings/gtr.wav",
               "sampleRate": 48000, "channels": 1, "frames": "2345678" }],
  "tracks": [{
    "id": 1, "kind": "audio", "name": "Vocals", "timeBase": "musical", "partId": "4294967297",
    "clips": [{ "id": 10, "asset": "sha1…", "startTick": "5/4", "sourceOffset": 0,
                "length": 12.5, "gainDb": 0,
                "fadeIn": { "length": 0.01, "curve": "linear" },
                "fadeOut": { "length": 0.05, "curve": "equalPower" },
                "timeLeftBelow": true }]
  },
  { "id": 2, "kind": "audio", "name": "Sound effects", "timeBase": "absolute",
    "clips": [{ "id": 11, "asset": "sha1…", "startSecs": 61.125, "…": "…" }] }]
}
```

Mixer settings for audio tracks go where instrument tracks already keep theirs
(`project/internal/projectaudiosettings.*`); extend its track key to cover arrangement tracks.

## Threads

- **Main thread**: the model (`IArrangement`), UI models, file import.
- **Worker threads**: decoding and peak building (`IAudioAssetStore`), never on the UI thread.
- **Audio/engine thread**: reads clip audio only. No allocation, no locks, no file IO there.
  Decoded audio must be in memory or pre-buffered by a disk-streaming thread before the
  playhead arrives.
