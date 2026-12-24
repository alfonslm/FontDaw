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

// FontDaw (FD-233): pictures of the Draft view, drawn by the app's own painting code, for the owner
// to see before a Mac build. Disabled: it writes files. Run it by hand with
//   FONTDAW_SCREENSHOT_DIR=<folder> notation_tests --gtest_also_run_disabled_tests \
//       --gtest_filter='FontDaw_DraftScreenshots.*'

#include <gmock/gmock.h>

#include <QDir>
#include <QImage>

#include "draw/painter.h"
#include "modularity/ioc.h"
#include "ui/iuicontextconfiguration.h"

#include "engraving/iengravingcontextconfiguration.h"
#include "engraving/tests/utils/scorerw.h"

#include "engraving/dom/factory.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/mscore.h"
#include "engraving/dom/page.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/stafftext.h"

#include "notation/fontdawdraftsheets.h"
#include "notation/inotationpainting.h"
#include "notation/internal/notation.h"
#include "notation/tests/mocks/notationconfigurationmock.h"
#include "notationscene/qml/MuseScore/NotationScene/tests/mocks/notationviewconfigurationmock.h"

using namespace ::testing;
using namespace muse;
using namespace mu::engraving;
using namespace mu::notation;

namespace {
const String TEST_SCORE_PATH(u"data/test.mscx");
const std::string TEST_MODULE("notation_utests");
const modularity::IoCID TEST_CONTEXT_ID = 1;

class ScreenshotUiContextConfiguration : public muse::ui::IUiContextConfiguration
{
public:
    double guiScaling() const override { return 1.0; }
    double physicalDpi() const override { return 96.0; }
    double logicalDpi() const override { return 96.0; }
};

class ScreenshotEngravingContextConfiguration : public IEngravingContextConfiguration
{
public:
    double guiScaling() const override { return 1.0; }
    bool isAccessibleEnabled() const override { return false; }
};

struct Theme {
    const char* name;
    bool dark;
    QColor page;       // the theme's page colour (inverted in dark)
    QColor background; // the theme's canvas background
};
const Theme LIGHT { "light", false, QColor("#f9f9f9"), QColor("#bcc1cc") };
const Theme DARK { "dark", true, QColor("#141416"), QColor("#27272b") };
}

