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
#include <gmock/gmock.h>

#include <QImage>
#include <QPixmap>

#include "async/processevents.h"
#include "draw/painter.h"
#include "modularity/ioc.h"

#include "engraving/tests/utils/scorerw.h"

#include "engraving/dom/chord.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/note.h"
#include "engraving/dom/page.h"
#include "engraving/dom/segment.h"

#include "notation/inotationcontextconfiguration.h"
#include "notation/inotationinteraction.h"
#include "notation/inotationpainting.h"
#include "notation/inotationundostack.h"
#include "notation/internal/notation.h"
#include "notation/internal/notationinteraction.h"
#include "notation/tests/mocks/notationconfigurationmock.h"
#include "notation/tests/mocks/selectinstrumentsscenariomock.h"
#include "ui/iuicontextconfiguration.h"
#include "ui/tests/mocks/uiconfigurationmock.h"

// FD-177: the hover glow (FD-156) on a real score. An edit clears the hover target (the subscription
// to the undo stack's changesChannel), and an exported image is the same with and without a hover
// target. The glow hook itself draws on screen, which shows the export comparison would catch a glow.

using namespace ::testing;
using namespace muse;
using namespace mu::engraving;
using namespace mu::notation;

namespace {
const String TEST_SCORE_PATH(u"data/test.mscx");
const std::string TEST_MODULE("notation_hoverglow_utests");
const modularity::IoCID TEST_CONTEXT_ID = 2;

class NotationContextConfigurationMock : public INotationContextConfiguration
{
public:
    MOCK_METHOD(double, guiScaling, (), (const, override));
    MOCK_METHOD(double, notationScaling, (), (const, override));
    MOCK_METHOD(qreal, scalingFromZoomPercentage, (int), (const, override));
    MOCK_METHOD(int, zoomPercentageFromScaling, (qreal), (const, override));
};

class UiContextConfigurationMock : public ui::IUiContextConfiguration
{
public:
    MOCK_METHOD(double, guiScaling, (), (const, override));
    MOCK_METHOD(double, physicalDpi, (), (const, override));
    MOCK_METHOD(double, logicalDpi, (), (const, override));
};
}

