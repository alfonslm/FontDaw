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

// FontDaw (FD-174): the view modes. Page view is paper; the Draft view (FLOAT) is laid out as Page
// view and drawn without page edges; switching between the two repaints without a relayout.

#include <gmock/gmock.h>

#include "async/asyncable.h"
#include "modularity/ioc.h"

#include "engraving/tests/utils/scorerw.h"

#include <QBuffer>
#include <QImage>

#include "draw/painter.h"

#include "engraving/dom/factory.h"
#include "engraving/dom/image.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/page.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/stafftext.h"

#include "ui/iuicontextconfiguration.h"

#include "engraving/iengravingcontextconfiguration.h"

#include "notation/fontdawdraftsheets.h"
#include "notation/fontdawviewmodes.h"
#include "notation/inotationpainting.h"
#include "notation/internal/fontdawinvertedimages.h"
#include "notation/internal/notation.h"
#include "notation/internal/notationpainting.h"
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

// What painting on screen asks of the window's screen
class FakeUiContextConfiguration : public muse::ui::IUiContextConfiguration
{
public:
    double guiScaling() const override { return 1.0; }
    double physicalDpi() const override { return 96.0; }
    double logicalDpi() const override { return 96.0; }
};

// What painting on screen asks of the score's context (the debug painter)
class FakeEngravingContextConfiguration : public mu::engraving::IEngravingContextConfiguration
{
public:
    double guiScaling() const override { return 1.0; }
    bool isAccessibleEnabled() const override { return false; }
};
}

TEST(FontDaw_ViewModesTests, rules)
{
    EXPECT_EQ(fontdaw::layoutModeForView(ViewMode::FLOAT), LayoutMode::PAGE);
    EXPECT_EQ(fontdaw::layoutModeForView(ViewMode::PAGE), LayoutMode::PAGE);
    EXPECT_EQ(fontdaw::layoutModeForView(ViewMode::LINE), LayoutMode::LINE);

    EXPECT_EQ(fontdaw::viewModeFor(LayoutMode::PAGE, true), ViewMode::FLOAT);
    EXPECT_EQ(fontdaw::viewModeFor(LayoutMode::PAGE, false), ViewMode::PAGE);
    EXPECT_EQ(fontdaw::viewModeFor(LayoutMode::LINE, true), ViewMode::LINE);

    EXPECT_TRUE(fontdaw::isPagedViewMode(ViewMode::PAGE));
    EXPECT_TRUE(fontdaw::isPagedViewMode(ViewMode::FLOAT));
    EXPECT_FALSE(fontdaw::isPagedViewMode(ViewMode::LINE));
    EXPECT_FALSE(fontdaw::isPagedViewMode(ViewMode::SYSTEM));

    // Page view never inverts; every other view follows the setting
    EXPECT_FALSE(fontdaw::viewInvertsScore(ViewMode::PAGE, true));
    EXPECT_TRUE(fontdaw::viewInvertsScore(ViewMode::FLOAT, true));
    EXPECT_TRUE(fontdaw::viewInvertsScore(ViewMode::LINE, true));
    EXPECT_FALSE(fontdaw::viewInvertsScore(ViewMode::FLOAT, false));
}

class FontDaw_ViewModeSwitchTests : public ::testing::Test, public muse::async::Asyncable
{
protected:
    void SetUp() override
    {
        m_iocCtx = std::make_shared<modularity::Context>(TEST_CONTEXT_ID);
        m_configuration = std::make_shared<NiceMock<NotationConfigurationMock> >();
        modularity::globalIoc()->registerExport<INotationConfiguration>(TEST_MODULE, m_configuration);
        m_viewConfiguration = std::make_shared<NiceMock<NotationViewConfigurationMock> >();
        modularity::globalIoc()->registerExport<INotationViewConfiguration>(TEST_MODULE, m_viewConfiguration);

        m_uiConfiguration = std::make_shared<FakeUiContextConfiguration>();
        modularity::ioc(m_iocCtx)->registerExport<muse::ui::IUiContextConfiguration>(TEST_MODULE, m_uiConfiguration);
        m_engravingContextConfiguration = std::make_shared<FakeEngravingContextConfiguration>();
        modularity::ioc(m_iocCtx)->registerExport<mu::engraving::IEngravingContextConfiguration>(TEST_MODULE,
                                                                                               m_engravingContextConfiguration);

        m_score.reset(ScoreRW::readScore(TEST_SCORE_PATH, false, nullptr, m_iocCtx));
        m_notation = std::make_shared<Notation>(nullptr, m_iocCtx, m_score.get());
    }