class FontDaw_DraftScreenshots : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_iocCtx = std::make_shared<modularity::Context>(TEST_CONTEXT_ID);
        m_configuration = std::make_shared<NiceMock<NotationConfigurationMock> >();
        modularity::globalIoc()->registerExport<INotationConfiguration>(TEST_MODULE, m_configuration);
        m_viewConfiguration = std::make_shared<NiceMock<NotationViewConfigurationMock> >();
        modularity::globalIoc()->registerExport<INotationViewConfiguration>(TEST_MODULE, m_viewConfiguration);
        modularity::ioc(m_iocCtx)->registerExport<muse::ui::IUiContextConfiguration>(
            TEST_MODULE, std::make_shared<ScreenshotUiContextConfiguration>());
        modularity::ioc(m_iocCtx)->registerExport<IEngravingContextConfiguration>(
            TEST_MODULE, std::make_shared<ScreenshotEngravingContextConfiguration>());

        m_score.reset(ScoreRW::readScore(TEST_SCORE_PATH, false, nullptr, m_iocCtx));
        m_score->startCmd(TranslatableString::untranslatable("FontDaw test"));
        m_score->appendMeasures(120);
        m_score->endCmd();
        m_notation = std::make_shared<Notation>(nullptr, m_iocCtx, m_score.get());
        m_notation->painting()->setViewMode(ViewMode::FLOAT);

        m_dir = qEnvironmentVariable("FONTDAW_SCREENSHOT_DIR");
    }

    void TearDown() override
    {
        MScore::setVerticalOrientation(false);
        m_notation.reset();
        m_score.reset();
        modularity::globalIoc()->unregister<INotationConfiguration>(TEST_MODULE);
        modularity::globalIoc()->unregister<INotationViewConfiguration>(TEST_MODULE);
        modularity::removeIoC(m_iocCtx);
    }

    void relayout()
    {
        m_score->setLayoutAll();
        m_score->doLayout();
    }

    // Draws the canvas and the Draft view over the given canvas rectangle, as the score view does
    void shoot(const Theme& theme, const RectF& canvasRect, const QString& file)
    {
        ASSERT_FALSE(m_dir.isEmpty()) << "set FONTDAW_SCREENSHOT_DIR";
        ON_CALL(*m_viewConfiguration, shouldInvertScore()).WillByDefault(Return(theme.dark));
        ON_CALL(*m_viewConfiguration, foregroundUseColor()).WillByDefault(Return(true));
        ON_CALL(*m_viewConfiguration, foregroundColor()).WillByDefault(Return(theme.page));
        ON_CALL(*m_viewConfiguration, backgroundColor()).WillByDefault(Return(theme.background));

        constexpr int width = 1400;
        const double scale = width / canvasRect.width();
        const int height = static_cast<int>(canvasRect.height() * scale);

        QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
        {
            muse::draw::Painter painter(&image, "fontdaw_draft_screenshot");
            const Color canvas = fontdaw::draftCanvasColor(Color::fromQColor(theme.page), Color::fromQColor(theme.background));
            painter.fillRect(RectF(0, 0, width, height), canvas);

            muse::draw::Transform transform;
            transform.scale(scale, scale);
            transform.translate(-canvasRect.x(), -canvasRect.y());
            painter.setWorldTransform(transform);
            m_notation->painting()->paintView(&painter, INotationPainting::ViewOptions { canvasRect, false, false });
            painter.endDraw();
        }
        QDir().mkpath(m_dir);
        EXPECT_TRUE(image.save(m_dir + "/" + file));
    }

    RectF firstPages(size_t count) const
    {
        RectF rect;
        for (size_t i = 0; i < count && i < m_score->pages().size(); ++i) {
            const Page* page = m_score->pages().at(i);
            rect.unite(fontdaw::draftSheetRect(page).translated(page->pos()));
        }
        const double margin = rect.width() * 0.03;
        return rect.adjusted(-margin, -margin, margin, margin);
    }

    modularity::ContextPtr m_iocCtx;
    std::shared_ptr<NotationConfigurationMock> m_configuration;
    std::shared_ptr<NotationViewConfigurationMock> m_viewConfiguration; // 0.1.3: the view colours (upstream split)
    std::unique_ptr<MasterScore> m_score;
    std::shared_ptr<Notation> m_notation;
    QString m_dir;
};

TEST_F(FontDaw_DraftScreenshots, DISABLED_sideBySideAndStacked)
{
    for (const Theme& theme : { LIGHT, DARK }) {
        MScore::setVerticalOrientation(false);
        relayout();
        shoot(theme, firstPages(3), QString("pv-13-draft-side-by-side-%1.png").arg(theme.name));

        MScore::setVerticalOrientation(true);
        relayout();
        shoot(theme, firstPages(2), QString("pv-14-draft-stacked-%1.png").arg(theme.name));
    }
}

TEST_F(FontDaw_DraftScreenshots, DISABLED_overflowingContent)
{
    // a staff text below the first page's bottom edge, as an overflowing system or frame would be
    const Page* page = m_score->pages().front();
    m_score->startCmd(TranslatableString::untranslatable("FontDaw test"));
    Segment* segment = m_score->firstMeasure()->first(SegmentType::ChordRest);
    StaffText* text = Factory::createStaffText(segment);
    text->setTrack(0);
    text->setXmlText(u"Text below the printed page");
    text->setOffset(PointF(0.0, page->ldata()->bbox().height() * 1.05));
    m_score->undoAddElement(text);
    m_score->endCmd();

    for (const Theme& theme : { LIGHT, DARK }) {
        shoot(theme, firstPages(2), QString("pv-15-draft-overflow-%1.png").arg(theme.name));
    }
}
