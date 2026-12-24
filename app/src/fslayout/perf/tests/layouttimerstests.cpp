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

#include <cstring>
#include <string>

#include "fslayout/perf/layouttimers.h"

using namespace mu::fslayout::perf;

class FontDawPerf_LayoutTimersTests : public ::testing::Test
{
protected:
    void SetUp() override { setGuiThread(); }
    void TearDown() override { setEnabledForTesting(false); }
};

TEST_F(FontDawPerf_LayoutTimersTests, NestedTimersTrackInnermostName)
{
    setEnabledForTesting(true);
    EXPECT_EQ(ScopedTimer::currentGuiTimerName(), nullptr);
    {
        FD_PERF_TIMER(outer, "outer");
        ASSERT_NE(ScopedTimer::currentGuiTimerName(), nullptr);
        EXPECT_STREQ(ScopedTimer::currentGuiTimerName(), "outer");
        {
            FD_PERF_TIMER(inner, "inner");
            EXPECT_STREQ(ScopedTimer::currentGuiTimerName(), "inner");
        }
        EXPECT_STREQ(ScopedTimer::currentGuiTimerName(), "outer");
    }
    EXPECT_EQ(ScopedTimer::currentGuiTimerName(), nullptr);
}

TEST_F(FontDawPerf_LayoutTimersTests, DisabledDoesNotEvaluateDetail)
{
    setEnabledForTesting(false);
    int evaluated = 0;
    auto detail = [&evaluated]() {
        ++evaluated;
        return std::string("detail");
    };
    {
        FD_PERF_TIMER_D(timer, "disabled", detail());
        EXPECT_EQ(ScopedTimer::currentGuiTimerName(), nullptr);
    }
    EXPECT_EQ(evaluated, 0);

    setEnabledForTesting(true);
    {
        FD_PERF_TIMER_D(timer, "enabled", detail());
    }
    EXPECT_EQ(evaluated, 1);
}
