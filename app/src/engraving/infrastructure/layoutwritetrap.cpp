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
#include "layoutwritetrap.h"

#ifdef FONTDAW_LAYOUT_TRAP // FontDaw (0.1.3 step 0): empty translation unit otherwise

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <tuple>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define FD_GETPID _getpid
#else
#include <unistd.h>
#define FD_GETPID getpid
#endif

#include "global/log.h"

#include "../dom/engravingitem.h"
#include "../editing/editproperty.h"
#include "../editing/transaction/undoablecommand.h"
#include "../dom/property.h"
#include "../dom/masterscore.h"
#include "../editing/addremoveelement.h"

#if defined(__linux__)
#include <execinfo.h>
extern "C" void __sanitizer_symbolize_pc(void* pc, const char* fmt, char* out_buf, size_t out_buf_size) __attribute__((weak));
#endif

using namespace mu::engraving;

namespace {
using TrapKey = std::tuple<std::string, std::string, int, std::string>; // kind, type, generated, detail

using StackKey = std::tuple<std::string, std::string, std::string>; // kind, type, caller site

struct StackEntry {
    long count = 0;
    std::string firstLabel;
    std::string stack;
};

struct TrapState {
    std::mutex mutex;
    std::map<TrapKey, long> counts;
    std::map<StackKey, StackEntry> stacks;

    ~TrapState()
    {
        const char* out = std::getenv("FONTDAW_LAYOUT_TRAP_OUT");
        if (out && *out && !counts.empty()) {
            LayoutWriteTrap::writeSummary(out);
        }
        if (out && *out && !stacks.empty()) {
            std::string sp(out);
            size_t dot = sp.rfind(".tsv");
            if (dot != std::string::npos && dot + 4 == sp.size()) {
                sp.erase(dot);
            }
            LayoutWriteTrap::writeStacks(sp + ".stacks.tsv");
        }
    }
};

TrapState& state()
{
    static TrapState s;
    return s;
}

thread_local int s_depth = 0;

bool wantsStack(const EngravingObject* o)
{
    if (!o) {
        return false;
    }
    switch (o->type()) {
    case ElementType::NOTE:
    case ElementType::CHORD:
    case ElementType::REST:
    case ElementType::BEAM:
    case ElementType::TIE:
    case ElementType::TUPLET:
        return true;
    default:
        return false;
    }
}

bool isPlumbing(const std::string& frame)
{
    static const char* const skip[] = {
        "LayoutWriteTrap", "Transaction::push", "Transaction::pushWithoutPerforming", "Score::undo",
        "UndoStack", "DomAccessor::", "Score::undoAddElement", "Score::undoRemoveElement",
        "Score::doUndoAddElement", "Score::doUndoRemoveElement", "EngravingItem::undo", "EngravingObject::undo",
        "__libc", "backtrace", "__sanitizer", "__interceptor", "layoutwritetrap.cpp"
    };
    for (const char* k : skip) {
        if (frame.find(k) != std::string::npos) {
            return true;
        }
    }
    return false;
}

//! Returns the symbolized frames (function and file:line where available), at most 24.
std::vector<std::string> captureFrames()
{
    std::vector<std::string> frames;
#if defined(__linux__)
    void* addrs[24];
    int n = backtrace(addrs, 24);
    if (n <= 0) {
        return frames;
    }
    char** syms = nullptr;
    if (!__sanitizer_symbolize_pc) {
        syms = backtrace_symbols(addrs, n);
    }
    for (int i = 0; i < n; ++i) {
        std::string f;
        if (__sanitizer_symbolize_pc) {
            char buf[1024] = { 0 };
            __sanitizer_symbolize_pc(addrs[i], "%f %L", buf, sizeof(buf));
            f = buf;
        } else if (syms) {
            f = syms[i];
        }
        std::replace(f.begin(), f.end(), '\t', ' ');
        std::replace(f.begin(), f.end(), '\n', ' ');
        frames.push_back(f);
    }
    free(syms);
#endif
    return frames;
}

void recordStack(const char* kind, const EngravingObject* obj)
{
    std::vector<std::string> frames = captureFrames();
    if (frames.empty()) {
        return;
    }

    std::string site = "-";
    for (const std::string& f : frames) {
        if (!isPlumbing(f)) {
            site = f;
            break;
        }
    }
    std::string stack;
    int kept = 0;
    for (const std::string& f : frames) {
        if (isPlumbing(f)) {
            continue;
        }
        if (kept == 12) {
            break;
        }
        stack += kept ? " <- " : "";
        stack += f;
        ++kept;
    }

    std::string label = "-";
    if (const MasterScore* ms = obj->masterScore()) {
        if (IFileInfoProviderPtr fi = ms->fileInfo()) {
            label = fi->fileName(false).toStdString();
        }
    }

    TrapState& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    StackEntry& e = s.stacks[StackKey(kind, obj->typeName(), site)];
    if (e.count++ == 0) {
        e.firstLabel = label;
        e.stack = stack;
    }
}

bool isDerivedType(const EngravingObject* o)
{
    if (!o) {
        return false;
    }
    if (o->isSpannerSegment()) {
        return true;
    }
    switch (o->type()) {
    case ElementType::SYSTEM:
    case ElementType::PAGE:
    case ElementType::STEM:
    case ElementType::STEM_SLASH:
    case ElementType::HOOK:
    case ElementType::LEDGER_LINE:
    case ElementType::BEAM:
        return true;
    default:
        return false;
    }
}
}

