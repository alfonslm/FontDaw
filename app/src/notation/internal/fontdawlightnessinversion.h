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

// FontDaw (FD-174): the lightness inversion for the dark theme.
//
// Replaces upstream's RGB inversion (Color::inverted() in EngravingItem::curColor) for colours a
// user gave to elements, and inverts images the same way (owner, 19 November 2026; method in
// docs/fontdaw/design/print-view/README.md, "Lightness inversion"):
//   OKLCH, hue and chroma kept (chroma reduced until the colour fits sRGB), new lightness chosen
//   so that contrast_dark = contrast_white ^ k against the inverted page colour, with
//   k = ln(contrast(invertedDefault, invertedPage)) / ln 21. Black lands on the inverted default
//   colour, white on the inverted page colour.
// Alpha is kept. Default-coloured items do not come here (they already take the inverted default
// colour in curColor); selection, drop-target, invisible and accent colours never come here.
//
// Hooked in through two new fields of engraving::rendering::PaintOptions (invertUserColor,
// drawInvertedImage), set by NotationPainting on screen paths only when the view inverts
// (fontdaw::viewInvertsScore). Print, export and the Page view never see it.

#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include <QImage>

#include "draw/types/color.h"

namespace mu::notation::fontdaw {
class LightnessInversion
{
public:
    // The two colours the mapping is anchored to: the inverted displayed default colour
    // (engraving/colors/invertedDisplayedDefaultColor, #CBCBCD) and the inverted page colour
    // (ui/canvas/foreground/invertedColor, #141416). Changing either clears the caches and returns
    // true, so callers can drop what they derived from the mapping.
    bool setAnchors(const muse::Color& invertedDefault, const muse::Color& invertedPage);

    // One colour. Cached by RGBA value (the colours of a score are few); GUI/render thread only,
    // like the rest of painting (the notation view paints with the GUI thread blocked).
    muse::Color map(const muse::Color& color) const;

    // A whole image, for TDraw::draw(const Image*): through a 33x33x33 lookup table built from
    // map() once per anchor pair, trilinear, premultiplied alpha handled. The result is cached by
    // the caller (fontdawinvertedimages.h), not here.
    QImage mapImage(const QImage& image) const;

private:
    struct Params {
        double k = 1.0; // ln(contrast(invertedDefault, invertedPage)) / ln 21
        double pageL = 0.0; // OKLab lightness of the inverted page colour
        double pageLum = 0.0; // WCAG relative luminance of the inverted page colour
        bool lightPage = false; // the inverted page is lighter than the inverted default colour
    };

    const Params& params() const;
    muse::Color compute(const muse::Color& color) const;
    void buildLookupTable() const;

    muse::Color m_invertedDefault { 0xCB, 0xCB, 0xCD };
    muse::Color m_invertedPage { 0x14, 0x14, 0x16 };

    // Everything below is derived from the anchors and rebuilt lazily. No locks: the object is
    // used from the GUI/render thread only.
    mutable bool m_paramsValid = false;
    mutable Params m_params;
    mutable std::unordered_map<uint32_t, uint32_t> m_cache;
    mutable std::vector<uint8_t> m_lut; // 33*33*33 RGB triples, empty until first needed
};
}
