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

#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <vector>

#include <QImage>
#include <QRgb>

#include "notation/internal/fontdawlightnessinversion.h"

using namespace muse;
using namespace mu::notation::fontdaw;

namespace {
struct Expected {
    Color input;
    Color output;
};

const std::vector<Expected>& tableColors()
{
    static const std::vector<Expected> colors = {
        { Color(0x00, 0x00, 0x00), Color(0xcc, 0xcc, 0xcc) },
        { Color(0x80, 0x80, 0x80), Color(0x62, 0x61, 0x61) },
        { Color(0xd0, 0x18, 0x18), Color(0xdd, 0x2b, 0x25) },
        { Color(0x8b, 0x00, 0x00), Color(0xf1, 0x6f, 0x5e) },
        { Color(0x00, 0x00, 0x8b), Color(0x8f, 0xb3, 0xff) },
        { Color(0x00, 0x00, 0xff), Color(0x54, 0x89, 0xff) },
        { Color(0x00, 0x65, 0xbf), Color(0x21, 0x78, 0xd3) },
        { Color(0x00, 0x7f, 0x00), Color(0x0a, 0x83, 0x08) },
        { Color(0xc5, 0x3f, 0x00), Color(0xc8, 0x41, 0x05) },
        { Color(0xc3, 0x19, 0x89), Color(0xd0, 0x2b, 0x94) },
    };
    return colors;
}

void expectNear(const Color& actual, const Color& expected, int tolerance)
{
    EXPECT_LE(std::abs(actual.red() - expected.red()), tolerance);
    EXPECT_LE(std::abs(actual.green() - expected.green()), tolerance);
    EXPECT_LE(std::abs(actual.blue() - expected.blue()), tolerance);
}
}

TEST(FontDaw_LightnessInversionTests, TableColours)
{
    LightnessInversion inversion;

    for (const Expected& e : tableColors()) {
        expectNear(inversion.map(e.input), e.output, 3);
    }
}

TEST(FontDaw_LightnessInversionTests, WhiteMapsToPageColour)
{
    LightnessInversion inversion;

    expectNear(inversion.map(Color(255, 255, 255)), Color(0x14, 0x14, 0x16), 3);
}

TEST(FontDaw_LightnessInversionTests, GreysStayGrey)
{
    LightnessInversion inversion;

    const Color grey = inversion.map(Color(0x50, 0x50, 0x50));
    EXPECT_LE(std::abs(grey.red() - grey.green()), 2);
    EXPECT_LE(std::abs(grey.green() - grey.blue()), 2);
}

TEST(FontDaw_LightnessInversionTests, AlphaIsKept)
{
    LightnessInversion inversion;

    const Color mapped = inversion.map(Color(0xd0, 0x18, 0x18, 100));
    EXPECT_EQ(mapped.alpha(), 100);
    expectNear(mapped, Color(0xdd, 0x2b, 0x25), 3);
}

TEST(FontDaw_LightnessInversionTests, TransparentIsUnchanged)
{
    LightnessInversion inversion;

    const Color mapped = inversion.map(Color(10, 20, 30, 0));
    EXPECT_EQ(mapped.red(), 10);
    EXPECT_EQ(mapped.green(), 20);
    EXPECT_EQ(mapped.blue(), 30);
    EXPECT_EQ(mapped.alpha(), 0);
}

TEST(FontDaw_LightnessInversionTests, SameColourTwiceGivesSameResult)
{
    LightnessInversion inversion;

    const Color first = inversion.map(Color(0x00, 0x65, 0xbf));
    const Color second = inversion.map(Color(0x00, 0x65, 0xbf));
    EXPECT_EQ(first, second);
}