bool LayoutWriteTrap::isEnabled()
{
    static const bool enabled = []() {
        const char* v = std::getenv("FONTDAW_LAYOUT_TRAP");
        return v && std::strcmp(v, "1") == 0;
    }();
    return enabled;
}

LayoutWriteTrap::Scope::Scope()
{
    ++s_depth;
}

LayoutWriteTrap::Scope::~Scope()
{
    --s_depth;
}

bool LayoutWriteTrap::inLayout()
{
    return s_depth > 0;
}

void LayoutWriteTrap::report(const char* kind, const EngravingObject* obj, std::string_view detail)
{
    if (!isEnabled() || !inLayout()) {
        return;
    }

    std::string type = obj ? obj->typeName() : "-";
    int generated = (obj && obj->isEngravingItem() && static_cast<const EngravingItem*>(obj)->generated()) ? 1 : 0;
    std::string det(detail);

    LOGI() << "fontdaw.trap " << kind << " " << type << " generated=" << generated << " " << det;

    TrapState& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    ++s.counts[TrapKey(kind, type, generated, det)];
}

void LayoutWriteTrap::reportUndo(const UndoableCommand* cmd)
{
    if (!isEnabled() || !inLayout() || !cmd) {
        return;
    }

    std::string detail = cmd->name();
    const EngravingObject* obj = nullptr;
    if (auto cp = dynamic_cast<const ChangeProperty*>(cmd)) {
        detail += " ";
        detail += propertyName(cp->getId());
        obj = cp->getElement();
    } else {
        std::vector<EngravingObject*> items = cmd->objectItems();
        if (!items.empty()) {
            obj = items.front();
        }
    }
    report("undo", obj, detail);

    // call stack for add/remove of the element types the first run could not explain
    const EngravingObject* elem = nullptr;
    const char* kind = nullptr;
    if (auto add = dynamic_cast<const AddElement*>(cmd)) {
        elem = add->getElement();
        kind = "add";
    } else if (dynamic_cast<const RemoveElement*>(cmd)) {
        elem = obj;
        kind = "remove";
    }
    if (kind && wantsStack(elem)) {
        recordStack(kind, elem);
    }
}

void LayoutWriteTrap::reportStructural(const char* kind, const char* containerType, const EngravingObject* item)
{
    if (!isEnabled() || !inLayout()) {
        return;
    }

    std::string detail = containerType;
    if (isDerivedType(item)) {
        detail += " derived-type";
    }
    report(kind, item, detail);
}

void LayoutWriteTrap::writeSummary(const std::string& pathTemplate)
{
    std::string path = pathTemplate;
    size_t pos = path.find("%p");
    while (pos != std::string::npos) {
        std::string pid = std::to_string(static_cast<long>(FD_GETPID()));
        path.replace(pos, 2, pid);
        pos = path.find("%p", pos + pid.size());
    }

    std::vector<std::pair<TrapKey, long> > rows;
    {
        TrapState& s = state();
        std::lock_guard<std::mutex> lock(s.mutex);
        rows.assign(s.counts.begin(), s.counts.end());
    }
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        return a.second > b.second;
    });

    std::ofstream f(path);
    if (!f) {
        return;
    }
    for (const auto& r : rows) {
        f << r.second << '\t' << std::get<0>(r.first) << '\t' << std::get<1>(r.first) << '\t'
          << std::get<2>(r.first) << '\t' << std::get<3>(r.first) << '\n';
    }
}

void LayoutWriteTrap::writeStacks(const std::string& pathTemplate)
{
    std::string path = pathTemplate;
    size_t pos = path.find("%p");
    while (pos != std::string::npos) {
        std::string pid = std::to_string(static_cast<long>(FD_GETPID()));
        path.replace(pos, 2, pid);
        pos = path.find("%p", pos + pid.size());
    }

    std::vector<std::pair<StackKey, StackEntry> > rows;
    {
        TrapState& s = state();
        std::lock_guard<std::mutex> lock(s.mutex);
        rows.assign(s.stacks.begin(), s.stacks.end());
    }
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        return a.second.count > b.second.count;
    });

    std::ofstream f(path);
    if (!f) {
        return;
    }
    for (const auto& r : rows) {
        f << r.second.count << '\t' << std::get<0>(r.first) << '\t' << std::get<1>(r.first) << '\t'
          << std::get<2>(r.first) << '\t' << r.second.firstLabel << '\t' << r.second.stack << '\n';
    }
}

#endif // FONTDAW_LAYOUT_TRAP
