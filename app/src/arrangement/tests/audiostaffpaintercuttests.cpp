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

// FD-124 (Batch 2 S2 step 5): a clip that runs past the end of the score is cut snug against the
// final bar line with a dashed edge, and the time left is shown by a pointer above the staff, or
// below it when the clip says so (fd124-cut-edge-c.png, fd124-time-left-top.svg / -bottom.svg).

#include <gtest/gtest.h>

#include <QTemporaryDir>

#include "draw/bufferedpaintprovider.h"
#include "draw/painter.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/page.h"
#include "engraving/dom/part.h"
#include "engraving/editing/editpart.h"
#include "engraving/editing/transaction/transaction.h"
#include "engraving/tests/utils/scorerw.h"
#include "global/types/translatablestring.h"

#include "internal/arrangement.h"
#include "internal/audioassetstore.h"
#include "internal/audiopart.h"
#include "internal/audiostaffpainter.h"
#include "mocks/arrangementconfigurationmock.h"
#include "testutils.h"

using ::testing::NiceMock;
using ::testing::Return;

using namespace mu::arrangement;
using namespace mu::engraving;
using namespace muse;

static const std::string TEST_MODULE("arrangement_painter_cut_utests");
static const modularity::IoCID TEST_CONTEXT_ID = 8;

namespace {
struct Drawn {
    std::vector<std::pair<draw::DrawText, draw::Pen> > texts;
    std::vector<std::pair<draw::DrawPath, draw::Pen> > paths;
    std::vector<std::pair<draw::DrawPolygon, draw::Pen> > polygons; // lines are recorded as 2-point polygons

    //! The arrowhead: the only triangle
    std::vector<RectF> triangles() const
    {
        std::vector<RectF> out;
        for (const auto& [p, pen] : polygons) {
            if (p.polygon.size() == 3) {
                out.push_back(p.polygon.boundingRect());
            }
        }
        return out;
    }

    //! The cut edge: the only dashed line
    std::vector<RectF> dashedLines() const
    {
        std::vector<RectF> out;
        for (const auto& [p, pen] : polygons) {
            if (p.polygon.size() == 2 && !pen.dashPattern().empty()) {
                out.push_back(p.polygon.boundingRect());
            }
        }
        return out;
    }
};

void collect(const draw::DrawData& data, const draw::DrawData::Item& item, Drawn& out)
{
    for (const draw::DrawData::Data& d : item.datas) {
        const auto state = data.states.find(d.state);
        const draw::Pen pen = state != data.states.end() ? state->second.pen : draw::Pen();
        for (const draw::DrawText& t : d.texts) {
            out.texts.emplace_back(t, pen);
        }
        for (const draw::DrawPath& p : d.paths) {
            out.paths.emplace_back(p, p.pen);
        }
        for (const draw::DrawPolygon& p : d.polygons) {
            out.polygons.emplace_back(p, pen);
        }
    }
    for (const draw::DrawData::Item& child : item.chilren) {
        collect(data, child, out);
    }
}
}

