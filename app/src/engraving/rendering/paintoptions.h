/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2025 MuseScore Limited and others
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

#include "types/color.h"

namespace muse::draw {
class Painter;
}

namespace mu::engraving {
class EngravingItem;
class Image;
}

namespace mu::engraving::rendering {
struct PaintOptions
{
    bool isPrinting = false;
    bool invertColors = false;

    // Paint items with their literal color, without substituting the user's displayed default color
    bool ignoreDisplayedDefaultColor = false;

    std::function<muse::Color(const EngravingItem* item, muse::Color defaultColor)> overrideItemColor;

    // FontDaw (FD-174): the lightness inversion of the dark theme. Set by NotationPainting on screen
    // paths only, empty everywhere else; both matter only when invertColors is true.
    // invertUserColor replaces Color::inverted() for colours a user gave to elements, frame and
    // background colours of text; drawInvertedImage draws an image inverted and returns true, or
    // returns false to let the image be drawn as usual.
    std::function<muse::Color(const muse::Color&)> invertUserColor;
    std::function<bool(const Image* image, muse::draw::Painter* painter)> drawInvertedImage;
};
}
