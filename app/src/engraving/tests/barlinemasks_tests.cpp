/*
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * FontDaw
 * The notation-first DAW
 *
 * Copyright (C) 2026 FontDaw contributors
 * The reference functions below are copied from MuseScore's masklayout.cpp,
 * Copyright (C) 2023 MuseScore Limited and others.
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

// FD-280 (midi-entry-slow): the barline masks for texts are computed with an index of the system's texts by x
// (MaskLayout::makeSystemTexts). These tests compare every barline's mask with the algorithm as it was before that
// change, copied here verbatim as the reference, in line view and in page view.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "engraving/dom/barline.h"
#include "engraving/dom/chord.h"
#include "engraving/dom/factory.h"
#include "engraving/dom/jump.h"
#include "engraving/dom/lyrics.h"
#include "engraving/dom/marker.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/measurenumber.h"
#include "engraving/dom/note.h"
#include "engraving/dom/page.h"
#include "engraving/dom/parenthesis.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/staff.h"
#include "engraving/dom/stafftext.h"
#include "engraving/dom/system.h"
#include "engraving/dom/systemtext.h"
#include "engraving/dom/textbase.h"
#include "engraving/dom/textlinebase.h"

#include "utils/scorerw.h"

using namespace mu::engraving;

namespace {
const String VTEST_SCORES = String::fromUtf8(engraving_tests_DATA_ROOT) + u"/../../../vtest/scores/";

// ---- the reference: masklayout.cpp before FD-280 ----

Shape createFilteredItemShape(const Shape& overlyingItemShape, const Shape& maskedItemShape, const double horizontalCollisionPadding,
                              const double verticalCollisionPadding);

Shape createFilteredItemShape(const Shape& overlyingItemShape, const Shape& maskedItemShape, const double collisionPadding)
{
    return createFilteredItemShape(overlyingItemShape, maskedItemShape, collisionPadding, collisionPadding);
}

Shape createFilteredItemShape(const Shape& overlyingItemShape, const Shape& maskedItemShape,
                                          const double horizontalCollisionPadding, const double verticalCollisionPadding)
{
    Shape filteredItemShape;
    filteredItemShape.elements().reserve(overlyingItemShape.elements().size());
    for (const ShapeElement& el : overlyingItemShape.elements()) {
        Shape padded = el.adjusted(-horizontalCollisionPadding, -verticalCollisionPadding,
                                   horizontalCollisionPadding, verticalCollisionPadding);
        if (maskedItemShape.intersects(padded)) {
            filteredItemShape.add(el);
        }
    }
    return filteredItemShape;
}

void cleanupMask(const Shape& itemShape, Shape& mask, double minFragmentLength)
{
    for (size_t i = 0; i < mask.size(); ++i) {
        ShapeElement& el = mask.elements()[i];

        if (std::abs(el.top() - itemShape.top()) < minFragmentLength) {
            el.adjust(0.0, -minFragmentLength, 0.0, 0.0);
        }
        if (std::abs(itemShape.bottom() - el.bottom()) < minFragmentLength) {
            el.adjust(0.0, 0.0, 0.0, minFragmentLength);
        }
        if (std::abs(el.left() - itemShape.left()) < minFragmentLength) {
            el.adjust(-minFragmentLength, 0.0, 0.0, 0.0);
        }
        if (std::abs(itemShape.right() - el.right()) < minFragmentLength) {
            el.adjust(0.0, 0.0, minFragmentLength, 0.0);
        }

        for (size_t j = i + 1; j < mask.size(); ++j) {
            ShapeElement& otherEl = mask.elements()[j];
            if (intersects(el.left(), el.right(), otherEl.left(), otherEl.right())) {
                bool otherIsBelow = otherEl.y() > el.y();
                double vertClearance = otherIsBelow ? otherEl.top() - el.bottom() : el.top() - otherEl.bottom();
                if (vertClearance < minFragmentLength) {
                    (otherIsBelow ? el : otherEl).adjust(0.0, 0.0, 0.0, minFragmentLength);
                }
            }
            if (intersects(el.top(), el.bottom(), otherEl.top(), el.bottom())) {
                bool otherIsRight = otherEl.x() > el.x();
                double horClearance = otherIsRight ? otherEl.left() - el.right() : el.left() - otherEl.right();
                if (horClearance < minFragmentLength) {
                    (otherIsRight ? el : otherEl).adjust(0.0, 0.0, minFragmentLength, 0.0);
                }
            }
        }
    }
}

std::vector<TextBase*> collectAllSystemText(const System* system)
{
    std::vector<TextBase*> allText;

    for (const MeasureBase* mb : system->measures()) {
        if (!mb->isMeasure()) {
            continue;
        }
        const Measure* measure = toMeasure(mb);
        for (staff_idx_t i = 0; i < measure->mstaves().size(); ++i) {
            if (measure->showMeasureNumberOnStaff(i)) {
                if (MeasureNumber* measureNumber = measure->measureNumber(i)) {
                    allText.push_back(measureNumber);
                }
            }
        }
        for (EngravingItem* item : measure->el()) {
            const SysStaff* staff = system ? system->staff(item->staffIdx()) : nullptr;
            const bool staffVisible = staff && staff->show();
            if ((item->isMarker() || item->isJump()) && item->visible() && staffVisible) {
                allText.push_back(toTextBase(item));
            }
        }
        for (const Segment& s : measure->segments()) {
            if (!s.isType(SegmentType::Duration) || !s.enabled()) {
                continue;
            }
            for (EngravingItem* annotation : s.annotations()) {
                const SysStaff* staff = system ? system->staff(annotation->staffIdx()) : nullptr;
                const bool staffVisible = staff && staff->show();
                if (annotation->isTextBase() && annotation->visible() && staffVisible) {
                    allText.push_back(toTextBase(annotation));
                }
            }
            if (!s.isChordRestType()) {
                continue;
            }
            for (EngravingItem* chordRest : s.elist()) {
                if (!chordRest || !system->staff(chordRest->staffIdx())->show()) {
                    continue;
                }
                for (Lyrics* lyr : toChordRest(chordRest)->lyrics()) {
                    if (lyr->visible()) {
                        allText.push_back(lyr);
                    }
                }
            }
        }
    }

    for (SpannerSegment* spannerSegment : system->spannerSegments()) {
        if (!spannerSegment->isTextLineBaseSegment() || !system->staff(spannerSegment->staffIdx())->show()
            || !spannerSegment->getProperty(Pid::VISIBLE).toBool()) {
            continue;
        }
        TextLineBaseSegment* textLineBaseSegment = static_cast<TextLineBaseSegment*>(spannerSegment);
        Text* beginText = textLineBaseSegment->text();
        Text* endText = textLineBaseSegment->endText();
        if (beginText && !beginText->empty()) {
            allText.push_back(beginText);
        }
        if (endText && !endText->empty()) {
            allText.push_back(endText);
        }
    }

    return allText;
}

Shape maskBarlineForText(const BarLine* barline, const std::vector<TextBase*>& allSystemText)
{
    PointF barlinePos = barline->pagePos();
    Shape barlineShape = barline->shape().translated(barlinePos);

    Shape mask;
    const double spatium = barline->spatium();

    for (TextBase* text : allSystemText) {
        const double fontSizeScaleFactor = text->size() / 10.0;
        const double collisionPadding = 0.2 * spatium * fontSizeScaleFactor;
        const bool hasFrame = text->frameType() != FrameType::NO_FRAME;
        const bool useHighResShape = !text->isDynamic() && !text->hasFrame();
        const double maskPadding = hasFrame ? 0.0 : std::clamp(0.5 * spatium * fontSizeScaleFactor, 0.1 * spatium, spatium);

        PointF textPos = text->pagePos();
        if (!barlineShape.intersects(text->ldata()->bbox().translated(textPos).padded(collisionPadding))) {
            continue;
        }

        Shape textShape = (useHighResShape ? text->ldata()->highResShape() : text->ldata()->shape()).translated(textPos);

        Shape filteredTextShape = createFilteredItemShape(textShape, barlineShape, collisionPadding);
        if (filteredTextShape.empty()) {
            continue;
        }

        filteredTextShape = filteredTextShape.bbox();
        filteredTextShape.pad(maskPadding);

        mask.add(filteredTextShape.translate(-barlinePos));
    }

    if (mask.empty()) {
        return mask;
    }

    // Ensure that we don't leave tiny barline fragments. If two masking
    // elements are too close to each other we extend them to join.
    barlineShape.translate(-barlinePos);
    const double minFragmentLengh = 0.5 * spatium;
    cleanupMask(barlineShape, mask, minFragmentLengh);

    return mask;
}

// ---- the comparison ----

bool sameShape(const Shape& a, const Shape& b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        const RectF& x = a.elements()[i];
        const RectF& y = b.elements()[i];
        if (std::abs(x.left() - y.left()) > 1e-9 || std::abs(x.top() - y.top()) > 1e-9 || std::abs(x.width() - y.width()) > 1e-9
            || std::abs(x.height() - y.height()) > 1e-9) {
            return false;
        }
    }
    return true;
}

struct Counts {
    int barlines = 0;
    int masked = 0;
    int differ = 0;
};

// computeMasks' loop over the barlines, with the reference
Counts compareBarlineMasks(MasterScore* score, const std::string& what)
{
    Counts c;
    if (!score->style().styleB(Sid::maskBarlinesForText)) {
        return c;
    }
    for (const Page* page : score->pages()) {
        for (const System* system : page->systems()) {
            const std::vector<TextBase*> allSystemText = collectAllSystemText(system);
            for (MeasureBase* mb : system->measures()) {
                if (!mb->isMeasure()) {
                    continue;
                }
                Measure* measure = toMeasure(mb);
                for (const Segment& seg : measure->segments()) {
                    if (!seg.isType(SegmentType::BarLineTypes)) {
                        continue;
                    }
                    if (seg.measure()->isLastInSystem() && &seg == seg.measure()->lastEnabled()) {
                        continue;
                    }
                    for (staff_idx_t staffIdx = 0; staffIdx < score->nstaves(); ++staffIdx) {
                        if (!system->staff(staffIdx)->show()) {
                            continue;
                        }
                        const BarLine* barline = toBarLine(seg.element(staff2track(staffIdx)));
                        if (!barline || !barline->spanStaff()) {
                            continue;
                        }
                        ++c.barlines;
                        const Shape want = maskBarlineForText(barline, allSystemText);
                        const Shape& got = barline->ldata()->mask();
                        if (!want.empty()) {
                            ++c.masked;
                        }
                        if (!sameShape(want, got)) {
                            ++c.differ;
                            ADD_FAILURE() << what << ": barline mask differs, bar " << measure->measureNumber() + 1 << " staff "
                                          << staffIdx << ": reference " << want.size() << " rects, got " << got.size();
                        }
                    }
                }
            }
        }
    }
    return c;
}
}

// [GIVEN] scores with texts (staff and system text, tempo text, rehearsal marks, markers, jumps, measure numbers,
// dynamics, chord symbols) that cross barlines [WHEN] laid out in line view and in page view [THEN] every barline's mask
// equals the reference algorithm's, and some barlines are masked at all.
TEST(Engraving_BarlineMasksTests, SameMasksAsTheReference)
{
    int masked = 0;
    int barlines = 0;
    for (const char16_t* name : { u"masking-1.mscz", u"lyrics-centered-grand-staff.mscz", u"dynamics-1.mscz",
                                  u"harmony-1.mscx", u"jumps.mscz", u"marker-1.mscz", u"marker-2.mscz",
                                  u"bravura-text-1.mscx", u"justify-text.mscz" }) {
        std::unique_ptr<MasterScore> score(ScoreRW::readScore(VTEST_SCORES + name, true));
        ASSERT_TRUE(score) << String(name).toStdString();
        for (const LayoutMode mode : { LayoutMode::LINE, LayoutMode::PAGE }) {
            score->setLayoutMode(mode);
            score->doLayout();
            const Counts c = compareBarlineMasks(score.get(), String(name).toStdString()
                                                 + (mode == LayoutMode::LINE ? " (line view)" : " (page view)"));
            masked += c.masked;
            barlines += c.barlines;
            EXPECT_EQ(c.differ, 0) << String(name).toStdString();
        }
    }
    std::cout << "barline masks: " << barlines << " barlines compared, " << masked << " masked" << std::endl;
    EXPECT_GT(masked, 0) << "no barline was masked: the test proves nothing";
}

// The Fable check of #643, N2: a case built for the index. [GIVEN] a score with lyrics (the grand staff) and a longer one
// on several systems (moonlight, page view; one system in line view), with a text added at every chord or rest, in turn:
// a long staff text that runs across several barlines, placed below (next to the lyrics); a 40 pt text; a framed text; a
// system text; on both staves [THEN] every barline's mask equals the reference algorithm's, and many barlines are masked.
void addTextsEverywhere(MasterScore* score)
{
    score->startCmd(muse::TranslatableString::untranslatable("barline masks test"));
    int i = 0;
    for (Segment* s = score->firstMeasure()->first(SegmentType::ChordRest); s; s = s->next1(SegmentType::ChordRest), ++i) {
        TextBase* text = nullptr;
        switch (i % 4) {
        case 0: {
            StaffText* t = Factory::createStaffText(s);
            t->setPlainText(u"a long staff text that runs on across several barlines of the score");
            t->setPlacement(PlacementV::BELOW);
            text = t;
            break;
        }
        case 1: {
            StaffText* t = Factory::createStaffText(s);
            t->setPlainText(u"Forte");
            t->setSize(40.0);
            text = t;
            break;
        }
        case 2: {
            StaffText* t = Factory::createStaffText(s);
            t->setPlainText(u"framed text");
            t->setFrameType(FrameType::RECTANGLE);
            text = t;
            break;
        }
        default:
            text = Factory::createSystemText(s);
            text->setPlainText(u"system text over the barline");
            break;
        }
        text->setTrack((i / 4) % 2 ? staff2track(1) : staff2track(0));
        score->undoAddElement(text);
    }
    score->endCmd();
}

TEST(Engraving_BarlineMasksTests, WideLargeAndFramedTextsAcrossBarlines)
{
    int masked = 0;
    for (const bool moonlight : { false, true }) {
        std::unique_ptr<MasterScore> score(moonlight ? ScoreRW::readScore(String(u"all_elements_data/moonlight.mscx"))
                                           : ScoreRW::readScore(VTEST_SCORES + u"lyrics-centered-grand-staff.mscz", true));
        ASSERT_TRUE(score);
        ASSERT_GE(score->nstaves(), 2u);
        score->style().set(Sid::maskBarlinesForText, true);   // moonlight's own style has it off
        addTextsEverywhere(score.get());
        const std::string name = moonlight ? "moonlight" : "lyrics-centered-grand-staff";
        for (const LayoutMode mode : { LayoutMode::PAGE, LayoutMode::LINE }) {
            score->setLayoutMode(mode);
            score->doLayout();
            const std::string what = name + (mode == LayoutMode::LINE ? ", added texts (line view)" : ", added texts (page view)");
            const Counts c = compareBarlineMasks(score.get(), what);
            EXPECT_EQ(c.differ, 0) << what;
            masked += c.masked;
            std::cout << what << ": " << c.barlines << " barlines, " << c.masked << " masked" << std::endl;
        }
    }
    EXPECT_GT(masked, 50) << "too few barlines masked: the case does not test the index";
}
