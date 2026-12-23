/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2023 MuseScore Limited and others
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

#include "layoutcontext.h"

namespace mu::engraving {
class BarLine;
class EngravingItem;
class Page;
class System;
class StaffLines;
class TextBase;
class SlurTieSegment;
enum class SegmentType;
}

namespace mu::engraving::rendering::score {
class MaskLayout
{
public:
    static void computeMasks(LayoutContext& ctx, Page* page);

private:
    // FontDaw (FD-280 midi-entry-slow): the texts of a system with their page position and page box, computed once per
    // system and sorted by the box's left edge, so that a barline looks only at the texts that can reach it. Before,
    // every barline of every staff asked every text of the system for its pagePos(): in continuous view, where the
    // whole score is one system, each edit cost barlines x texts of the whole score.
    // Assumed: every box has a width >= 0 and finite values (number_t turns non-finite ones into 0); the index's search
    // (maskBarlineForText) is a superset of the old test only for such boxes.
    struct SystemText {
        TextBase* text = nullptr;
        PointF pos;
        RectF box;          // ldata()->bbox() at pos
        size_t order = 0;   // index in collectAllSystemText's list: the masks are built in that order, as before
    };
    struct SystemTexts {
        std::vector<SystemText> byLeft;
        double maxWidth = 0.0;       // the widest box
        double maxFontScale = 0.0;   // the largest size() / 10, which bounds the collision padding
    };
    static SystemTexts makeSystemTexts(const std::vector<TextBase*>& allSystemText);

    static void computeBarlineMasks(const Segment* barlineSement, const System* system, const SystemTexts& systemTexts,
                                    LayoutContext& ctx);
    static void maskBarlineForText(BarLine* barline, const SystemTexts& systemTexts);
    static std::vector<TextBase*> collectAllSystemText(const System* system);

    static void computeSlurTieMasks(SlurTieSegment* slurTieSegment, bool maskOverSignatures, bool maskOverMeasureNumbers);
    static void collectSignaturesUnderSlurTie(const SlurTieSegment* slurTieSegment, staff_idx_t startStaffIdx, staff_idx_t endStaffIdx,
                                              std::vector<const EngravingItem*>& items);
    static void collectMeasureNumbersUnderSlurTie(const SlurTieSegment* slurTieSegment, staff_idx_t startStaffIdx, staff_idx_t endStaffIdx,
                                                  std::vector<const EngravingItem*>& items);

    static Shape createFilteredItemShape(const Shape& overlyingItemShape, const Shape& maskedItemShape, const double collisionPadding);
    static Shape createFilteredItemShape(const Shape& overlyingItemShape, const Shape& maskedItemShape,
                                         const double horizontalCollisionPadding, const double verticalCollisionPadding);

    static void cleanupMask(const Shape& itemShape, Shape& mask, double minFragmentLength);

    static void maskTABStringLinesForFrets(StaffLines* staffLines, const LayoutContext& ctx);
};
} // namespace mu::engraving::rendering::score
