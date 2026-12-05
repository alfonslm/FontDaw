/*
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * FontDaw
 * The notation-first DAW
 *
 * Copyright (C) 2026 FontDaw contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <string>
#include <vector>

#include "global/io/path.h"
#include "global/types/ret.h"

namespace mu::project {
//! NOTE FontDaw: the peak of one exported audio file, and what its format does with samples above full scale
struct ExportedFilePeak {
    muse::io::path_t path;
    float peak = -1.f; // 1.0 = full scale; negative = not measured; +infinity or NaN = invalid samples
    bool keepsOverFullScale = false; // 32-bit float WAV
    bool isLossy = false; // MP3, OGG/Opus (encoded from float, see audioexporttypes.h isLossyFromFloat)
};

struct ClippingFile {
    muse::io::path_t path;
    float peak = 0.f;
};

struct ClippingFiles {
    std::vector<ClippingFile> files;
    //! All the clipping files are in a lossy format: the peaks are stored, but may clip when played
    bool onlyLossy = false;
};

class ExportClipWarning
{
public:
    //! The files whose peak is above full scale (or not a number), among those that were measured and whose format clips
    static ClippingFiles findClippingFiles(const std::vector<ExportedFilePeak>& files);

    //! One line per file: "<file name>: peak +X.X dB", or "<file name>: the audio contains invalid values (a plug-in may have failed)".
    //! More than `maxLines` files: the first `maxLines` and a line "… and N more"
    static std::string formatFileList(const std::vector<ClippingFile>& files, size_t maxLines = 10);

    //! The peaks an audio writer left in the Ret of an export (see audioexporttypes.h) for the files at `paths`.
    //! Empty when there are none, or when they do not match the paths
    static std::vector<ExportedFilePeak> peaksFromRet(const muse::Ret& ret, const std::vector<muse::io::path_t>& paths);
};
}