TEST(FontDaw_LightnessInversionTests, ChangingAnchorsChangesResult)
{
    LightnessInversion inversion;

    const Color before = inversion.map(Color(0x00, 0x00, 0x00));
    EXPECT_EQ(before.red(), 0xcc);

    // A lighter page and a dimmer default colour: black must land elsewhere, not on the cached value
    inversion.setAnchors(Color(0x90, 0x90, 0x90), Color(0x30, 0x30, 0x30));
    const Color after = inversion.map(Color(0x00, 0x00, 0x00));
    EXPECT_LT(after.red(), before.red() - 20);
    EXPECT_NEAR(after.red(), 0x90, 6);

    // And back again
    inversion.setAnchors(Color(0xCB, 0xCB, 0xCD), Color(0x14, 0x14, 0x16));
    expectNear(inversion.map(Color(0x00, 0x00, 0x00)), before, 1);
}

TEST(FontDaw_LightnessInversionTests, MapImageMatchesMap)
{
    LightnessInversion inversion;

    const std::vector<Expected>& table = tableColors();

    QImage image(5, 1, QImage::Format_ARGB32);
    image.setPixel(0, 0, qRgba(table[2].input.red(), table[2].input.green(), table[2].input.blue(), 255));
    image.setPixel(1, 0, qRgba(table[4].input.red(), table[4].input.green(), table[4].input.blue(), 255));
    image.setPixel(2, 0, qRgba(table[6].input.red(), table[6].input.green(), table[6].input.blue(), 255));
    image.setPixel(3, 0, qRgba(table[9].input.red(), table[9].input.green(), table[9].input.blue(), 255));
    image.setPixel(4, 0, qRgba(table[3].input.red(), table[3].input.green(), table[3].input.blue(), 128));

    const QImage result = inversion.mapImage(image);
    ASSERT_EQ(result.format(), QImage::Format_ARGB32_Premultiplied);
    ASSERT_EQ(result.width(), 5);
    ASSERT_EQ(result.height(), 1);

    const QImage plain = result.convertToFormat(QImage::Format_ARGB32);

    const int indexes[] = { 2, 4, 6, 9, 3 };
    const int alphas[] = { 255, 255, 255, 255, 128 };
    for (int i = 0; i < 5; ++i) {
        const QRgb px = plain.pixel(i, 0);
        EXPECT_EQ(qAlpha(px), alphas[i]);

        const Color expected = inversion.map(table[indexes[i]].input);
        expectNear(Color(qRed(px), qGreen(px), qBlue(px)), expected, 6);
    }
}

TEST(FontDaw_LightnessInversionTests, MapImageOfNullImageIsUnchanged)
{
    LightnessInversion inversion;

    const QImage null;
    EXPECT_TRUE(inversion.mapImage(null).isNull());
}

namespace {
double luminanceOf(const Color& c)
{
    auto lin = [](int v) {
        const double s = v / 255.0;
        return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * lin(c.red()) + 0.7152 * lin(c.green()) + 0.0722 * lin(c.blue());
}
}

// A user may set a light "inverted" page colour with dark inverted notation: the mapping then
// searches downwards, so black lands on the inverted notation colour and every colour stays
// darker than the page
TEST(FontDaw_LightnessInversionTests, LightInvertedPageSearchesDownwards)
{
    LightnessInversion inversion;
    inversion.setAnchors(Color(0x33, 0x33, 0x33), Color(0xf0, 0xf0, 0xf0));

    expectNear(inversion.map(Color(0x00, 0x00, 0x00)), Color(0x33, 0x33, 0x33), 3);
    expectNear(inversion.map(Color(0xff, 0xff, 0xff)), Color(0xf0, 0xf0, 0xf0), 3);

    const double page = luminanceOf(Color(0xf0, 0xf0, 0xf0));
    for (const Expected& e : tableColors()) {
        EXPECT_LT(luminanceOf(inversion.map(e.input)), page);
    }

    // a red stays red: red is still its strongest channel
    const Color red = inversion.map(Color(0xd0, 0x18, 0x18));
    EXPECT_GT(red.red(), red.green());
    EXPECT_GT(red.red(), red.blue());
}
