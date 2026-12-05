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

#include "fontdawinvertedimages.h"

#include <algorithm>
#include <cmath>

#include "draw/painter.h"
#include "draw/svgrenderer.h"
#include "draw/types/pixmap.h"

#include "engraving/dom/image.h"
#include "engraving/dom/imageStore.h"
#include "engraving/dom/mscore.h"

using namespace muse;
using namespace muse::draw;
using namespace mu::engraving;

namespace mu::notation::fontdaw {
InvertedImages& InvertedImages::instance()
{
    // never destroyed: it holds pixmaps, which must not outlive the application object
    static InvertedImages* images = new InvertedImages();
    return *images;
}

InvertedImages::InvertedImages(size_t budget)
    : m_budget(budget)
{
}

QSize InvertedImages::svgRenderSize(double width, double height)
{
    const double longest = std::max(width, height);
    if (longest <= 0.0) {
        return QSize();
    }

    double side = minSvgSide;
    while (side < longest && side < maxSide) {
        side *= 1.4142135623730951; // sqrt(2)
    }
    side = std::min(side, static_cast<double>(maxSide));

    const double f = side / longest;
    return QSize(std::max(1, static_cast<int>(std::ceil(width * f))), std::max(1, static_cast<int>(std::ceil(height * f))));
}

const QPixmap* InvertedImages::find(const std::string& key)
{
    auto it = m_index.find(key);
    if (it == m_index.end()) {
        return nullptr;
    }
    m_entries.splice(m_entries.begin(), m_entries, it->second);
    return &m_entries.front().pixmap;
}

const QPixmap& InvertedImages::insert(const std::string& key, const QImage& image)
{
    if (auto it = m_index.find(key); it != m_index.end()) {
        m_bytes -= it->second->bytes;
        m_entries.erase(it->second);
        m_index.erase(it);
    }

    const size_t size = static_cast<size_t>(image.width()) * static_cast<size_t>(image.height()) * 4u;
    // least recently used first, keeping at least the new entry
    while (!m_entries.empty() && m_bytes + size > m_budget) {
        m_bytes -= m_entries.back().bytes;
        m_index.erase(m_entries.back().key);
        m_entries.pop_back();
    }

    m_entries.push_front({ key, QPixmap::fromImage(image), size });
    m_index[key] = m_entries.begin();
    m_bytes += size;
    return m_entries.front().pixmap;
}

void InvertedImages::releaseAll()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    clear();
}

void InvertedImages::clear()
{
    m_entries.clear();
    m_index.clear();
    m_bytes = 0;
}

bool InvertedImages::draw(const Image* item, Painter* painter, const Color& invertedDefault, const Color& invertedPage)
{
    const ImageStoreItem* store = item->storeItem();
    if (!store || store->hash().size() != 16) {
        return false;
    }

    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_inversion.setAnchors(invertedDefault, invertedPage)) {
        clear();
    }

    const std::string key(reinterpret_cast<const char*>(store->hash().constData()), store->hash().size());

    switch (item->imageType()) {
    case ImageType::RASTER: return drawRaster(item, painter, key);
    case ImageType::SVG: return drawSvg(item, painter, key);
    default: return false;
    }
}

bool InvertedImages::drawRaster(const Image* item, Painter* painter, const std::string& key)
{
    if (!item->rasterImage() || item->rasterImage()->isNull()) {
        return false;
    }

    const QPixmap* pixmap = find(key);
    if (!pixmap) {
        QImage source = Pixmap::toQImage(*item->rasterImage());
        if (source.isNull()) {
            return false;
        }
        if (source.width() > maxSide || source.height() > maxSide) {
            source = source.scaled(maxSide, maxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        pixmap = &insert(key, m_inversion.mapImage(source));
    }

    if (pixmap->isNull() || pixmap->width() == 0 || pixmap->height() == 0) {
        return false;
    }

    // the same size as TDraw::draw(const Image*)
    const SizeF s = item->sizeIsSpatium() ? item->size() * item->spatium() : item->size() * DPMM;
    painter->save();
    painter->scale(s.width() / pixmap->width(), s.height() / pixmap->height());
    painter->drawPixmap(PointF(0, 0), *pixmap);
    painter->restore();
    return true;
}

bool InvertedImages::drawSvg(const Image* item, Painter* painter, const std::string& key)
{
    SvgRenderer* svg = item->svgRenderer();
    if (!svg) {
        return false;
    }

    const RectF bbox = item->ldata()->bbox();
    const double scale = std::abs(painter->worldTransform().m11());
    if (bbox.isEmpty() || scale <= 0.0) {
        return false;
    }

    const QSize size = svgRenderSize(bbox.width() * scale, bbox.height() * scale);
    const std::string sizedKey = key + '/' + std::to_string(size.width()) + 'x' + std::to_string(size.height());

    const QPixmap* pixmap = find(sizedKey);
    if (!pixmap) {
        QImage image(size, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        {
            Painter imagePainter(&image, "fontdaw_inverted_svg");
            svg->render(&imagePainter, RectF(0, 0, size.width(), size.height()));
            imagePainter.endDraw();
        }
        pixmap = &insert(sizedKey, m_inversion.mapImage(image));
    }

    painter->save();
    painter->translate(bbox.topLeft());
    painter->scale(bbox.width() / pixmap->width(), bbox.height() / pixmap->height());
    painter->drawPixmap(PointF(0, 0), *pixmap);
    painter->restore();
    return true;
}
}