    void TearDown() override
    {
        m_notation.reset();
        m_score.reset();
        modularity::globalIoc()->unregister<INotationConfiguration>(TEST_MODULE);
        modularity::globalIoc()->unregister<INotationViewConfiguration>(TEST_MODULE);
        modularity::removeIoC(m_iocCtx);
    }

    // Moves the first page by hand; a relayout puts it back, a repaint does not
    PointF markFirstPage()
    {
        Page* page = m_score->pages().front();
        const PointF moved = page->pos() + PointF(1000.0, 0.0);
        page->setPos(moved);
        return moved;
    }

    modularity::ContextPtr m_iocCtx;
    std::shared_ptr<NotationConfigurationMock> m_configuration;
    std::shared_ptr<NotationViewConfigurationMock> m_viewConfiguration; // 0.1.3: the view colours (upstream split)
    std::shared_ptr<FakeUiContextConfiguration> m_uiConfiguration;
    std::shared_ptr<FakeEngravingContextConfiguration> m_engravingContextConfiguration;
    std::unique_ptr<MasterScore> m_score;
    std::shared_ptr<Notation> m_notation;
};

TEST_F(FontDaw_ViewModeSwitchTests, draftViewIsLaidOutAsPage)
{
    m_notation->painting()->setViewMode(ViewMode::FLOAT);
    EXPECT_EQ(m_notation->painting()->viewMode(), ViewMode::FLOAT);
    EXPECT_EQ(m_score->layoutMode(), LayoutMode::PAGE);
}

TEST_F(FontDaw_ViewModeSwitchTests, pageAndDraftSwitchWithoutRelayout)
{
    m_notation->painting()->setViewMode(ViewMode::PAGE);
    ASSERT_FALSE(m_score->pages().empty());

    int notified = 0;
    m_notation->painting()->viewModeChanged().onNotify(this, [&notified]() { ++notified; });

    const PointF moved = markFirstPage();
    m_notation->painting()->setViewMode(ViewMode::FLOAT);
    EXPECT_EQ(m_notation->painting()->viewMode(), ViewMode::FLOAT);
    EXPECT_EQ(m_score->pages().front()->pos(), moved);

    m_notation->painting()->setViewMode(ViewMode::PAGE);
    EXPECT_EQ(m_notation->painting()->viewMode(), ViewMode::PAGE);
    EXPECT_EQ(m_score->pages().front()->pos(), moved);
    EXPECT_EQ(notified, 2);

    m_notation->painting()->viewModeChanged().disconnect(this);
}

TEST_F(FontDaw_ViewModeSwitchTests, draftToContinuousRelayouts)
{
    m_notation->painting()->setViewMode(ViewMode::FLOAT);
    m_notation->painting()->setViewMode(ViewMode::LINE);
    EXPECT_EQ(m_notation->painting()->viewMode(), ViewMode::LINE);
    EXPECT_EQ(m_score->layoutMode(), LayoutMode::LINE);

    // and back: laid out as pages again
    m_notation->painting()->setViewMode(ViewMode::FLOAT);
    EXPECT_EQ(m_notation->painting()->viewMode(), ViewMode::FLOAT);
    EXPECT_EQ(m_score->layoutMode(), LayoutMode::PAGE);
}

// Export sets Page view and restores the view afterwards (ExportProjectScenario): from the Draft
// view that is a repaint either way, and the Draft view comes back
TEST_F(FontDaw_ViewModeSwitchTests, exportRoundTripKeepsDraftView)
{
    m_notation->painting()->setViewMode(ViewMode::FLOAT);
    const PointF moved = markFirstPage();

    const ViewMode before = m_notation->painting()->viewMode();
    m_notation->painting()->setViewMode(ViewMode::PAGE);
    EXPECT_EQ(m_score->layoutMode(), LayoutMode::PAGE);
    m_notation->painting()->setViewMode(before);

    EXPECT_EQ(m_notation->painting()->viewMode(), ViewMode::FLOAT);
    EXPECT_EQ(m_score->pages().front()->pos(), moved);
}

