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

#include <gtest/gtest.h>

#include <cmath>
#include <limits>

#include "project/internal/exportclipwarning.h"

#include "importexport/audioexport/audioexporttypes.h"

using namespace mu::project;

namespace {
ExportedFilePeak file(const char* name, float peak, bool keeps = false, bool lossy = false)
{
    return { muse::io::path_t(std::string("/Exports/") + name), peak, keeps, lossy };
}

size_t lineCount(const std::string& text)
{
    size_t lines = 1;
    for (char c : text) {
        lines += c == '\n';
    }
    return lines;
}
}

TEST(ExportClipWarningTests, FullScaleExactly_DoesNotClip)
{
    EXPECT_TRUE(ExportClipWarning::findClippingFiles({ file("a.wav", 1.0f) }).files.empty());
}

TEST(ExportClipWarningTests, SlightlyAboveFullScale_Clips)
{
    ClippingFiles result = ExportClipWarning::findClippingFiles({ file("a.wav", 1.001f) });
    ASSERT_EQ(result.files.size(), 1u);
    EXPECT_EQ(result.files[0].path, muse::io::path_t("/Exports/a.wav"));
}

TEST(ExportClipWarningTests, NotMeasured_IsIgnored)
{
    EXPECT_TRUE(ExportClipWarning::findClippingFiles({ file("a.wav", -1.f) }).files.empty());
}

TEST(ExportClipWarningTests, FormatKeepsOverFullScale_IsNotWarnedAbout)
{
    EXPECT_TRUE(ExportClipWarning::findClippingFiles({ file("a.wav", 3.f, true) }).files.empty());
}

TEST(ExportClipWarningTests, InvalidSamples_Clip)
{
    ClippingFiles result = ExportClipWarning::findClippingFiles({
        file("a.wav", std::numeric_limits<float>::infinity()),
        file("b.wav", std::numeric_limits<float>::quiet_NaN()),
    });
    EXPECT_EQ(result.files.size(), 2u);

    std::string text = ExportClipWarning::formatFileList(result.files);
    EXPECT_NE(text.find("a.wav: the audio contains invalid values"), std::string::npos);
    EXPECT_NE(text.find("b.wav: the audio contains invalid values"), std::string::npos);
}

TEST(ExportClipWarningTests, OnlyClippingFilesAreListed)
{
    ClippingFiles result = ExportClipWarning::findClippingFiles({ file("a.wav", 0.5f), file("b.wav", 2.f), file("c.wav", 1.f) });
    ASSERT_EQ(result.files.size(), 1u);
    EXPECT_EQ(result.files[0].path, muse::io::path_t("/Exports/b.wav"));
}

TEST(ExportClipWarningTests, DecibelText_HasSignAndOneDecimal)
{
    std::string text = ExportClipWarning::formatFileList({ { muse::io::path_t("/Exports/a.wav"), 2.0f } });
    EXPECT_NE(text.find("a.wav: "), std::string::npos);
    EXPECT_NE(text.find("+6.0 dB"), std::string::npos);

    text = ExportClipWarning::formatFileList({ { muse::io::path_t("/Exports/a.wav"), 1.06f } });
    EXPECT_NE(text.find("+0.5 dB"), std::string::npos);
}

TEST(ExportClipWarningTests, AllLossy_UsesTheLossyText)
{
    ClippingFiles result = ExportClipWarning::findClippingFiles({ file("a.mp3", 2.f, false, true), file("b.mp3", 2.f, false, true) });
    EXPECT_TRUE(result.onlyLossy);
}

TEST(ExportClipWarningTests, HardClippingFormat_UsesTheHardText)
{
    EXPECT_FALSE(ExportClipWarning::findClippingFiles({ file("a.wav", 2.f) }).onlyLossy);
}

TEST(ExportClipWarningTests, Mixed_UsesTheHardText)
{
    ClippingFiles result = ExportClipWarning::findClippingFiles({ file("a.mp3", 2.f, false, true), file("b.wav", 2.f) });
    EXPECT_EQ(result.files.size(), 2u);
    EXPECT_FALSE(result.onlyLossy);
}

