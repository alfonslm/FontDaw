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

// FontDaw (FD-324 singledraw-double-scale)

#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "draw/bufferedpaintprovider.h"
#include "draw/painter.h"

#include "engraving/dom/bend.h"
#include "engraving/dom/chord.h"
#include "engraving/dom/factory.h"
#include "engraving/dom/figuredbass.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/note.h"
#include "engraving/dom/segment.h"
#include "engraving/rendering/isinglerenderer.h"

#include "utils/scorerw.h"

using namespace mu::engraving;
using namespace muse::draw;

// The single-item renderer (palettes, the picture of a dragged item): every text of an item has the size that was set for
// it, on a device of any dpi (the provider's is 360, engraving's 1200)
class Engraving_SingleDrawTests : public ::testing::Test
{
public:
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

    static std::vector<double> textSizes(const EngravingItem* item)
    {
        auto provider = std::make_shared<BufferedPaintProvider>();
        {
            Painter painter(provider, "single");
            muse::GlobalInject<rendering::ISingleRenderer> renderer;
            renderer()->drawItem(item, &painter, rendering::PaintOptions());
        }
        std::vector<double> sizes;
        collectTextSizes(*provider->drawData(), provider->drawData()->item, sizes);
        return sizes;
    }
};

TEST_F(Engraving_SingleDrawTests, figuredBassClosingParenthesis)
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
    figuredBass->items().front()->setContLine(FiguredBassItem::ContLine::SIMPLE);
    figuredBass->items().front()->setParenth5(FiguredBassItem::Parenthesis::ROUNDCLOSED);
    score->doLayout();

    // [WHEN] the single-item renderer draws it, as for the picture of a drag
    const std::vector<double> sizes = textSizes(figuredBass);

    // [THEN] the parenthesis has the size of the figures
    ASSERT_EQ(sizes.size(), figuredBass->items().size() + 1);
    for (double size : sizes) {
        EXPECT_DOUBLE_EQ(size, sizes.front());
    }

    delete score;
}

TEST_F(Engraving_SingleDrawTests, bendLabels)
{
    MasterScore* score = ScoreRW::readScore(String(u"copypastesymbollist_data/copypastesymbollist-figuredbass.mscx"));
    ASSERT_TRUE(score);

    // [GIVEN] an old-style bend with two labels: a pre-bend, then up
    Note* note = nullptr;
    for (Segment* s = score->firstSegment(SegmentType::ChordRest); s && !note; s = s->next1(SegmentType::ChordRest)) {
        if (s->element(0) && s->element(0)->isChord()) {
            note = toChord(s->element(0))->upNote();
        }
    }
    ASSERT_TRUE(note);
    std::unique_ptr<Bend> bend(Factory::createBend(note));
    bend->setFontFace(u"Edwin");
    bend->setFontSize(8.0);
    bend->setPoints({ PitchValue(0, 100), PitchValue(60, 200) });
    muse::GlobalInject<rendering::ISingleRenderer> renderer;
    renderer()->layoutItem(bend.get());

    // [WHEN] the single-item renderer draws it
    const std::vector<double> sizes = textSizes(bend.get());

    // [THEN] both labels have one size
    ASSERT_EQ(sizes.size(), 2u);
    EXPECT_DOUBLE_EQ(sizes[0], sizes[1]);

    bend.reset();
    delete score;
}
