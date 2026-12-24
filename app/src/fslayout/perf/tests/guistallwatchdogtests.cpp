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

#include <chrono>
#include <memory>
#include <thread>

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

#include "fslayout/perf/guistallwatchdog.h"

using namespace mu::fslayout::perf;

TEST(FontDawPerf_GuiStallWatchdogTests, CountsOneStallPerBlockedPeriod)
{
    GuiStallWatchdog watchdog;
    watchdog.start(200, false);

    watchdog.stamp();
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    EXPECT_EQ(watchdog.stallCount(), 1);

    // the GUI thread is alive again: no further stalls
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (std::chrono::steady_clock::now() < end) {
        watchdog.stamp();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_EQ(watchdog.stallCount(), 1);

    watchdog.stop();
}

// Fable S9: a watchdog destroyed while its timer is still alive (a crash handler's exit() on another
// thread leaves the timer to qApp) must not be used by the timer's callback afterwards.
TEST(FontDawPerf_GuiStallWatchdogTests, TimerOutlivingTheWatchdogIsHarmless)
{
    int argc = 1;
    char arg0[] = "fontdaw_perf_test";
    char* argv[] = { arg0, nullptr };
    std::unique_ptr<QCoreApplication> ownApp;
    if (!QCoreApplication::instance()) {
        ownApp = std::make_unique<QCoreApplication>(argc, argv);
    }
    QCoreApplication* app = QCoreApplication::instance();

    auto* watchdog = new GuiStallWatchdog();
    watchdog->start(200, true);
    QTimer* timer = app->findChild<QTimer*>();
    ASSERT_NE(timer, nullptr);

    // destroyed from another thread, as exit() may do: the timer is left alone
    std::thread([watchdog]() { delete watchdog; }).join();

    // the timer is still alive and fires after the watchdog is gone: under ASan this fails
    // if its callback uses the destroyed watchdog
    ASSERT_TRUE(timer->isActive());
    QEventLoop loop;
    QTimer::singleShot(100, &loop, &QEventLoop::quit);
    loop.exec();

    delete timer;
}
