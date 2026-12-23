/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited and others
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
#include "notationpainting.h"

#include "../iaudiostaffpainter.h"

#include <algorithm>
#include <cassert>
#include <cmath>

#include "engraving/dom/page.h"
#include "engraving/dom/score.h"

#include "notation.h"
#include "notationinteraction.h"
#include "fontdawhoverglow.h"
#include "fontdawviewsurface.h"
#include "../fontdawdraftsheets.h"

#include "log.h"

using namespace mu;
using namespace mu::notation;
using namespace mu::engraving;
using namespace muse::draw;

// FontDaw (FD-174): the open notations, to drop the inverted images when the last one closes
static int s_fontdawPaintings = 0;

NotationPainting::NotationPainting(Notation* notation)
    : muse::Contextable(notation->iocContext())
    , m_notation(notation)
{
    ++s_fontdawPaintings; // FontDaw (FD-174)
}

NotationPainting::~NotationPainting()
{
    // FontDaw (FD-174)
    if (--s_fontdawPaintings == 0) {
        fontdaw::InvertedImages::instance().releaseAll();
    }
}

mu::engraving::Score* NotationPainting::score() const
{
    return m_notation->score();
}

void NotationPainting::setViewMode(const ViewMode& viewMode)
{
    if (!score()) {
        return;
    }

    // FontDaw (FD-174): the Draft view (FLOAT) lays out as PAGE; switching between the two only
    // repaints, without a relayout
    const engraving::LayoutMode layoutMode = fontdaw::layoutModeForView(viewMode);
    const bool draftView = viewMode == ViewMode::FLOAT;
    if (score()->layoutMode() == layoutMode && m_draftView == draftView) {
        return;
    }

    m_draftView = draftView;
    invalidateDraftSheets(); // FontDaw (FD-233)
    if (score()->layoutMode() != layoutMode) {
        score()->setLayoutMode(layoutMode);
        score()->doLayout();
    }

    m_viewModeChanged.notify();
    m_notation->notifyAboutNotationChanged();
}

ViewMode NotationPainting::viewMode() const
{
    if (!score()) {
        return ViewMode::PAGE;
    }

    return fontdaw::viewModeFor(score()->layoutMode(), m_draftView); // FontDaw (FD-174)
}

muse::async::Notification NotationPainting::viewModeChanged() const
{
    return m_viewModeChanged;
}

int NotationPainting::pageCount() const
{
    if (!score()) {
        return 0;
    }

    return static_cast<int>(score()->npages());
}

SizeF NotationPainting::pageSizeInch() const
{
    return scoreRenderer()->pageSizeInch(score());
}

SizeF NotationPainting::pageSizeInch(const Options& opt) const
{
    return scoreRenderer()->pageSizeInch(score(), opt);
}

bool NotationPainting::isPaintPageBorder() const
{
    switch (score()->layoutMode()) {
    case engraving::LayoutMode::LINE:
    case engraving::LayoutMode::HORIZONTAL_FIXED:
    case engraving::LayoutMode::SYSTEM:
        return false;
    case engraving::LayoutMode::FLOAT:
    case engraving::LayoutMode::PAGE: {
        return !score()->printing();
    }
    }
    return false;
}