class Arrangement_AudioStaffPainterCutTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_TRUE(m_dir.isValid());
        m_configuration = std::make_shared<NiceMock<ArrangementConfigurationMock> >();
        ON_CALL(*m_configuration, defaultAssetStorage()).WillByDefault(Return(AssetStorage::Embedded));
        ON_CALL(*m_configuration, audioSessionsPath()).WillByDefault(Return(io::path_t(m_dir.filePath("sessions"))));
        modularity::globalIoc()->registerExport<IArrangementConfiguration>(TEST_MODULE, m_configuration);

        m_iocCtx = std::make_shared<modularity::Context>(TEST_CONTEXT_ID);
        m_store = std::make_shared<AudioAssetStore>(m_iocCtx);
        modularity::ioc(m_iocCtx)->registerExport<IAudioAssetStore>(TEST_MODULE, m_store);
        m_arrangement = std::make_shared<Arrangement>(m_iocCtx);
        m_arrangement->setTimeMap(TimeMap::constantTempo(120.0));
        modularity::ioc(m_iocCtx)->registerExport<IArrangement>(TEST_MODULE, m_arrangement);

        // data/systems_breaks.mscx: 9 bars of 4/4 at 120 BPM, 18 s
        m_score = ScoreRW::readScore(u"data/systems_breaks.mscx");
        ASSERT_TRUE(m_score);
        m_score->startCmd(TranslatableString::untranslatable("audio part"));
        Part* part = addAudioPart(m_score, u"Audio");
        m_score->endCmd();
        ASSERT_TRUE(part);
        m_track = m_arrangement->addAudioTrack(u"Audio", -1, TimeBase::Musical).val;
        ASSERT_TRUE(m_arrangement->setTrackPart(m_track, part->id()));
        m_part = part;

        const io::path_t wav(m_dir.filePath("eight.wav"));
        ASSERT_TRUE(tests::writeFile(wav, tests::makeSineWav(8.0, 8000, 1)));
        RetVal<AudioAsset> asset = m_store->importFileSync(wav, AssetStorage::Embedded);
        ASSERT_TRUE(asset.ret) << asset.ret.text();
        ASSERT_TRUE(tests::waitFor([&]() { return m_store->peaks(asset.val.id) != nullptr; }, 60000)) << "no peaks";
        m_asset = asset.val.id;
        m_score->doLayout();
    }

    void TearDown() override
    {
        delete m_score;
        m_arrangement = nullptr;
        m_store = nullptr;
        modularity::globalIoc()->unregister<IArrangementConfiguration>(TEST_MODULE);
        modularity::removeIoC(m_iocCtx);
    }

    //! A clip from bar 8 (14 s), 8 s long: 4 s past the end of the score
    void addClipPastTheEnd(bool below)
    {
        AudioClip clip;
        clip.asset = m_asset;
        clip.startTick = Fraction(7, 1);
        clip.length = 8.0;
        clip.timeLeftBelow = below;
        ASSERT_TRUE(m_arrangement->addClip(m_track, clip).ret);
    }

    Drawn paintLastPage()
    {
        auto provider = std::make_shared<draw::BufferedPaintProvider>();
        {
            draw::Painter p(provider, "cut test");
            AudioStaffPainter painter(m_iocCtx);
            painter.paint(&p, m_score, m_score->pages().back(), {});
        }
        Drawn drawn;
        const draw::DrawDataPtr data = provider->drawData();
        collect(*data, data->item, drawn);
        return drawn;
    }

    static const draw::DrawText* timeText(const Drawn& drawn)
    {
        for (const auto& [t, pen] : drawn.texts) {
            if (t.text == u"0:04") {
                return &t;
            }
        }
        return nullptr;
    }

    QTemporaryDir m_dir;
    std::shared_ptr<NiceMock<ArrangementConfigurationMock> > m_configuration;
    modularity::ContextPtr m_iocCtx;
    std::shared_ptr<AudioAssetStore> m_store;
    std::shared_ptr<Arrangement> m_arrangement;
    MasterScore* m_score = nullptr;
    ArrTrackId m_track = INVALID_TRACK;
    Part* m_part = nullptr;
    AssetId m_asset;
};

TEST_F(Arrangement_AudioStaffPainterCutTests, TheCutEdgeIsDashedAndSnugAndTheTimeIsAbove)
{
    addClipPastTheEnd(false);
    const Drawn drawn = paintLastPage();
    const double sp = m_score->style().spatium();
    ASSERT_TRUE(timeText(drawn));

    // The arrowhead's tip is 0.2 sp past the final bar line's left edge; the dashed right side of
    // the clip 0.2 sp before it: 0.4 sp apart
    const std::vector<RectF> heads = drawn.triangles();
    ASSERT_EQ(heads.size(), 1u);
    const std::vector<RectF> edges = drawn.dashedLines();
    ASSERT_EQ(edges.size(), 1u);
    const RectF& edge = edges.front();
    EXPECT_NEAR(edge.left(), edge.right(), 1e-6); // vertical
    EXPECT_NEAR(heads.front().right() - edge.left(), 0.4 * sp, 0.01 * sp);

    // Above: the time and the arrow are above the cut edge's top
    EXPECT_LT(timeText(drawn)->rect.bottom(), edge.top());
    EXPECT_LT(heads.front().bottom(), edge.top());
}

TEST_F(Arrangement_AudioStaffPainterCutTests, TheTimeIsBelowWhenTheClipSaysSo)
{
    addClipPastTheEnd(true);
    const Drawn drawn = paintLastPage();
    ASSERT_TRUE(timeText(drawn));
    const std::vector<RectF> heads = drawn.triangles();
    ASSERT_EQ(heads.size(), 1u);
    const std::vector<RectF> edges = drawn.dashedLines();
    ASSERT_EQ(edges.size(), 1u);
    EXPECT_GT(timeText(drawn)->rect.top(), edges.front().bottom());
    EXPECT_GT(heads.front().top(), edges.front().bottom());
}

// S2 step 4 (answer 4): the eye in the Layout tab hides the audio part like an instrument; its clips
// are then not drawn (the track still plays: the painter only reads, playback does not look at it)
TEST_F(Arrangement_AudioStaffPainterCutTests, AHiddenAudioPartDrawsNothing)
{
    addClipPastTheEnd(false);
    ASSERT_TRUE(timeText(paintLastPage()));

    m_score->startCmd(TranslatableString::untranslatable("hide"));
    EditPart::setPartVisible(m_score->transactionManager()->currentOrDummyTransaction(), m_score, m_part, false);
    m_score->endCmd();
    m_score->doLayout();

    const Drawn drawn = paintLastPage();
    EXPECT_FALSE(timeText(drawn));
    EXPECT_TRUE(drawn.triangles().empty());
    EXPECT_TRUE(drawn.dashedLines().empty());
}
