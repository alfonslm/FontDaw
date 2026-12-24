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

// DRAFT - NOT BUILT YET (0.1.3 steps 1 and 6; docs/fontdaw/design/fsharp-rewrite/10-architecture.md,
// 02-boundary.md, 04-threading.md). The C++ owner of the F# layout library. Every call into the
// library goes through this class; nothing else includes fdlayout.h.
//
// THREADS (10, departure D2): the functions below are called on the GUI thread and NONE of them
// enters the library. init() loads the file (dlopen / LoadLibrary) and resolves the names; the
// first call into it (fdl_abi_version, fdl_init, the fonts) is made by LayoutService's thread, as
// is every later fdl_* call, through this class's function table. The GUI thread posts deltas and
// requests and takes ResultChunks.

#pragma once

#include <cstdint>
#include <memory>

namespace mu::engraving {
class EngravingItem;
class Score;
}

namespace mu::fslayout {
class LayoutModelExporter;
class LayoutService;

class FsLayoutEngine
{
public:
    // Step 1: LOADS THE LIBRARY AT RUN TIME (dlopen / LoadLibrary, never linked at build time) by
    // ONE ABSOLUTE PATH built from the executable's own location (macOS: Contents/Frameworks;
    // Linux: the AppImage's lib folder beside the binary; Windows: the folder of FontDaw.exe),
    // never through a search path, so a missing, damaged or refused library can never stop the app
    // from starting: it falls back to classic layout (07, "When the library does not load").
    // Refuses to load on a macOS older than .NET 10 supports (14). Resolves every fdl_* symbol into
    // a function table, checks fdl_abi_version() against FDL_ABI_VERSION, calls fdl_init, sends
    // the engraving fonts' metrics, and logs "F# layout library: loaded, version, start-up ms" or
    // the reason it did not load. On any failure the engine stays unavailable.
    bool init();
    void deinit();

    // false when the library did not load, the build has no library (FONTDAW_FSLAYOUT off), the
    // "Classic layout" preference or --classic-layout / FONTDAW_CLASSIC_LAYOUT=1 is on, or the
    // session started after an unclean exit.
    bool isAvailable() const;

    // Step 6 (Fable check M2): THE TRIGGER IS MasterScore::update(), not the commit. Called there
    // (the marker in cmd.cpp) for every score being laid out, inside an open transaction too: a
    // note drag calls score()->update() on every mouse move. Normalise has already run (03).
    // Builds the model delta of what changed since the last update (LayoutModelExporter::delta),
    // posts it (deltas queue in order, never replaced) with a request naming the edited blocks, the
    // range on screen and the bars the playback cursor is about to reach; waits for the edited
    // blocks' chunk (LayoutService::waitForEdit: a local edit without the frame deadline, up to a
    // hard cap that falls back to classic layout for this update; anything else up to the
    // deadline); applies what came (LayoutApply); and posts "continue" once the on-screen chunks
    // are applied
    // (10-architecture.md, "One edit, step by step"). Returns false when this score must be laid
    // out by classic layout instead (page view before step 8, staff sharing on, fallen back).
    bool update(engraving::Score* score);

    // After TransactionManager unwinds a rolled-back transaction: the touched objects are sent
    // again as a new, forward generation (04-threading.md, "Generations").
    void onRollback(engraving::Score* score);

    // A classic layout ran on this score (export in page view, switchToPageMode, a fall-back): the
    // C++ ldata no longer is what F# last applied, so the next F# run applies every measure.
    void onClassicLayoutRan(engraving::Score* score);

    // Waits until the current generation of the given range is laid out and applied. GUI thread.
    // Takes finished chunks from the worker's queue itself while it waits, so it never waits on
    // a queued call it would have to run (Fable check S5).
    //  - ensureLaidOut(score, from, to): before editing code reads layout-derived state outside
    //    the visible and edited range (mmRest(), system(), up(), beam(); 02, "Editing reads
    //    layout");
    //  - flush(score): the whole score, for export, print, MusicXML, the plug-in API and the
    //    converter;
    //  - save waits for what the thumbnail paints (the first page or the first screen of line
    //    view) and the ranges of the writers' listed exceptions, not the whole score.
    //  ensureLaidOut is reached from engraving through a named interface,
    //  mu::engraving::ILayoutReadiness (rendering/ilayoutreadiness.h; the interface and its classic
    //  body in step 4, setEngine in step 6): ONE implementation,
    //  registered by engraving; under classic layout it lays out a stale part the range touches; this
    //  engine is handed to it as a delegate once the library has loaded (04, "Waiting"), and
    //  is called at COMMAND ENTRY, before the command's first mutation, never in the middle of one
    //  (Fable delta check S-d).
    void ensureLaidOut(engraving::Score* score, int startTick, int endTick);
    void flush(engraving::Score* score);
    void flushAll();

    // Falls back to classic layout for this score for the rest of the session (an error from the
    // library, a failed self-check). Logged; nothing modal.
    void fallBackToClassic(engraving::Score* score, const char* reason);

private:
    // Debug builds: asserts the caller is the layout thread. Neither the GUI thread nor the audio
    // thread may reach the library (10-architecture.md, "Threading").
    void assertLayoutThread() const;

    std::unique_ptr<LayoutService> m_service;
};
}