class Notation_FontDawHoverGlowTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_iocCtx = std::make_shared<modularity::Context>(TEST_CONTEXT_ID);

        m_selectInstrumentScenario = std::make_shared<NiceMock<SelectInstrumentsScenarioMock> >();
        modularity::ioc(m_iocCtx)->registerExport<ISelectInstrumentsScenario>(TEST_MODULE, m_selectInstrumentScenario);

        m_contextConfiguration = std::make_shared<NiceMock<NotationContextConfigurationMock> >();
        ON_CALL(*m_contextConfiguration, guiScaling()).WillByDefault(Return(1.0));
        ON_CALL(*m_contextConfiguration, notationScaling()).WillByDefault(Return(1.0));
        modularity::ioc(m_iocCtx)->registerExport<INotationContextConfiguration>(TEST_MODULE, m_contextConfiguration);

        m_uiContextConfiguration = std::make_shared<NiceMock<UiContextConfigurationMock> >();
        ON_CALL(*m_uiContextConfiguration, guiScaling()).WillByDefault(Return(1.0));
        ON_CALL(*m_uiContextConfiguration, logicalDpi()).WillByDefault(Return(96.0));
        ON_CALL(*m_uiContextConfiguration, physicalDpi()).WillByDefault(Return(96.0));
        modularity::ioc(m_iocCtx)->registerExport<ui::IUiContextConfiguration>(TEST_MODULE, m_uiContextConfiguration);

        m_configuration = std::make_shared<NiceMock<NotationConfigurationMock> >();
        modularity::globalIoc()->registerExport<INotationConfiguration>(TEST_MODULE, m_configuration);

        m_theme.values[ui::ACCENT_COLOR] = QString("#F08A63");
        m_uiConfiguration = std::make_shared<NiceMock<ui::UiConfigurationMock> >();
        ON_CALL(*m_uiConfiguration, currentTheme()).WillByDefault(ReturnRef(m_theme));
        modularity::globalIoc()->registerExport<ui::IUiConfiguration>(TEST_MODULE, m_uiConfiguration);

        m_score.reset(ScoreRW::readScore(TEST_SCORE_PATH));
        m_notation = std::make_shared<Notation>(nullptr, m_iocCtx, m_score.get());
    }

    void TearDown() override
    {
        //! NOTE The notation doesn't own the score
        m_notation.reset();
        m_score.reset();

        modularity::globalIoc()->unregister<ui::IUiConfiguration>(TEST_MODULE);
        modularity::globalIoc()->unregister<INotationConfiguration>(TEST_MODULE);
        modularity::removeIoC(m_iocCtx);
    }

    //! The first note of the n-th chord of the first bar
    Note* noteOfChord(int n) const
    {
        int i = 0;
        for (Segment* s = m_score->firstMeasure()->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
            EngravingItem* item = s->element(0);
            if (item && item->isChord()) {
                if (i++ == n) {
                    return toChord(item)->notes().front();
                }
            }
        }
        return nullptr;
    }

    QImage exportPng()
    {
        INotationPainting::Options opt;
        opt.fromPage = 0;
        opt.toPage = 0;
        opt.deviceDpi = 72;
        opt.printPageBackground = false;

        const SizeF pageSizeInch = m_notation->painting()->pageSizeInch(opt);
        QImage image(int(std::lrint(pageSizeInch.width() * 72)), int(std::lrint(pageSizeInch.height() * 72)),
                     QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::white);
        {
            draw::Painter painter(&image, "hoverglowtest");
            m_notation->painting()->paintPng(&painter, opt);
        }
        return image;
    }

    //! What the screen paint draws behind the first page (NotationPainting::doPaint's page-sheet hook):
    //! the hover glow, on a white image of the page
    QImage paintGlowOnFirstPage()
    {
        const Page* page = m_score->pages().front();
        const RectF frame = page->canvasBoundingRect();
        QImage image(int(std::ceil(frame.width())), int(std::ceil(frame.height())), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::white);
        {
            draw::Painter painter(&image, "hoverglowtest");
            static_cast<NotationInteraction*>(m_notation->interaction().get())->drawHoverGlow(&painter, page, frame);
        }
        return image;
    }

    static QImage white(const QImage& like)
    {
        QImage image(like.size(), like.format());
        image.fill(Qt::white);
        return image;
    }

    modularity::ContextPtr m_iocCtx;
    std::shared_ptr<SelectInstrumentsScenarioMock> m_selectInstrumentScenario;
    std::shared_ptr<NotationContextConfigurationMock> m_contextConfiguration;
    std::shared_ptr<UiContextConfigurationMock> m_uiContextConfiguration;
    std::shared_ptr<NotationConfigurationMock> m_configuration;
    std::shared_ptr<ui::UiConfigurationMock> m_uiConfiguration;
    ui::ThemeInfo m_theme;
    std::unique_ptr<MasterScore> m_score;
    std::shared_ptr<Notation> m_notation;
};

TEST_F(Notation_FontDawHoverGlowTests, AnEditClearsTheHoverTarget)
{
    //! [GIVEN] The pointer is over the first note
    Note* hovered = noteOfChord(0);
    Note* edited = noteOfChord(1);
    ASSERT_TRUE(hovered);
    ASSERT_TRUE(edited);
    m_notation->interaction()->setHoverTarget({ hovered, false, hovered->staffIdx() });
    ASSERT_EQ(m_notation->interaction()->hoverTarget().item, hovered);

    //! [WHEN] Another note is edited through the undo stack (the hovered note itself survives)
    m_notation->undoStack()->prepareChanges(TranslatableString::untranslatable("test edit"));
    edited->undoChangeProperty(Pid::VISIBLE, false);
    m_notation->undoStack()->commitChanges();
    async::processMessages();

    //! [THEN] The hover target is cleared
    EXPECT_EQ(m_notation->interaction()->hoverTarget().item, nullptr);
}

TEST_F(Notation_FontDawHoverGlowTests, TheGlowIsDrawnOnScreenButNeverInAnExport)
{
    const QImage exportWithout = exportPng();
    EXPECT_EQ(paintGlowOnFirstPage(), white(paintGlowOnFirstPage())) << "no hover target: no glow";

    Note* hovered = noteOfChord(0);
    ASSERT_TRUE(hovered);
    m_notation->interaction()->setHoverTarget({ hovered, false, hovered->staffIdx() });

    //! On screen the page-sheet hook draws the glow (this shows the export comparison below would
    //! catch a glow)
    const QImage glow = paintGlowOnFirstPage();
    EXPECT_NE(glow, white(glow));

    //! An export is the same with and without a hover target
    const QImage exportWith = exportPng();
    ASSERT_FALSE(exportWith.isNull());
    EXPECT_EQ(exportWith, exportWithout);
}
