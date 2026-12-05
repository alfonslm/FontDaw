# FontDaw
MuseScore fork aimed at being a feature compleat DAW

FontDaw is based on [MuseScore Studio](https://github.com/musescore/MuseScore) by MuseScore Limited
and contributors, and is licensed under GPL version 3.0 (see [LICENSE.txt](LICENSE.txt)).
FontDaw is not affiliated with or endorsed by MuseScore Limited or Muse Group.

## Building

Build instructions are currently the same as upstream MuseScore Studio; see the
[developer environment guide](https://github.com/musescore/MuseScore/wiki/Set-up-developer-environment).

The source is in the `app/` folder of the public repository, with the framework included as plain
files (no submodules):

    git clone https://github.com/alfonslm/FontDaw.git
    cd FontDaw/app
    cmake -P build.cmake -DCMAKE_BUILD_TYPE=Release
