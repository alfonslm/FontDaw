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

#include "fontdawlightnessinversion.h"

#include <algorithm>
#include <array>
#include <cmath>

using namespace muse;
using namespace mu::notation::fontdaw;

namespace {
constexpr int LUT_SIZE = 33;
constexpr int SEARCH_STEPS = 20; // 2^-20 is far below one 8-bit step

using Rgb = std::array<int, 3>;
using Vec3 = std::array<double, 3>;

double toLinear(double c)
{
    c /= 255.0;
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double fromLinear(double c)
{
    return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

// WCAG relative luminance of an sRGB colour (0..255 per channel)
double luminance(const Rgb& c)
{
    return 0.2126 * toLinear(c[0]) + 0.7152 * toLinear(c[1]) + 0.0722 * toLinear(c[2]);
}

double contrastOfLuminances(double a, double b)
{
    return a < b ? (b + 0.05) / (a + 0.05) : (a + 0.05) / (b + 0.05);
}

// sRGB (0..255) to OKLab (Björn Ottosson)
Vec3 toOklab(const Rgb& c)
{
    const double r = toLinear(c[0]);
    const double g = toLinear(c[1]);
    const double b = toLinear(c[2]);

    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);

    return { 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
             1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
             0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s };
}

// OKLab to linear sRGB, not clamped
Vec3 oklabToLinear(double L, double a, double b)
{
    const double l = std::pow(L + 0.3963377774 * a + 0.2158037573 * b, 3.0);
    const double m = std::pow(L - 0.1055613458 * a - 0.0638541728 * b, 3.0);
    const double s = std::pow(L - 0.0894841775 * a - 1.2914855480 * b, 3.0);

    return { 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
             -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
             -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s };
}

bool inGamut(const Vec3& v)
{
    constexpr double eps = 1e-6;
    return v[0] >= -eps && v[0] <= 1.0 + eps
           && v[1] >= -eps && v[1] <= 1.0 + eps
           && v[2] >= -eps && v[2] <= 1.0 + eps;
}

int toByte(double linear)
{
    const double c = fromLinear(std::clamp(linear, 0.0, 1.0));
    return std::clamp(static_cast<int>(std::lround(c * 255.0)), 0, 255);
}

// The sRGB colour with OKLab lightness L and hue h, with chroma C, or the largest chroma below C
// that fits into sRGB.
Rgb oklchToRgb(double L, double C, double h)
{
    const double cosH = std::cos(h);
    const double sinH = std::sin(h);

    Vec3 lin = oklabToLinear(L, C * cosH, C * sinH);
    if (!inGamut(lin)) {
        double lo = 0.0;
        double hi = C;
        for (int i = 0; i < SEARCH_STEPS; ++i) {
            const double mid = (lo + hi) / 2.0;
            if (inGamut(oklabToLinear(L, mid * cosH, mid * sinH))) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        lin = oklabToLinear(L, lo * cosH, lo * sinH);
    }

    return { toByte(lin[0]), toByte(lin[1]), toByte(lin[2]) };
}
}

bool LightnessInversion::setAnchors(const Color& invertedDefault, const Color& invertedPage)
{
    if (m_invertedDefault == invertedDefault && m_invertedPage == invertedPage) {
        return false;
    }

    m_invertedDefault = invertedDefault;
    m_invertedPage = invertedPage;

    m_paramsValid = false;
    m_cache.clear();
    m_lut.clear();
    return true;
}

const LightnessInversion::Params& LightnessInversion::params() const
{
    if (!m_paramsValid) {
        const Rgb def { m_invertedDefault.red(), m_invertedDefault.green(), m_invertedDefault.blue() };
        const Rgb page { m_invertedPage.red(), m_invertedPage.green(), m_invertedPage.blue() };

        m_params.pageLum = luminance(page);
        m_params.pageL = toOklab(page)[0];

        const double anchorContrast = contrastOfLuminances(luminance(def), m_params.pageLum);
        // A degenerate pair (no contrast) maps everything to the page colour's lightness; avoid k = 0/0
        m_params.k = anchorContrast > 1.0 ? std::log(anchorContrast) / std::log(21.0) : 1.0;
        // an inverted page lighter than the inverted notation colour is searched downwards
        m_params.lightPage = luminance(def) < m_params.pageLum;

        m_paramsValid = true;
    }
    return m_params;
}

Color LightnessInversion::compute(const Color& color) const
{
    const Params& p = params();

    const Rgb in { color.red(), color.green(), color.blue() };
    const Vec3 lab = toOklab(in);
    const double chroma = std::hypot(lab[1], lab[2]);
    const double hue = std::atan2(lab[2], lab[1]);

    const double contrastWhite = contrastOfLuminances(luminance(in), 1.0);
    const double target = std::pow(contrastWhite, p.k);

    // The contrast against the page grows the further the lightness moves away from the page's own
    // (contrast 1): towards white on a dark inverted page, towards black on a light one (a user may
    // set a light "inverted" page colour). nearL starts at the page's lightness, farL at the end of the range.
    double nearL = p.pageL;
    double farL = p.lightPage ? 0.0 : 1.0;
    for (int i = 0; i < SEARCH_STEPS; ++i) {
        const double mid = (nearL + farL) / 2.0;
        const Rgb candidate = oklchToRgb(mid, chroma, hue);
        if (contrastOfLuminances(luminance(candidate), p.pageLum) < target) {
            nearL = mid;
        } else {
            farL = mid;
        }
    }

    const Rgb out = oklchToRgb(farL, chroma, hue);
    return Color(out[0], out[1], out[2], color.alpha());
}

Color LightnessInversion::map(const Color& color) const
{
    if (color.alpha() == 0) {
        return color;
    }

    const uint32_t key = (static_cast<uint32_t>(color.alpha()) << 24)
                         | (static_cast<uint32_t>(color.red()) << 16)
                         | (static_cast<uint32_t>(color.green()) << 8)
                         | static_cast<uint32_t>(color.blue());

    auto it = m_cache.find(key);
    if (it != m_cache.end()) {
        const uint32_t v = it->second;
        return Color(static_cast<int>((v >> 16) & 0xFF), static_cast<int>((v >> 8) & 0xFF),
                     static_cast<int>(v & 0xFF), static_cast<int>(v >> 24));
    }

    const Color result = compute(color);
    m_cache.emplace(key, (static_cast<uint32_t>(result.alpha()) << 24)
                    | (static_cast<uint32_t>(result.red()) << 16)
                    | (static_cast<uint32_t>(result.green()) << 8)
                    | static_cast<uint32_t>(result.blue()));
    return result;
}

void LightnessInversion::buildLookupTable() const
{
    m_lut.assign(static_cast<size_t>(LUT_SIZE) * LUT_SIZE * LUT_SIZE * 3, 0);

    size_t pos = 0;
    for (int r = 0; r < LUT_SIZE; ++r) {
        for (int g = 0; g < LUT_SIZE; ++g) {
            for (int b = 0; b < LUT_SIZE; ++b) {
                const int rr = (r * 255 + LUT_SIZE / 2) / (LUT_SIZE - 1);
                const int gg = (g * 255 + LUT_SIZE / 2) / (LUT_SIZE - 1);
                const int bb = (b * 255 + LUT_SIZE / 2) / (LUT_SIZE - 1);
                const Color mapped = compute(Color(rr, gg, bb, 255)); // not cached: 33^3 entries
                m_lut[pos++] = static_cast<uint8_t>(mapped.red());
                m_lut[pos++] = static_cast<uint8_t>(mapped.green());
                m_lut[pos++] = static_cast<uint8_t>(mapped.blue());
            }
        }
    }
}

QImage LightnessInversion::mapImage(const QImage& image) const
{
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        return image;
    }

    if (m_lut.empty()) {
        buildLookupTable();
    }

    QImage src = image.convertToFormat(QImage::Format_ARGB32);
    QImage dst(src.size(), QImage::Format_ARGB32);

    const double scale = static_cast<double>(LUT_SIZE - 1) / 255.0;
    const uint8_t* lut = m_lut.data();

    auto node = [lut](int r, int g, int b, int c) {
        return static_cast<double>(lut[((static_cast<size_t>(r) * LUT_SIZE + g) * LUT_SIZE + b) * 3 + c]);
    };

    for (int y = 0; y < src.height(); ++y) {
        const QRgb* in = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        QRgb* out = reinterpret_cast<QRgb*>(dst.scanLine(y));

        for (int x = 0; x < src.width(); ++x) {
            const QRgb px = in[x];
            const double fr = qRed(px) * scale;
            const double fg = qGreen(px) * scale;
            const double fb = qBlue(px) * scale;

            const int r0 = std::min(static_cast<int>(fr), LUT_SIZE - 2);
            const int g0 = std::min(static_cast<int>(fg), LUT_SIZE - 2);
            const int b0 = std::min(static_cast<int>(fb), LUT_SIZE - 2);
            const double tr = fr - r0;
            const double tg = fg - g0;
            const double tb = fb - b0;

            int result[3];
            for (int c = 0; c < 3; ++c) {
                const double c00 = node(r0, g0, b0, c) * (1 - tb) + node(r0, g0, b0 + 1, c) * tb;
                const double c01 = node(r0, g0 + 1, b0, c) * (1 - tb) + node(r0, g0 + 1, b0 + 1, c) * tb;
                const double c10 = node(r0 + 1, g0, b0, c) * (1 - tb) + node(r0 + 1, g0, b0 + 1, c) * tb;
                const double c11 = node(r0 + 1, g0 + 1, b0, c) * (1 - tb) + node(r0 + 1, g0 + 1, b0 + 1, c) * tb;
                const double c0 = c00 * (1 - tg) + c01 * tg;
                const double c1 = c10 * (1 - tg) + c11 * tg;
                result[c] = std::clamp(static_cast<int>(std::lround(c0 * (1 - tr) + c1 * tr)), 0, 255);
            }

            out[x] = qRgba(result[0], result[1], result[2], qAlpha(px));
        }
    }

    return dst.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}