// The image cache is bounded by bytes and drops the least recently used image first
TEST(FontDaw_InvertedImagesTests, boundedByBytesLeastRecentlyUsedFirst)
{
    QImage image(64, 64, QImage::Format_ARGB32_Premultiplied); // 16 KiB
    image.fill(Qt::black);
    const size_t one = 64u * 64u * 4u;

    fontdaw::InvertedImages cache(3 * one);
    cache.insert("a", image);
    cache.insert("b", image);
    cache.insert("c", image);
    EXPECT_EQ(cache.bytes(), 3 * one);

    ASSERT_NE(cache.find("a"), nullptr); // a is now the most recently used
    cache.insert("d", image);            // evicts b, the least recently used
    EXPECT_EQ(cache.count(), 3u);
    EXPECT_EQ(cache.bytes(), 3 * one);
    EXPECT_NE(cache.find("a"), nullptr);
    EXPECT_EQ(cache.find("b"), nullptr);
    EXPECT_NE(cache.find("c"), nullptr);
    EXPECT_NE(cache.find("d"), nullptr);

    // replacing an entry does not count it twice
    cache.insert("d", image);
    EXPECT_EQ(cache.bytes(), 3 * one);
}

// SVG renders come in steps of sqrt(2), so zooming reuses a few sizes
TEST(FontDaw_InvertedImagesTests, svgSizesComeInSteps)
{
    const QSize a = fontdaw::InvertedImages::svgRenderSize(300.0, 150.0);
    const QSize b = fontdaw::InvertedImages::svgRenderSize(310.0, 155.0);
    EXPECT_EQ(a, b);
    EXPECT_GE(a.width(), 300);
    EXPECT_LE(a.width(), 300 * 1.42);
    EXPECT_EQ(a.height() * 2, a.width() + (a.width() % 2));

    int distinct = 0;
    QSize last;
    for (double w = 100.0; w <= 1600.0; w *= 1.05) {
        const QSize s = fontdaw::InvertedImages::svgRenderSize(w, w);
        if (s != last) {
            ++distinct;
            last = s;
        }
    }
    EXPECT_LE(distinct, 10); // 100 -> 1600 is 4 octaves: 8 or 9 steps, not one per zoom step

    const QSize big = fontdaw::InvertedImages::svgRenderSize(10000.0, 5000.0);
    EXPECT_EQ(big.width(), fontdaw::InvertedImages::maxSide);
}

// PDF and PNG output never get the inversion hooks, even from the Draft view in the dark theme;
// the screen does (the control). Observed through the app's inverted-image cache, which only the
// hooks fill.
TEST_F(FontDaw_ViewModeSwitchTests, outputLeavesTheHooksEmpty)
{
    ON_CALL(*m_viewConfiguration, shouldInvertScore()).WillByDefault(Return(true));
    ON_CALL(*m_viewConfiguration, foregroundUseColor()).WillByDefault(Return(true));
    ON_CALL(*m_viewConfiguration, foregroundColor()).WillByDefault(Return(QColor("#141416")));

    // a small PNG in a frame before the first measure
    QImage png(8, 8, QImage::Format_ARGB32);
    png.fill(Qt::red);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    png.save(&buffer, "PNG");

    m_score->startCmd(TranslatableString::untranslatable("FontDaw test"));
    Score* score = m_score.get();
    MeasureBase* box = score->insertBox(ElementType::VBOX, score->firstMeasure());
    ASSERT_TRUE(box);
    Image* image = Factory::createImage(box);
    image->loadFromData("fontdaw_test.png", ByteArray::fromQByteArray(bytes));
    image->setTrack(0);
    m_score->undoAddElement(image);
    m_score->endCmd();

    m_notation->painting()->setViewMode(ViewMode::FLOAT);

    QImage target(1200, 1600, QImage::Format_ARGB32_Premultiplied);
    INotationPainting::Options opt;
    opt.deviceDpi = 72;
    opt.invertColors = true; // the worst case: output asked to invert

    fontdaw::InvertedImages& images = fontdaw::InvertedImages::instance();
    images.clear();
    {
        muse::draw::Painter painter(&target, "fontdaw_test_pdf");
        m_notation->painting()->paintPdf(&painter, opt);
        painter.endDraw();
    }
    {
        muse::draw::Painter painter(&target, "fontdaw_test_png");
        m_notation->painting()->paintPng(&painter, opt);
        painter.endDraw();
    }
    EXPECT_EQ(images.count(), 0u);

    // the control: the screen, in the Draft view in the dark theme, inverts the image
    {
        muse::draw::Painter painter(&target, "fontdaw_test_screen");
        m_notation->painting()->paintView(&painter, INotationPainting::ViewOptions { RectF(), false, false });
        painter.endDraw();
    }
    EXPECT_GE(images.count(), 1u);
    images.clear();
}

