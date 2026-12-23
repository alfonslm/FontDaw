/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw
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

#include <gmock/gmock.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <string>

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>

#include "modularity/ioc.h"

#include "audio/common/audiotypes.h"

#include "engraving/dom/excerpt.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/instrument.h"
#include "engraving/dom/part.h"

#include "notation/imasternotation.h"
#include "notation/iexcerptnotation.h"
#include "notation/inotationparts.h"
#include "notation/inotationpainting.h"
#include "notation/inotationviewstate.h"
#include "notation/internal/excerptnotation.h"

#include "project/internal/notationproject.h"
#include "project/iprojectaudiosettings.h"

#include "mocks/projectconfigurationmock.h"
#include "notation/tests/mocks/notationconfigurationmock.h"
#include "playback/tests/mocks/playbackconfigurationmock.h"

using namespace ::testing;
using namespace muse;
using namespace mu::project;

namespace {
const char* TEST_MODULE = "project_savebenchmark_tests";

// Linux only: VmHWM (peak resident memory) and VmRSS, in kB; -1 when not available
long procStatusKb(const char* key)
{
    std::ifstream f("/proc/self/status");
    std::string line;
    const std::string prefix = std::string(key) + ":";
    while (std::getline(f, line)) {
        if (line.compare(0, prefix.size(), prefix) == 0) {
            return std::atol(line.c_str() + prefix.size());
        }
    }
    return -1;
}

// Writing "5" to clear_refs resets the peak (VmHWM) to the current size
void resetPeakMemory()
{
    std::ofstream f("/proc/self/clear_refs");
    if (f) {
        f << "5";
    }
}

std::string mb(long kb)
{
    if (kb < 0) {
        return "n/a";
    }
    std::ostringstream s;
    s << std::fixed << std::setprecision(0) << kb / 1024.0 << " MB";
    return s.str();
}
}

//! FontDaw (FD-213): how long saving a large project takes, and how much memory it needs.
//! This is a measurement, run by hand, not a check: it does nothing unless the environment
//! variable FONTDAW_SAVE_BENCHMARK names a score file (see tools/fontdaw/gen_large_score.py).
class Project_SaveBenchmark : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_ctx = std::make_shared<modularity::Context>(1);
        m_configuration = std::make_shared<NiceMock<ProjectConfigurationMock> >();
        modularity::globalIoc()->registerExport<IProjectConfiguration>(TEST_MODULE, m_configuration);

        m_notationConfiguration = std::make_shared<NiceMock<mu::notation::NotationConfigurationMock> >();
        ON_CALL(*m_notationConfiguration, canvasOrientation()).WillByDefault(Return(m_canvasOrientation));
        modularity::globalIoc()->registerExport<mu::notation::INotationConfiguration>(TEST_MODULE, m_notationConfiguration);

        m_playbackConfiguration = std::make_shared<NiceMock<mu::playback::PlaybackConfigurationMock> >();
        ON_CALL(*m_playbackConfiguration, museSoundsProfileName()).WillByDefault(ReturnRef(m_museSounds));
        ON_CALL(*m_playbackConfiguration, compatMuseSoundsProfileName()).WillByDefault(ReturnRef(m_compatMuseSounds));
        modularity::globalIoc()->registerExport<mu::playback::IPlaybackConfiguration>(TEST_MODULE, m_playbackConfiguration);
    }

    void TearDown() override
    {
        modularity::globalIoc()->unregister<IProjectConfiguration>(TEST_MODULE);
        modularity::globalIoc()->unregister<mu::notation::INotationConfiguration>(TEST_MODULE);
        modularity::globalIoc()->unregister<mu::playback::IPlaybackConfiguration>(TEST_MODULE);
        modularity::removeIoC(m_ctx);
    }

    modularity::ContextPtr m_ctx;
    std::shared_ptr<NiceMock<ProjectConfigurationMock> > m_configuration;
    std::shared_ptr<NiceMock<mu::notation::NotationConfigurationMock> > m_notationConfiguration;
    muse::ValCh<muse::Orientation> m_canvasOrientation;
    std::shared_ptr<NiceMock<mu::playback::PlaybackConfigurationMock> > m_playbackConfiguration;
    const mu::playback::SoundProfileName m_museSounds = u"Muse Sounds";
    const mu::playback::SoundProfileName m_compatMuseSounds = u"Compat";
};

