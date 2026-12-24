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

#include "layouttimers.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <utility>
#include <vector>

#include "log.h"

namespace mu::fslayout::perf {
namespace {
// -1: not read yet, 0: off, 1: on
std::atomic<int> s_enabled { -1 };

std::atomic<std::thread::id> s_guiThread { std::thread::id() };
std::atomic<const char*> s_guiTimerName { nullptr };

std::vector<const char*>& openTimers()
{
    thread_local std::vector<const char*> stack;
    return stack;
}

bool isGuiThread()
{
    return std::this_thread::get_id() == s_guiThread.load(std::memory_order_relaxed);
}

long long nowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
}

bool isEnabled()
{
    int v = s_enabled.load(std::memory_order_relaxed);
    if (v < 0) {
        const char* env = std::getenv("FONTDAW_PERF");
        v = (env && std::strcmp(env, "1") == 0) ? 1 : 0;
        s_enabled.store(v, std::memory_order_relaxed);
    }
    return v == 1;
}

void setEnabledForTesting(bool enabled)
{
    s_enabled.store(enabled ? 1 : 0, std::memory_order_relaxed);
}

void setGuiThread()
{
    s_guiThread.store(std::this_thread::get_id(), std::memory_order_relaxed);
}

ScopedTimer::ScopedTimer(const char* name)
    : m_name(name)
{
    if (!isEnabled()) {
        return;
    }

    m_active = true;
    auto& stack = openTimers();
    stack.push_back(name);
    if (isGuiThread()) {
        s_guiTimerName.store(name, std::memory_order_relaxed);
    }
    m_startNs = nowNs();
}

ScopedTimer::~ScopedTimer()
{
    if (!m_active) {
        return;
    }

    const long long endNs = nowNs();

    auto& stack = openTimers();
    if (!stack.empty()) {
        stack.pop_back();
    }
    if (isGuiThread()) {
        s_guiTimerName.store(stack.empty() ? nullptr : stack.back(), std::memory_order_relaxed);
    }

    char ms[32];
    std::snprintf(ms, sizeof(ms), "%.3f", static_cast<double>(endNs - m_startNs) / 1e6);
    LOGI() << "fontdaw.perf " << m_name << " " << ms << " " << m_detail;
}

void ScopedTimer::setDetail(std::string detail)
{
    m_detail = std::move(detail);
}

const char* ScopedTimer::currentGuiTimerName()
{
    return s_guiTimerName.load(std::memory_order_relaxed);
}
}
