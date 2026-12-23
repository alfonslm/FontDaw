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
#pragma once

#include <string>
#include <string_view>

#ifdef FONTDAW_LAYOUT_TRAP // FontDaw (0.1.3 step 0): test builds only (CMake: UTEST configuration)
#define FD_LAYOUT_TRAP_SCOPE() mu::engraving::LayoutWriteTrap::Scope fdLayoutTrapScope
#define FD_LAYOUT_TRAP_UNDO(cmd) mu::engraving::LayoutWriteTrap::reportUndo(cmd)
#define FD_LAYOUT_TRAP_STRUCTURAL(kind, container, item) mu::engraving::LayoutWriteTrap::reportStructural(kind, container, item)
#else
#define FD_LAYOUT_TRAP_SCOPE() do {} while (false)
#define FD_LAYOUT_TRAP_UNDO(cmd) do {} while (false)
#define FD_LAYOUT_TRAP_STRUCTURAL(kind, container, item) do {} while (false)
#endif

#ifdef FONTDAW_LAYOUT_TRAP
namespace mu::engraving {
class EngravingObject;
class UndoableCommand;

//! FontDaw (0.1.3 step 0): debug-time trap that records every write layout makes
//! to the model through the main write paths. Compiled only with FONTDAW_LAYOUT_TRAP (unit-test build); enabled by env FONTDAW_LAYOUT_TRAP=1.
//! Debug tool: never call from the audio thread.
class LayoutWriteTrap
{
public:
    static bool isEnabled();
    static bool inLayout();

    //! RAII: marks the duration of a layout run
    class Scope
    {
    public:
        Scope();
        ~Scope();
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    };

    static void report(const char* kind, const EngravingObject* obj, std::string_view detail);

    //! kind "undo": detail is the command name (+ property name for property changes)
    static void reportUndo(const UndoableCommand* cmd);

    //! kind "add" / "remove": detail is the container type (+ " derived-type" for layout output)
    static void reportStructural(const char* kind, const char* containerType, const EngravingObject* item);

    //! Writes the counts as TSV (count, kind, type, generated, detail), most frequent first.
    //! "%p" in the path is replaced by the process id.
    static void writeSummary(const std::string& path);

    //! Writes the call-stack table (count, kind, type, site, first_label, stack) for
    //! add/remove of Note, Chord, Rest, Beam, Tie and Tuplet. Same "%p" handling.
    static void writeStacks(const std::string& path);
};
}
#endif // FONTDAW_LAYOUT_TRAP