void NotationPainting::doPaint(Painter* painter, const Options& opt,
                               const muse::draw::Pixmap& pageWallpaper, bool isOutput)
{
    TRACEFUNC;
    if (!score()) {
        return;
    }

    Options myopt = opt;
    bool printPageBackground = myopt.printPageBackground;
    // FontDaw (FD-156): the hover glow is drawn behind the score, on screen only, never in output
    // (paintPdf, paintPrint and paintPng call doPaint with isOutput = true)
    const bool drawGlow = fontdaw::hoverGlowAllowed(isOutput, myopt.isPrinting);
    const RectF glowFrame = myopt.frameRect; // canvas coordinates; invalid = no bound
    NotationInteraction* glowInteraction = drawGlow
                                           ? static_cast<NotationInteraction*>(m_notation->interaction().get()) : nullptr;
    // FontDaw (FD-174): the lightness inversion, on screen only
    if (!isOutput && !myopt.isPrinting && myopt.invertColors) {
        setInversionHooks(myopt);
    }
    // FontDaw (FD-233): the Draft view's sheets, all before any page, so an extended sheet never
    // covers the content of the page beside it
    if (!isOutput && !myopt.isPrinting && viewMode() == ViewMode::FLOAT) {
        paintDraftSheets(painter, myopt.frameRect, pageWallpaper);
        // and the content beyond a page is drawn on its grown sheet, not clipped at the page's edge;
        // myopt and the lambda end with this paint
        myopt.pageDrawArea = [this](const Page* page) {
            return draftSheet(page);
        };
    }
    myopt.onPaintPageSheet = [this, printPageBackground, pageWallpaper, glowInteraction, glowFrame](Painter* painter, const Page* page,
                                                                                                    const RectF& pageRect) {
        paintPageSheet(painter, page, pageRect, printPageBackground, pageWallpaper);
        if (glowInteraction) {
            glowInteraction->drawHoverGlow(painter, page, glowFrame);
        }
    };

    // FontDaw (Batch 2 S1, S4): audio staves, once per page inside its drawing; nothing is drawn
    // when no painter is registered
    if (const auto audioStaves = muse::modularity::ioc(iocContext())->resolve<IAudioStaffPainter>("notation")) {
        const Score* sc = score();
        // a real output (print, PDF, PNG); publish mode and read-only views set isPrinting on screen
        const bool isPrinting = isOutput;
        const bool invertColors = myopt.invertColors;
        const RectF frameRect = myopt.frameRect;
        const bool monochrome = myopt.monochrome;
        const int deviceDpi = myopt.deviceDpi;
        myopt.onPaintPageEnd = [audioStaves, sc, isPrinting, invertColors, frameRect, monochrome, deviceDpi](
            Painter* p, const Page* page, const RectF&) {
            const RectF localFrame = frameRect.isValid() ? frameRect.translated(-page->pos()) : RectF();
            audioStaves->paint(p, sc, page, { isPrinting, invertColors, localFrame, monochrome, deviceDpi });
        };
    }

    scoreRenderer()->paintScore(painter, score(), myopt);

    if (!myopt.isPrinting) {
        rendering::PaintOptions eopt;
        eopt.isPrinting = myopt.isPrinting;
        eopt.invertColors = myopt.invertColors;
        eopt.invertUserColor = myopt.invertUserColor; // FontDaw (FD-174)
        eopt.drawInvertedImage = myopt.drawInvertedImage;

        static_cast<NotationInteraction*>(m_notation->interaction().get())->paint(painter, eopt);
    }
}