TEST(ExportClipWarningTests, LongList_IsCappedAtTenLines)
{
    std::vector<ClippingFile> files;
    for (int i = 0; i < 13; ++i) {
        files.push_back({ muse::io::path_t("/Exports/f" + std::to_string(i) + ".wav"), 2.f });
    }

    std::string text = ExportClipWarning::formatFileList(files);
    EXPECT_EQ(lineCount(text), 11u);
    EXPECT_NE(text.find("f9.wav"), std::string::npos);
    EXPECT_EQ(text.find("f10.wav"), std::string::npos);
    EXPECT_NE(text.find("3"), std::string::npos); // "… and 3 more"

    files.resize(10);
    EXPECT_EQ(lineCount(ExportClipWarning::formatFileList(files)), 10u);
}

TEST(ExportClipWarningTests, PeaksFromRet_PairsPeaksWithPaths)
{
    muse::Ret ret = muse::make_ok();
    ret.setData(mu::iex::audioexport::EXPORT_PEAKS_KEY, std::vector<float> { 1.5f, -1.f });
    ret.setData(mu::iex::audioexport::EXPORT_IS_LOSSY_KEY, true);

    std::vector<ExportedFilePeak> peaks = ExportClipWarning::peaksFromRet(ret, { muse::io::path_t("/a.mp3"), muse::io::path_t("/b.mp3") });
    ASSERT_EQ(peaks.size(), 2u);
    EXPECT_FLOAT_EQ(peaks[0].peak, 1.5f);
    EXPECT_TRUE(peaks[0].isLossy);
    EXPECT_FALSE(peaks[0].keepsOverFullScale);

    // A different number of files: not usable
    EXPECT_TRUE(ExportClipWarning::peaksFromRet(ret, { muse::io::path_t("/a.mp3") }).empty());
    // No peaks at all
    EXPECT_TRUE(ExportClipWarning::peaksFromRet(muse::make_ok(), { muse::io::path_t("/a.mp3") }).empty());
}

TEST(ExportClipWarningTests, FormatKinds)
{
    using namespace muse::audio;
    using namespace mu::iex::audioexport;

    auto format = [](SoundTrackType type, AudioSampleFormat sampleFormat = AudioSampleFormat::Undefined) {
        SoundTrackFormat f;
        f.type = type;
        f.sampleFormat = sampleFormat;
        return f;
    };

    //! Only a 32-bit float WAV keeps the peaks
    EXPECT_TRUE(keepsOverFullScale(format(SoundTrackType::WAV, AudioSampleFormat::Float32)));
    EXPECT_FALSE(keepsOverFullScale(format(SoundTrackType::WAV, AudioSampleFormat::Int32)));
    EXPECT_FALSE(keepsOverFullScale(format(SoundTrackType::WAV, AudioSampleFormat::Int24)));
    EXPECT_FALSE(keepsOverFullScale(format(SoundTrackType::FLAC, AudioSampleFormat::Int24)));

    //! MP3 and OGG/Opus encode from float; AAC is clamped to 16-bit integers like WAV and FLAC,
    //! so it gets the clipping text
    EXPECT_TRUE(isLossyFromFloat(format(SoundTrackType::MP3)));
    EXPECT_TRUE(isLossyFromFloat(format(SoundTrackType::OGG)));
    EXPECT_FALSE(isLossyFromFloat(format(SoundTrackType::AAC)));
    EXPECT_FALSE(isLossyFromFloat(format(SoundTrackType::WAV, AudioSampleFormat::Int16)));
    EXPECT_FALSE(isLossyFromFloat(format(SoundTrackType::FLAC, AudioSampleFormat::Int16)));
}

TEST(ExportClipWarningTests, PeaksForTargets)
{
    using mu::iex::audioexport::peaksForTargets;

    //! The middle one of three targets was skipped: it is not measured
    EXPECT_EQ(peaksForTargets({ 0.5f, 1.5f }, { 0, 2 }, 3), (std::vector<float> { 0.5f, -1.f, 1.5f }));

    //! Fewer peaks than rendered targets: the missing ones stay not measured
    EXPECT_EQ(peaksForTargets({ 0.5f }, { 0, 2 }, 3), (std::vector<float> { 0.5f, -1.f, -1.f }));

    //! More peaks than indexes: the extra ones are ignored
    EXPECT_EQ(peaksForTargets({ 0.5f, 1.5f, 2.5f }, { 0, 2 }, 3), (std::vector<float> { 0.5f, -1.f, 1.5f }));

    //! An index out of range is ignored
    EXPECT_EQ(peaksForTargets({ 0.5f, 1.5f }, { 0, 7 }, 3), (std::vector<float> { 0.5f, -1.f, -1.f }));

    EXPECT_TRUE(peaksForTargets({ 0.5f }, { 0 }, 0).empty());
}
