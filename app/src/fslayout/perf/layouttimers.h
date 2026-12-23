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

// Scoped timers for the benchmark (0.1.3 step 0; docs/fontdaw/design/fsharp-rewrite/01-benchmark.md).
// Each timer logs one line, "fontdaw.perf <name> <ms> <detail>", when it is destroyed. Off unless
// the environment variable FONTDAW_PERF is 1; when off a timer costs one cached flag check (no
// clock reads, no strings). C++ only: step 0 does not depend on .NET.

#pragma once

#include <string>

namespace mu::fslayout::perf {
// True when FONTDAW_PERF=1 (read once, then cached).
bool isEnabled();

// For tests: overrides the cached value.
void setEnabledForTesting(bool enabled);

// Records the calling thread as the GUI thread (the thread whose innermost open timer the
// watchdog reports).
void setGuiThread();

// RAII: measures from construction to destruction. Nested timers are tracked per thread; on the GUI
// thread the innermost open name is also readable from any thread (the watchdog).
class ScopedTimer
{
public:
    // `name` must be a string literal (or otherwise outlive the timer).
    explicit ScopedTimer(const char* name);
    ~ScopedTimer();

    ScopedTimer(const ScopedTimer&) = delete;
    ScopedTimer& operator=(const ScopedTimer&) = delete;

    void setDetail(std::string detail);

    // The innermost open timer on the GUI thread, or nullptr.
    static const char* currentGuiTimerName();

private:
    const char* m_name = nullptr;
    bool m_active = false;
    long long m_startNs = 0;
    std::string m_detail;
};
}

#define FD_PERF_TIMER(var, name) mu::fslayout::perf::ScopedTimer var(name)

// detailExpr (a std::string or something convertible) is evaluated only when the timers are on.
#define FD_PERF_TIMER_D(var, name, detailExpr) \
    mu::fslayout::perf::ScopedTimer var(name); \
    if (mu::fslayout::perf::isEnabled()) { \
        var.setDetail(detailExpr); \
    }