void NotationPainting::paintPageSheet(Painter* painter, const Page* page, const RectF& pageRect, bool printPageBackground,
                                      const muse::draw::Pixmap& pageWallpaper) const
{
    TRACEFUNC;
    if (score()->printing()) {
        if (!printPageBackground) {
            return;
        }

        painter->fillRect(pageRect, Color::WHITE);
        return;
    }

    // FontDaw (FD-174, FD-233): Page view is always paper. In the Draft view the sheets were drawn
    // before the pages (paintDraftSheets); here only the margin line and the page number, at the
    // printed page's edge, and no page border.
    const ViewMode mode = viewMode();
    if (mode == ViewMode::FLOAT) {
        const Color surface = notationViewConfiguration()->foregroundColor();
        const Color notationColor = engravingConfiguration()->displayedDefaultColor(notationViewConfiguration()->shouldInvertScore());
        fontdaw::paintPageEnds(painter, pageRect, page->getDisplayPageNumber(),
                               fontdaw::pageEndColor(surface, notationColor), fontdaw::DRAFT_SHEET_INSET_PX);
        if (score()->showPageborders()) {
            const double strokeWidth = 0.07 * DPMM;
            const RectF pageContentRect = page->ldata()->bbox().adjusted(page->lm(), page->tm(), -page->rm(), -page->bm());
            painter->setBrush(BrushStyle::NoBrush);
            painter->setPen(Pen(engravingConfiguration()->scoreGreyColor(), strokeWidth));
            painter->drawRect(pageContentRect);
        }
        return;
    }

    if (notationViewConfiguration()->foregroundUseColor()) {
        painter->fillRect(pageRect, mode == ViewMode::PAGE ? notationViewConfiguration()->paperColor() : notationViewConfiguration()->foregroundColor());
    } else {
        if (!pageWallpaper.isNull()) {
            painter->drawTiledPixmap(pageRect, pageWallpaper);
        } else {
            //! NOTE We can use the color from the configuration,
            //! but in this case I believe it is better to use the "unassigned" color
            painter->fillRect(pageRect, Color::WHITE);
        }
    }

    if (!isPaintPageBorder()) {
        return;
    }

    const double strokeWidth = 0.07 * DPMM;
    painter->setBrush(BrushStyle::NoBrush);
    painter->setPen(Pen(notationViewConfiguration()->borderColor(), strokeWidth));
    painter->drawRect(pageRect);

    if (!score()->showPageborders()) {
        return;
    }

    RectF pageContentRect = page->ldata()->bbox().adjusted(page->lm(), page->tm(), -page->rm(), -page->bm());

    painter->setBrush(BrushStyle::NoBrush);
    painter->setPen(Pen(engravingConfiguration()->scoreGreyColor(), strokeWidth));
    painter->drawRect(pageContentRect);

    if (!page->isOdd()) {
        painter->drawLine(pageContentRect.right(), 0.0, pageContentRect.right(), pageContentRect.bottom());
    }
}

void NotationPainting::paintView(Painter* painter, const ViewOptions& viewOpt)
{
    Options opt;
    opt.isSetViewport = false;
    opt.isMultiPage = true;
    opt.frameRect = viewOpt.frameRect;
    opt.deviceDpi = uiConfiguration()->logicalDpi();
    opt.isPrinting = viewOpt.isPrinting;
    opt.invertColors = fontdaw::viewInvertsScore(viewMode(), notationViewConfiguration()->shouldInvertScore()); // FontDaw (FD-174)

    if (viewOpt.isAutomation) {
        opt.overrideItemColor = [](const EngravingItem* item, Color defaultColor) {
            if (item->isDynamic() || item->isHairpinSegment()) {
                return defaultColor;
            }
            defaultColor.setAlpha(defaultColor.alpha() * 0.4f);
            return defaultColor;
        };
    }

    doPaint(painter, opt, viewOpt.pageWallpaper);
}

void NotationPainting::paintPdf(Painter* painter, const Options& opt)
{
    assert(opt.deviceDpi > 0);
    Options myopt = opt;
    myopt.isSetViewport = true;
    myopt.isMultiPage = false;
    myopt.isPrinting = true;
    doPaint(painter, myopt, muse::draw::Pixmap(), true); // FontDaw: isOutput (S4)
}

void NotationPainting::paintPrint(Painter* painter, const Options& opt)
{
    assert(opt.deviceDpi > 0);
    Options myopt = opt;
    myopt.isSetViewport = true;
    myopt.isMultiPage = false;
    myopt.isPrinting = true;
    doPaint(painter, myopt, muse::draw::Pixmap(), true); // FontDaw: isOutput (S4)
}

void NotationPainting::paintPng(Painter* painter, const Options& opt)
{
    assert(opt.deviceDpi > 0);
    Options myopt = opt;
    myopt.isSetViewport = true;
    myopt.isMultiPage = false;
    myopt.isPrinting = true;
    doPaint(painter, myopt, muse::draw::Pixmap(), true); // FontDaw: isOutput (S4)
}

