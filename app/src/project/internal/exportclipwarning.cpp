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

#include "exportclipwarning.h"

#include <cmath>
#include <cstdio>

#include "global/io/fileinfo.h"
#include "translation.h"

#include "importexport/audioexport/audioexporttypes.h"

using namespace mu::project;

ClippingFiles ExportClipWarning::findClippingFiles(const std::vector<ExportedFilePeak>& files)
{
    ClippingFiles result;
    bool allLossy = true;

    for (const ExportedFilePeak& file : files) {
        if (file.keepsOverFullScale) {
            continue;
        }

        const bool isMeasured = std::isnan(file.peak) || file.peak >= 0.f;
        const bool clips = !std::isfinite(file.peak) || file.peak > 1.f;
        if (!isMeasured || !clips) {
            continue;
        }

        result.files.push_back({ file.path, file.peak });
        allLossy = allLossy && file.isLossy;
    }

    result.onlyLossy = !result.files.empty() && allLossy;
    return result;
}

std::string ExportClipWarning::formatFileList(const std::vector<ClippingFile>& files, size_t maxLines)
{
    std::string result;

    for (size_t i = 0; i < files.size() && i < maxLines; ++i) {
        const ClippingFile& file = files[i];
        const std::string name = muse::io::FileInfo(file.path).fileName().toStdString();

        if (i > 0) {
            result += '\n';
        }

        if (!std::isfinite(file.peak)) {
            result += name + ": " + muse::trc("project/export", "the audio contains invalid values (a plug-in may have failed)");
            continue;
        }

        char db[32];
        std::snprintf(db, sizeof(db), "%+.1f", 20.0 * std::log10(static_cast<double>(file.peak)));
        result += name + ": " + muse::qtrc("project/export", "peak %1 dB").arg(db).toStdString();
    }

    if (files.size() > maxLines) {
        result += '\n';
        result += muse::qtrc("project/export", "… and %n more", nullptr, static_cast<int>(files.size() - maxLines)).toStdString();
    }

    return result;
}

std::vector<ExportedFilePeak> ExportClipWarning::peaksFromRet(const muse::Ret& ret, const std::vector<muse::io::path_t>& paths)
{
    using namespace mu::iex::audioexport;

    const std::vector<float> peaks = ret.data<std::vector<float> >(EXPORT_PEAKS_KEY, {});
    if (peaks.size() != paths.size()) {
        return {};
    }

    const bool keeps = ret.data<bool>(EXPORT_KEEPS_OVER_FULL_SCALE_KEY, false);
    const bool lossy = ret.data<bool>(EXPORT_IS_LOSSY_KEY, false);

    std::vector<ExportedFilePeak> result;
    result.reserve(paths.size());
    for (size_t i = 0; i < paths.size(); ++i) {
        result.push_back({ paths[i], peaks[i], keeps, lossy });
    }

    return result;
}