// FD-233: the scroll range of a view is the union of the pages' rectangles
// (AbstractNotationPaintView::notationContentRect). The Draft view must give exactly the pages,
// positions and union the Page view gives, also after coming from a Continuous view.
TEST_F(FontDaw_ViewModeSwitchTests, draftViewHasThePagesOfPageView)
{
    auto pageRects = [this]() {
        std::vector<RectF> rects;
        RectF all;
        for (const Page* page : m_score->pages()) {
            const RectF r = page->ldata()->bbox().translated(page->pos());
            rects.push_back(r);
            all.unite(r);
        }
        rects.push_back(all);
        return rects;
    };

    // enough measures for several pages
    m_score->startCmd(TranslatableString::untranslatable("FontDaw test"));
    m_score->appendMeasures(400);
    m_score->endCmd();

    m_notation->painting()->setViewMode(ViewMode::PAGE);
    const std::vector<RectF> pageView = pageRects();
    ASSERT_GE(m_score->pages().size(), 3u);

    m_notation->painting()->setViewMode(ViewMode::LINE);
    m_notation->painting()->setViewMode(ViewMode::FLOAT);
    EXPECT_EQ(pageRects(), pageView);

    m_notation->painting()->setViewMode(ViewMode::PAGE);
    m_notation->painting()->setViewMode(ViewMode::FLOAT);
    EXPECT_EQ(pageRects(), pageView);
}

// FD-233: a sheet is its page when nothing goes beyond the page
TEST_F(FontDaw_ViewModeSwitchTests, draftSheetsAreThePagesWhenNothingOverflows)
{
    m_notation->painting()->setViewMode(ViewMode::FLOAT);
    for (const Page* page : m_score->pages()) {
        EXPECT_EQ(fontdaw::draftSheetRect(page), page->ldata()->bbox());
    }
}

// FD-233: content beyond the printed page grows the sheet, and the scroll range covers it
TEST_F(FontDaw_ViewModeSwitchTests, draftSheetsGrowToCoverContentBeyondThePage)
{
    m_notation->painting()->setViewMode(ViewMode::FLOAT);
    const Page* page = m_score->pages().front();
    const RectF pageRect = page->ldata()->bbox();

    // a staff text far below the page
    m_score->startCmd(TranslatableString::untranslatable("FontDaw test"));
    Segment* segment = m_score->firstMeasure()->first(SegmentType::ChordRest);
    StaffText* text = Factory::createStaffText(segment);
    text->setTrack(0);
    text->setXmlText(u"below the page");
    text->setOffset(PointF(0.0, pageRect.height() * 1.5));
    m_score->undoAddElement(text);
    m_score->endCmd();

    const RectF textRect = text->pageBoundingRect();
    ASSERT_GT(textRect.bottom(), pageRect.bottom()); // or the test proves nothing

    const RectF sheet = fontdaw::draftSheetRect(page);
    EXPECT_TRUE(sheet.contains(pageRect));
    EXPECT_TRUE(sheet.contains(textRect));
    EXPECT_GT(sheet.bottom(), pageRect.bottom());

    const RectF scrollRange = m_notation->painting()->draftContentRect();
    EXPECT_TRUE(scrollRange.contains(sheet.translated(page->pos())));
}

// FD-233: the canvas is halfway between the sheet and the theme's canvas background
TEST(FontDaw_ViewModesTests, draftCanvasColor)
{
    EXPECT_EQ(fontdaw::draftCanvasColor(Color(0xf9, 0xf9, 0xf9), Color(0xbc, 0xc1, 0xcc)), Color(0xdb, 0xdd, 0xe3));
    EXPECT_EQ(fontdaw::draftCanvasColor(Color(0x14, 0x14, 0x16), Color(0x27, 0x27, 0x2b)), Color(0x1e, 0x1e, 0x21));
}

