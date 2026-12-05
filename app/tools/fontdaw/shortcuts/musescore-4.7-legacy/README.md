# MuseScore 4.7 legacy key files

FontDaw's key files as they were on `main` before the first upstream merge (FD-109), copied
unchanged from `src/app/configs/data/` at FontDaw `main` `4330b46e0b` (the same as at FontDaw's
upstream base, musescore/MuseScore `1c81f0a6f3`: MuseScore Studio 4.7's keys plus four bindings).

The upstream merge replaced the files in `src/app/configs/data/` with upstream's new versions
(shortcuts v2 reads `shortcuts.json`). These copies are the source for the built-in
"MuseScore 4.7 legacy" shortcut layout (owner decision, FD-055); the shortcut workstream converts
them into a v2 preset. Not read by the build or the app.
