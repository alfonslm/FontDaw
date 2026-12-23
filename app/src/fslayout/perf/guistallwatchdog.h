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

// The GUI-stall watchdog (0.1.3 step 0; FD-168 item 4; docs/fontdaw/design/fsharp-rewrite/
// 01-benchmark.md). A QTimer on the GUI thread calls stamp() every 10 ms; a plain thread (never the
// audio thread) checks the stamp every 25 ms. When the gap exceeds the threshold it counts one
// stall and, if the timers are on (FONTDAW_PERF=1), logs it with the innermost open ScopedTimer;
// when stamp() next runs it logs the total gap. Counting works whether or not logging is on.

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>

#include <QPointer>
#include <QThread>
#include <QTimer>

namespace mu::fslayout::perf {
class GuiStallWatchdog
{
public:
    GuiStallWatchdog();
    ~GuiStallWatchdog();

    GuiStallWatchdog(const GuiStallWatchdog&) = delete;
    GuiStallWatchdog& operator=(const GuiStallWatchdog&) = delete;

    // Call on the GUI thread. With useQtTimer the watchdog stamps itself every 10 ms through a
    // QTimer on this thread; without it (unit tests) the caller calls stamp().
    void start(int thresholdMs = 50, bool useQtTimer = true);
    // Stops the checker thread and the stamping timer (if it still exists). The timer is stopped on
    // the calling thread, so call it on the GUI thread (aboutToQuit). If stop() was never called,
    // the destructor joins the checker thread and, only when it runs on the GUI thread, stops and
    // deletes the timer; on any other thread it leaves the timer to qApp (its parent). The timer
    // only uses the shared State, never the watchdog, so a timer that outlives it is harmless.
    void stop();

    // Marks the GUI thread as alive.
    void stamp();

    // Number of stalls counted since start().
    int64_t stallCount() const;

private:
    // FontDaw (0.1.3 step 0, Fable S9): everything the timer's callback and the checker thread
    // touch lives here, held by shared_ptr, so neither depends on the watchdog's lifetime.
    struct State {
        std::atomic<int64_t> lastStampNs { 0 };
        std::atomic<int64_t> stalls { 0 };
        std::atomic<bool> stallActive { false };
        std::atomic<bool> running { false };
        int64_t thresholdNs = 50'000'000;
    };

    static void stampState(State& state);
    static void checkState(State& state);

    std::shared_ptr<State> m_state;
    // parented to qApp, so Qt may delete it first. Only touched on m_guiThread.
    QPointer<QTimer> m_timer;
    QThread* m_guiThread = nullptr;
    std::thread m_checker;
};
}
