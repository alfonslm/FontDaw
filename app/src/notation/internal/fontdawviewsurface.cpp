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

#include "fontdawviewsurface.h"

#include <cmath>

#include "draw/painter.h"
#include "draw/types/font.h"
#include "draw/types/pen.h"

using namespace muse;
using namespace muse::draw;

namespace mu::notation::fontdaw {
Color pageEndColor(const Color& surface, const Color& notation)
{
    constexpr double share = 0.3;
    auto mix = [](int s, int n) { return static_cast<int>(std::lround(s + (n - s) * share)); };
    return Color(mix(surface.red(), notation.red()), mix(surface.green(), notation.green()),
                 mix(surface.blue(), notation.blue()));
}

void paintPageEnds(Painter* painter, const RectF& pageRect, int pageNumber, const Color& color, double insetPx)
{
    const double scale = std::abs(painter->worldTransform().m11());
    if (scale <= 0.0) {
        return;
    }

    // one device pixel, insetPx device pixels inside the page rect
    const double px = 1.0 / scale;
    const double inner = insetPx * px;
    const double right = pageRect.right() - inner - px / 2;
    const double bottom = pageRect.bottom() - inner - px / 2;

    painter->save();
    painter->setBrush(BrushStyle::NoBrush);
    painter->setPen(Pen(color, px, PenStyle::DashLine, PenCapStyle::FlatCap));
    painter->drawLine(LineF(right, pageRect.top() + inner, right, bottom));
    painter->drawLine(LineF(pageRect.left() + inner, bottom, right, bottom));

    // the page number at a fixed screen size, inside the bottom-right corner
    constexpr int numberPixelSize = 11;
    constexpr double inset = 6.0; // device pixels from the line
    painter->translate(right - inset * px, bottom - inset * px);
    painter->scale(px, px);
    Font font;
    font.setPixelSize(numberPixelSize);
    painter->setFont(font);
    painter->setPen(color);
    const RectF box(-200.0, -2.0 * numberPixelSize, 200.0, 2.0 * numberPixelSize);
    painter->drawText(box, AlignRight | AlignBottom, TextDontClip, String::number(pageNumber));
    painter->restore();
}
}