// FD-233: on screen, the Draft view draws content beyond the printed page on the grown sheet;
// Page view still clips at the page's edge
TEST_F(FontDaw_ViewModeSwitchTests, draftViewDrawsContentBeyondThePage)
{
    ON_CALL(*m_viewConfiguration, foregroundUseColor()).WillByDefault(Return(true));
    ON_CALL(*m_viewConfiguration, foregroundColor()).WillByDefault(Return(QColor("#f9f9f9")));
    ON_CALL(*m_viewConfiguration, paperColor()).WillByDefault(Return(QColor("#f9f9f9")));

    m_notation->painting()->setViewMode(ViewMode::FLOAT);
    const Page* page = m_score->pages().front();
    const RectF pageRect = page->ldata()->bbox().translated(page->pos());

    m_score->startCmd(TranslatableString::untranslatable("FontDaw test"));
    Segment* segment = m_score->firstMeasure()->first(SegmentType::ChordRest);
    StaffText* text = Factory::createStaffText(segment);
    text->setTrack(0);
    text->setXmlText(u"below the page below the page");
    text->setOffset(PointF(0.0, page->ldata()->bbox().height() * 1.05));
    m_score->undoAddElement(text);
    m_score->endCmd();

    const RectF canvasRect = fontdaw::draftSheetRect(page).translated(page->pos());
    ASSERT_GT(canvasRect.bottom(), pageRect.bottom());

    // dark pixels below the printed page's edge, drawn in the given view
    auto darkPixelsBelowThePage = [&](ViewMode mode) {
        m_notation->painting()->setViewMode(mode);
        constexpr int width = 600;
        const double scale = width / canvasRect.width();
        QImage image(width, static_cast<int>(canvasRect.height() * scale), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::white);
        {
            muse::draw::Painter painter(&image, "fontdaw_test_overflow");
            muse::draw::Transform transform;
            transform.scale(scale, scale);
            transform.translate(-canvasRect.x(), -canvasRect.y());
            painter.setWorldTransform(transform);
            m_notation->painting()->paintView(&painter, INotationPainting::ViewOptions { canvasRect, false, false });
            painter.endDraw();
        }
        const int firstRow = static_cast<int>((pageRect.bottom() - canvasRect.top()) * scale) + 4;
        int dark = 0;
        for (int y = std::max(0, firstRow); y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                dark += qGray(image.pixel(x, y)) < 100 ? 1 : 0;
            }
        }
        return dark;
    };

    EXPECT_GT(darkPixelsBelowThePage(ViewMode::FLOAT), 0);
    EXPECT_EQ(darkPixelsBelowThePage(ViewMode::PAGE), 0);
}

// FD-233: the sheets are worked out once per layout, not on every repaint (Page::tbbox scans every
// element of a page), and again after an edit
TEST_F(FontDaw_ViewModeSwitchTests, draftSheetsAreKeptUntilTheNextLayout)
{
    ON_CALL(*m_viewConfiguration, foregroundUseColor()).WillByDefault(Return(true));
    ON_CALL(*m_viewConfiguration, foregroundColor()).WillByDefault(Return(QColor("#f9f9f9")));

    m_notation->painting()->setViewMode(ViewMode::FLOAT);
    const auto* painting = static_cast<const NotationPainting*>(m_notation->painting().get());

    QImage target(400, 400, QImage::Format_ARGB32_Premultiplied);
    auto paint = [&]() {
        muse::draw::Painter painter(&target, "fontdaw_test_cache");
        m_notation->painting()->paintView(&painter, INotationPainting::ViewOptions { RectF(), false, false });
        painter.endDraw();
    };

    const size_t before = painting->fontdawDraftSheetComputations();
    paint();
    const RectF scrollRange = m_notation->painting()->draftContentRect();
    paint();
    paint();
    EXPECT_EQ(painting->fontdawDraftSheetComputations(), before + 1); // three repaints and the scroll range, one scan
    EXPECT_EQ(m_notation->painting()->draftContentRect(), scrollRange);

    // an edit lays the score out again: the sheets are worked out again, once
    m_score->startCmd(TranslatableString::untranslatable("FontDaw test"));
    m_score->appendMeasures(1);
    m_score->endCmd();
    paint();
    paint();
    EXPECT_EQ(painting->fontdawDraftSheetComputations(), before + 2);
}