TEST_F(Project_SaveBenchmark, LargeProject)
{
    using Clock = std::chrono::steady_clock;
    auto msSince = [](Clock::time_point t) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t).count();
    };

    const char* scoreEnv = std::getenv("FONTDAW_SAVE_BENCHMARK");
    if (!scoreEnv || !QFileInfo::exists(QString::fromUtf8(scoreEnv))) {
        GTEST_SKIP() << "Set FONTDAW_SAVE_BENCHMARK to a large score file to run this measurement";
    }

    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const muse::io::path_t backupDir = muse::io::path_t(dir.path().toStdString()).appendingComponent("backup");
    QDir().mkpath(QString::fromStdString(backupDir.toStdString()));
    ON_CALL(*m_configuration, projectBackupPath(_)).WillByDefault(Return(backupDir.appendingComponent("bench.mscz~")));

    // 1. open
    auto project = std::make_shared<NotationProject>(m_ctx);
    {
        OpenParams params;
        params.disablePlayback = true;
        const auto t = Clock::now();
        ASSERT_TRUE(project->load(muse::io::path_t(std::string(scoreEnv)), params));
        std::cout << "load: " << msSince(t) << " ms" << std::endl;
    }
    mu::notation::IMasterNotationPtr master = project->masterNotation();
    master->notation()->setIsOpen(true); // as the project session does when the score is shown

    // 2. parts: one for each of the first 15 non-percussion instruments, then one with all of them
    {
        const auto t = Clock::now();
        mu::notation::ExcerptNotationList excerpts = master->excerpts();
        int single = 0;
        for (const mu::notation::IExcerptNotationPtr& potential : master->potentialExcerpts()) {
            if (single == 15) {
                break;
            }
            const std::vector<mu::engraving::Part*>& parts
                = static_cast<mu::notation::ExcerptNotation*>(potential.get())->excerpt()->parts();
            if (parts.empty() || parts.front()->instrument()->useDrumset()) {
                continue;
            }
            excerpts.push_back(potential);
            ++single;
        }

        // The "Parts" dialog's "new part": an empty custom part, then all instruments put into it
        mu::notation::IExcerptNotationPtr all = master->createEmptyExcerpt(u"All instruments");
        std::vector<mu::engraving::Part*> allParts;
        for (mu::engraving::Part* part : master->masterScore()->parts()) {
            allParts.push_back(part);
        }
        static_cast<mu::notation::ExcerptNotation*>(all.get())->excerpt()->setParts(allParts);
        excerpts.push_back(all);

        master->setExcerpts(excerpts);
        std::cout << "create " << single << " single parts + 1 full part: " << msSince(t) << " ms" << std::endl;
        EXPECT_EQ(master->excerpts().size(), excerpts.size());
    }

    // 3. audio settings: 29 VST3 instrument tracks, 5 with a 2.3 MB state, the others 300 KB
    {
        std::vector<mu::engraving::InstrumentTrackId> ids;
        for (const mu::engraving::Part* part : master->masterScore()->parts()) {
            for (const mu::engraving::InstrumentTrackId& id : part->instrumentTrackIdSet()) {
                ids.push_back(id);
            }
        }
        for (int i = 0; ids.size() < 29; ++i) {
            ids.push_back({ muse::ID(100000 + i), u"fake.instrument" });
        }
        ids.resize(29);

        std::mt19937 rng(213);
        for (size_t i = 0; i < ids.size(); ++i) {
            const size_t size = i < 5 ? 2300 * 1024 : 300 * 1024;
            std::string state(size, '\0');
            for (char& c : state) {
                c = static_cast<char>(rng());
            }

            muse::audio::AudioInputParams params;
            params.resourceMeta.id = "FontDaw Benchmark Synth";
            params.resourceMeta.vendor = "FontDaw";
            params.resourceMeta.type = muse::audio::RESOURCE_TYPE_NAMES.at(muse::audio::AudioResourceType::VstPlugin);
            params.configuration = { { "componentState", std::move(state) } };
            project->audioSettings()->setTrackInputParams(ids[i], params, false);
        }
    }

    // 4. save in each view mode: first "Save as", then "Save" over the file
    struct Row {
        std::string view;
        std::string how;
        bool ok;
        long long ms;
        qint64 bytes;
        long peakBefore;
        long peak;
        long rss;
    };
    std::vector<Row> rows;

    const struct {
        const char* name;
        mu::notation::ViewMode mode;
    } views[] = { { "page", mu::notation::ViewMode::PAGE }, { "continuous", mu::notation::ViewMode::LINE } };

    for (const auto& view : views) {
        // Change every notation to the view mode, the way the app does it (layout and stored view state)
        {
            const auto t = Clock::now();
            std::vector<mu::notation::INotationPtr> notations = { master->notation() };
            for (const mu::notation::IExcerptNotationPtr& e : master->excerpts()) {
                notations.push_back(e->notation());
            }
            for (const mu::notation::INotationPtr& n : notations) {
                n->painting()->setViewMode(view.mode);
                n->viewState()->setViewMode(view.mode);
            }
            std::cout << "switch to " << view.name << " view: " << msSince(t) << " ms" << std::endl;
        }

        const muse::io::path_t path = muse::io::path_t(dir.path().toStdString())
                                      .appendingComponent(std::string("bench_") + view.name + ".mscz");

        for (const SaveMode mode : { SaveMode::SaveAs, SaveMode::Save }) {
            resetPeakMemory();
            const long before = procStatusKb("VmHWM");
            const auto t = Clock::now();
            const Ret ret = mode == SaveMode::SaveAs ? project->save(path, SaveMode::SaveAs) : project->save(path, SaveMode::Save);
            const long long ms = msSince(t);

            EXPECT_TRUE(ret) << ret.toString();
            const long peak = procStatusKb("VmHWM");
            rows.push_back({ view.name, mode == SaveMode::SaveAs ? "Save as" : "Save", ret.success(), ms,
                             QFileInfo(QString::fromStdString(path.toStdString())).size(), before, peak, procStatusKb("VmRSS") });
        }
    }

    std::cout << "\nview        save     ok   time ms   file bytes   peak memory (growth)      RSS after\n";
    for (const Row& r : rows) {
        const bool known = r.peak >= 0 && r.peakBefore >= 0;
        std::cout << std::left << std::setw(11) << r.view << " " << std::setw(8) << r.how << " " << std::setw(4) << (r.ok ? "yes" : "NO")
                  << std::right << std::setw(9) << r.ms << std::setw(13) << r.bytes << "   "
                  << std::left << std::setw(10) << mb(r.peak) << " (" << std::setw(8)
                  << (known ? ("+" + mb(r.peak - r.peakBefore)) : std::string("n/a")) << ") "
                  << std::setw(10) << mb(r.rss) << std::endl;
    }
}
