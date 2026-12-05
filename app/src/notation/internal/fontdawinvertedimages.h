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

// FontDaw (FD-174): images in a score drawn with the lightness inversion, for the themed views in
// the dark theme (owner, 19 November 2026: every image is inverted; RC2, 1 December 2026).
//
// Used through engraving::rendering::PaintOptions::drawInvertedImage, which NotationPainting sets
// on screen paths only. Print, export and the Page view never come here.
//
// One cache for the whole app (every open score, part and view), bounded by bytes and evicted least
// recently used first, keyed by content, never by an item pointer:
// - a raster image is inverted once per image-store entry (the 16-byte hash of the file the score
//   holds), so copies of one image share it and an undo or relayout does not redo it. An image
//   larger than maxSide on its longest side is scaled down first, which bounds the first
//   inversion of a large scan;
// - an SVG is rendered at the size it is drawn at, rounded up to the next step of a factor of
//   sqrt(2) (so zooming in and out reuses a few renders), capped at maxSide, then inverted.
// The world transform of the notation view includes the screen's device-pixel ratio, so sizes are
// in device pixels and an SVG stays sharp on a high-density screen.
// Painting runs on the render thread with the GUI thread blocked; a mutex guards the cache all the
// same, since several views may paint.

#pragma once

#include <cstddef>
#include <list>
#include <mutex>
#include <string>
#include <unordered_map>

#include <QImage>
#include <QPixmap>

#include "draw/types/color.h"

#include "fontdawlightnessinversion.h"

namespace muse::draw {
class Painter;
}

namespace mu::engraving {
class Image;
}

namespace mu::notation::fontdaw {
class InvertedImages
{
public:
    static constexpr int maxSide = 2048;                         // pixels, longest side of an inverted image
    static constexpr int minSvgSide = 64;                        // pixels, smallest SVG render
    static constexpr size_t defaultBudget = 192u * 1024u * 1024u; // bytes, all cached images together

    // The app's cache
    static InvertedImages& instance();

    explicit InvertedImages(size_t budget = defaultBudget);

    // Draws item lightness-inverted, in item coordinates, as TDraw::draw(const Image*) would draw
    // it, for the given inverted notation and page colours. Returns false when it did not draw (no
    // image data, no hash): the caller then draws as usual.
    bool draw(const engraving::Image* item, muse::draw::Painter* painter, const muse::Color& invertedDefault,
              const muse::Color& invertedPage);

    // The size an SVG is rendered at for a wanted size in device pixels: the longest side rounded up
    // to the next step of sqrt(2) from minSvgSide, at most maxSide, the other side in proportion
    static QSize svgRenderSize(double width, double height);

    // Drops every cached image, under the lock: when the score is no longer inverted, and when the
    // last score closes (NotationConfiguration, NotationPainting)
    void releaseAll();

    // The cache itself, public for the tests. These do not take the lock: draw() calls them with it
    // held, and the tests use a cache of their own on one thread.
    const QPixmap* find(const std::string& key);
    const QPixmap& insert(const std::string& key, const QImage& image);
    size_t bytes() const { return m_bytes; }
    size_t count() const { return m_entries.size(); }
    void clear();

private:
    bool drawRaster(const engraving::Image* item, muse::draw::Painter* painter, const std::string& key);
    bool drawSvg(const engraving::Image* item, muse::draw::Painter* painter, const std::string& key);

    struct Entry {
        std::string key;
        QPixmap pixmap;
        size_t bytes = 0;
    };

    const size_t m_budget;
    std::list<Entry> m_entries; // most recently used first
    std::unordered_map<std::string, std::list<Entry>::iterator> m_index;
    size_t m_bytes = 0;

    LightnessInversion m_inversion;
    std::mutex m_mutex;
};
}