// FontDaw (FD-174): the lightness inversion for user colours, frame and background colours of text,
// and images, anchored to the inverted notation and page colours of the configuration
void NotationPainting::setInversionHooks(Options& opt)
{
    const Color invertedDefault = engravingConfiguration()->displayedDefaultColor(true);
    const Color invertedPage = notationViewConfiguration()->foregroundColor();
    m_inversion.setAnchors(invertedDefault, invertedPage);

    fontdaw::LightnessInversion* inversion = &m_inversion;
    opt.invertUserColor = [inversion](const Color& color) {
        return inversion->map(color);
    };
    opt.drawInvertedImage = [invertedDefault, invertedPage](const engraving::Image* image, Painter* painter) {
        return fontdaw::InvertedImages::instance().draw(image, painter, invertedDefault, invertedPage);
    };
}

// FontDaw (FD-233): each page as a sheet in the theme's page colour (or the page wallpaper), grown
// to cover content beyond the printed page, inset so the canvas shows between sheets
void NotationPainting::paintDraftSheets(Painter* painter, const RectF& frameRect, const muse::draw::Pixmap& pageWallpaper) const
{
    const double scale = std::abs(painter->worldTransform().m11());
    const double inset = scale > 0.0 ? fontdaw::DRAFT_SHEET_INSET_PX / scale : 0.0;
    const bool useColor = notationViewConfiguration()->foregroundUseColor() || pageWallpaper.isNull();
    const Color surface = notationViewConfiguration()->foregroundColor();

    const std::vector<RectF>& sheets = draftSheets();
    const std::vector<Page*>& pages = score()->pages();
    for (size_t i = 0; i < pages.size() && i < sheets.size(); ++i) {
        const Page* page = pages[i];
        const RectF sheet = sheets[i].translated(page->pos()).adjusted(inset, inset, -inset, -inset);
        if (frameRect.isValid() && !frameRect.intersects(sheet)) {
            continue;
        }
        if (useColor) {
            painter->fillRect(sheet, surface);
        } else {
            painter->drawTiledPixmap(sheet, pageWallpaper);
        }
    }
}

// FontDaw (FD-233): the Draft view's sheets, kept until the next layout
const std::vector<RectF>& NotationPainting::draftSheets() const
{
    const std::vector<Page*>& pages = score()->pages();

    // drop them after an edit or a layout of this notation
    if (m_draftSheetsSubscribedScore != score()) {
        NotationPainting* self = const_cast<NotationPainting*>(this);
        score()->changesChannel().onReceive(self, [self](const engraving::ScoreChanges&) {
            self->invalidateDraftSheets();
        });
        m_notation->notationChanged().onReceive(self, [self](const RectF&) {
            self->invalidateDraftSheets();
        });
        m_draftSheetsSubscribedScore = score();
    }

    // and in any case when the pages are not the ones they were made for
    const bool samePages = m_draftSheetPages.size() == pages.size()
                           && std::equal(pages.begin(), pages.end(), m_draftSheetPages.begin());
    if (!m_draftSheetsValid || !samePages) {
        m_draftSheetPages.assign(pages.begin(), pages.end());
        m_draftSheets.clear();
        m_draftSheets.reserve(pages.size());
        for (const Page* page : pages) {
            m_draftSheets.push_back(fontdaw::draftSheetRect(page));
        }
        m_draftSheetsValid = true;
        ++m_draftSheetComputations;
    }
    return m_draftSheets;
}

RectF NotationPainting::draftSheet(const Page* page) const
{
    const std::vector<RectF>& sheets = draftSheets();
    const size_t index = page->pageNumber();
    if (index < sheets.size() && index < m_draftSheetPages.size() && m_draftSheetPages[index] == page) {
        return sheets[index];
    }
    return page->ldata()->bbox();
}

void NotationPainting::invalidateDraftSheets() const
{
    m_draftSheetsValid = false;
}

RectF NotationPainting::draftContentRect() const
{
    if (!score()) {
        return RectF();
    }

    RectF result;
    const std::vector<RectF>& sheets = draftSheets();
    const std::vector<Page*>& pages = score()->pages();
    for (size_t i = 0; i < pages.size() && i < sheets.size(); ++i) {
        result.unite(sheets[i].translated(pages[i]->pos()));
    }
    return result;
}
