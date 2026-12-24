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

#include "guistallwatchdog.h"

#include <chrono>

#include <QCoreApplication>
#include <QThread>
#include <QTimer>

#include "layouttimers.h"

#include "log.h"

namespace mu::fslayout::perf {
namespace {
constexpr int STAMP_INTERVAL_MS = 10;
constexpr int CHECK_INTERVAL_MS = 25;

int64_t watchdogNowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
}

GuiStallWatchdog::GuiStallWatchdog()
    : m_state(std::make_shared<State>())
{
}

GuiStallWatchdog::~GuiStallWatchdog()
{
    // The timer and the checker only use m_state (shared), never this object. The timer is touched
    // only on the GUI thread (reading the QPointer from another thread would race with qApp's
    // teardown); on another thread (exit() from a crash handler) it is left to qApp, and its
    // callback stays harmless. The QPointer is null when qApp is already gone.
    if (m_guiThread && m_guiThread == QThread::currentThread() && m_timer) {
        m_timer->stop();
        delete m_timer.data();
    }
    m_state->running.store(false);
    if (m_checker.joinable()) {
        m_checker.join();
    }
}

void GuiStallWatchdog::start(int thresholdMs, bool useQtTimer)
{
    State& st = *m_state;
    if (st.running.load()) {
        return;
    }

    st.thresholdNs = static_cast<int64_t>(thresholdMs) * 1'000'000;
    st.stalls.store(0);
    st.stallActive.store(false);
    st.lastStampNs.store(watchdogNowNs());
    m_guiThread = QThread::currentThread();

    if (useQtTimer) {
        m_timer = new QTimer(QCoreApplication::instance());
        m_timer->setInterval(STAMP_INTERVAL_MS);
        m_timer->setTimerType(Qt::PreciseTimer);
        std::shared_ptr<State> state = m_state;
        QObject::connect(m_timer.data(), &QTimer::timeout, m_timer.data(), [state]() { stampState(*state); });
        m_timer->start();
    }

    st.running.store(true);
    std::shared_ptr<State> state = m_state;
    m_checker = std::thread([state]() {
        while (state->running.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(CHECK_INTERVAL_MS));
            checkState(*state);
        }
    });
}

void GuiStallWatchdog::stop()
{
    if (m_timer) {
        m_timer->stop();
        m_timer->deleteLater();
    }

    m_state->running.store(false);
    if (m_checker.joinable()) {
        m_checker.join();
    }
}

void GuiStallWatchdog::stamp()
{
    stampState(*m_state);
}

int64_t GuiStallWatchdog::stallCount() const
{
    return m_state->stalls.load();
}

void GuiStallWatchdog::stampState(State& state)
{
    const int64_t now = watchdogNowNs();
    const int64_t last = state.lastStampNs.exchange(now);

    if (state.stallActive.exchange(false) && isEnabled()) {
        LOGI() << "fontdaw.perf gui.stall " << (now - last) / 1'000'000 << " ms";
    }
}

void GuiStallWatchdog::checkState(State& state)
{
    if (state.stallActive.load()) {
        return;
    }

    const int64_t gap = watchdogNowNs() - state.lastStampNs.load();
    if (gap <= state.thresholdNs) {
        return;
    }

    if (!state.stallActive.exchange(true)) {
        ++state.stalls;
        if (isEnabled()) {
            const char* name = ScopedTimer::currentGuiTimerName();
            LOGI() << "fontdaw.perf gui.stall.begin during " << (name ? name : "unknown");
        }
    }
}
}
