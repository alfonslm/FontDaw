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

#include "../fontdawdraftsheets.h"

#include <cmath>

#include "engraving/dom/mscore.h"
#include "engraving/dom/page.h"

using namespace muse;

namespace mu::notation::fontdaw {
RectF draftSheetRect(const engraving::Page* page)
{
    const RectF pageRect = page->ldata()->bbox();
    const RectF content = page->tbbox();

    // grow only the sides the content goes beyond, with a little room past the content
    const double pad = DRAFT_SHEET_GROWTH_PAD_MM * engraving::DPMM;
    double left = pageRect.left();
    double top = pageRect.top();
    double right = pageRect.right();
    double bottom = pageRect.bottom();
    if (content.left() < left) {
        left = content.left() - pad;
    }
    if (content.top() < top) {
        top = content.top() - pad;
    }
    if (content.right() > right) {
        right = content.right() + pad;
    }
    if (content.bottom() > bottom) {
        bottom = content.bottom() + pad;
    }
    return RectF(left, top, right - left, bottom - top);
}

Color draftCanvasColor(const Color& sheet, const Color& background)
{
    constexpr double share = 0.5;
    auto mix = [](int s, int b) { return static_cast<int>(std::lround(s + (b - s) * share)); };
    return Color(mix(sheet.red(), background.red()), mix(sheet.green(), background.green()),
                 mix(sheet.blue(), background.blue()));
}
}
