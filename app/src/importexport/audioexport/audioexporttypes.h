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

#include <cstddef>
#include <vector>

#include "audio/common/audiotypes.h"

namespace mu::iex::audioexport {
//! FontDaw: Ret data of an audio writer: std::vector<float>, the sample peak of each written file
//! (see muse::audio::SoundTrackResult); a negative value = not measured
inline constexpr const char* EXPORT_PEAKS_KEY = "exportPeaks";

//! FontDaw: Ret data: bool, true when the format keeps samples above full scale (32-bit float WAV),
//! so no clipping warning applies
inline constexpr const char* EXPORT_KEEPS_OVER_FULL_SCALE_KEY = "exportKeepsOverFullScale";

//! FontDaw: Ret data: bool, true for the lossy formats that encode from float (MP3, OGG/Opus), where
//! peaks above full scale are not hard-clipped in the file but may clip when played
inline constexpr const char* EXPORT_IS_LOSSY_KEY = "exportIsLossy";

//! FontDaw: whether the format keeps samples above full scale: only 32-bit float WAV
inline bool keepsOverFullScale(const muse::audio::SoundTrackFormat& format)
{
    return format.type == muse::audio::SoundTrackType::WAV && format.sampleFormat == muse::audio::AudioSampleFormat::Float32;
}

//! FontDaw: whether the format is lossy and encodes from float (MP3, OGG/Opus), so that peaks above full
//! scale are stored. AAC is not: its encoder takes 16-bit integers, clamped like WAV and FLAC.
inline bool isLossyFromFloat(const muse::audio::SoundTrackFormat& format)
{
    return format.type == muse::audio::SoundTrackType::MP3 || format.type == muse::audio::SoundTrackType::OGG;
}

//! FontDaw: the engine's peaks (one per rendered target, in rendering order) laid out per given target:
//! targetIndexes[i] is the index among the given targets of the i-th rendered one; targets that were
//! not rendered (skipped) get -1 (not measured). Extra values on either side are ignored.
inline std::vector<float> peaksForTargets(const std::vector<float>& enginePeaks, const std::vector<size_t>& targetIndexes,
                                          size_t targetCount)
{
    std::vector<float> peaks(targetCount, -1.f);
    for (size_t i = 0; i < enginePeaks.size() && i < targetIndexes.size(); ++i) {
        if (targetIndexes[i] < targetCount) {
            peaks[targetIndexes[i]] = enginePeaks[i];
        }
    }
    return peaks;
}
}
