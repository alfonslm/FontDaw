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

// FontDaw (FD-313 figured-bass-paren)

#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "draw/bufferedpaintprovider.h"
#include "draw/painter.h"

#include "engraving/dom/figuredbass.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/segment.h"
#include "engraving/rendering/iscorerenderer.h"

#include "utils/scorerw.h"

using namespace mu::engraving;
using namespace muse::draw;

class Engraving_FiguredBassTests : public ::testing::Test
{
};

static void collectTextSizes(const DrawData& data, const DrawData::Item& item, std::vector<double>& sizes)
{
    for (const DrawData::Data& d : item.datas) {
        for (size_t i = 0; i < d.texts.size(); ++i) {
            sizes.push_back(data.states.at(d.state).font.pointSizeF());
        }
    }
    for (const DrawData::Item& child : item.chilren) {
        collectTextSizes(data, child, sizes);
    }
}

// FD-313 figured-bass-paren: the closing parenthesis of a continuation line has the size of the figure, on a device of
// any dpi (the provider's is 360, engraving's 1200)
TEST_F(Engraving_FiguredBassTests, closingParenthesisHasTheFiguresSize)
{
    MasterScore* score = ScoreRW::readScore(String(u"copypastesymbollist_data/copypastesymbollist-figuredbass.mscx"));
    ASSERT_TRUE(score);

    // [GIVEN] a figure with a continuation line and a closing parenthesis after it
    FiguredBass* figuredBass = nullptr;
    for (Segment* s = score->firstSegment(SegmentType::ChordRest); s && !figuredBass; s = s->next1(SegmentType::ChordRest)) {
        for (EngravingItem* e : s->annotations()) {
            if (e->isFiguredBass()) {
                figuredBass = toFiguredBass(e);
                break;
            }
        }
    }
    ASSERT_TRUE(figuredBass);
    ASSERT_FALSE(figuredBass->items().empty());
    FiguredBassItem* item = figuredBass->items().front();
    item->setContLine(FiguredBassItem::ContLine::SIMPLE);
    item->setParenth5(FiguredBassItem::Parenthesis::ROUNDCLOSED);
    score->doLayout();

    // [WHEN] it is painted
    auto provider = std::make_shared<BufferedPaintProvider>();
    {
        Painter painter(provider, "figuredbass");
        rendering::PaintOptions opt;
        opt.isPrinting = true;
        muse::GlobalInject<rendering::IScoreRenderer> renderer;
        renderer()->paintItem(painter, figuredBass, opt);
    }

    // [THEN] both texts of the item, and those of the other figures, have one size
    std::vector<double> sizes;
    collectTextSizes(*provider->drawData(), provider->drawData()->item, sizes);
    ASSERT_GE(sizes.size(), 2u);
    for (double size : sizes) {
        EXPECT_DOUBLE_EQ(size, sizes.front());
    }

    delete score;
}
