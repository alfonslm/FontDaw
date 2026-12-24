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

#pragma once

#include <memory>

#include "../inotationpainting.h"

#include <vector>

#include "async/asyncable.h"
#include "modularity/ioc.h"
#include "../inotationconfiguration.h"
#include "../view/inotationviewconfiguration.h"
#include "engraving/iengravingconfiguration.h"
#include "engraving/rendering/iscorerenderer.h"
#include "ui/iuicontextconfiguration.h"

#include "fontdawinvertedimages.h"
#include "fontdawlightnessinversion.h"

namespace mu::engraving {
class Score;
class Page;
}

namespace mu::notation {
class Notation;
class NotationPainting : public INotationPainting, public muse::Contextable, public muse::async::Asyncable // FontDaw (FD-233): Asyncable
{
    muse::GlobalInject<INotationViewConfiguration> notationViewConfiguration;
    muse::GlobalInject<engraving::IEngravingConfiguration> engravingConfiguration;
    muse::GlobalInject<engraving::rendering::IScoreRenderer> scoreRenderer;
    muse::ContextInject<muse::ui::IUiContextConfiguration> uiConfiguration = { this };

public:
    NotationPainting(Notation* notation);
    ~NotationPainting() override; // FontDaw (FD-174)

    void setViewMode(const ViewMode& viewMode) override;
    ViewMode viewMode() const override;
    muse::async::Notification viewModeChanged() const override;

    muse::RectF draftContentRect() const override; // FontDaw (FD-233)
    size_t fontdawDraftSheetComputations() const { return m_draftSheetComputations; } // FontDaw (FD-233): for the tests

    int pageCount() const override;
    muse::SizeF pageSizeInch() const override;
    muse::SizeF pageSizeInch(const Options& opt) const override;

    void paintView(muse::draw::Painter* painter, const ViewOptions& viewOpt) override;
    void paintPdf(muse::draw::Painter* painter, const Options& opt) override;
    void paintPrint(muse::draw::Painter* painter, const Options& opt) override;
    void paintPng(muse::draw::Painter* painter, const Options& opt) override;

private:
    mu::engraving::Score* score() const;

    bool isPaintPageBorder() const;
    void doPaint(muse::draw::Painter* painter, const Options& opt, const muse::draw::Pixmap& pageWallpaper = muse::draw::Pixmap(),
                 bool isOutput = false); // FontDaw: isOutput (S4)
    void paintPageBorder(muse::draw::Painter* painter, const mu::engraving::Page* page) const;
    void paintPageSheet(muse::draw::Painter* painter, const engraving::Page* page, const muse::RectF& pageRect, bool printPageBackground,
                        const muse::draw::Pixmap& pageWallpaper) const;

    Notation* m_notation = nullptr;

    muse::async::Notification m_viewModeChanged;

    // FontDaw (FD-174): the Draft view is laid out as PAGE and drawn without page edges
    bool m_draftView = false;
    void setInversionHooks(Options& opt); // screen only, when the view inverts
    void paintDraftSheets(muse::draw::Painter* painter, const muse::RectF& frameRect, const muse::draw::Pixmap& pageWallpaper) const; // FontDaw (FD-233)

    // FontDaw (FD-233): the Draft view's sheets, one per page in page coordinates, kept until the
    // next layout (Page::tbbox scans every element of a page, too slow for every repaint)
    const std::vector<muse::RectF>& draftSheets() const;
    muse::RectF draftSheet(const engraving::Page* page) const;
    void invalidateDraftSheets() const;
    mutable std::vector<const engraving::Page*> m_draftSheetPages;
    mutable std::vector<muse::RectF> m_draftSheets;
    mutable bool m_draftSheetsValid = false;
    mutable const engraving::Score* m_draftSheetsSubscribedScore = nullptr;
    mutable size_t m_draftSheetComputations = 0;
    fontdaw::LightnessInversion m_inversion; // colours; images use the app's fontdaw::InvertedImages
};
}
