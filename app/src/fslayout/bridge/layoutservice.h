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

// DRAFT - NOT BUILT YET (0.1.3 steps 1, 3 and 6; docs/fontdaw/design/fsharp-rewrite/10-architecture.md,
// "Threading"). Was layoutworker.h in the merged plan.
//
// The layout thread: one std::thread for the app, normal priority, created and named by C++.
// IT IS THE ONLY THREAD THAT CALLS INTO THE F# LIBRARY (10, departure D2). The GUI thread never
// enters the library: it posts jobs here and takes results from here, so the .NET runtime can
// never suspend it or make it wait, and all F# state has one thread.
//
// Two things reach this thread, kept apart (Fable check of the architecture, M5):
//  - MODEL DELTAS, a queue in generation order. A delta is NEVER replaced or dropped: the library
//    needs every generation in turn (fdl_model_apply: previous + 1).
//  - THE LAYOUT REQUEST of each model, a single slot: a newer request replaces a waiting one, since
//    only the newest ranges are worth laying out.
// A result chunk carries bytes this thread copied out of the library, in C++-owned immutable
// buffers. Nothing outside this thread reads library memory. Pending chunks have a byte budget
// (to start 64 MiB for all models): above it this thread stops producing until the GUI thread has
// taken some, so the C++-side copies stay bounded (Fable check S5; the managed heap has its own
// limit).
//
// On macOS the thread runs at user-interactive QoS while the GUI thread waits on it (below), so it
// is not put on an efficiency core or behind background work (priority inversion; Fable check S2).

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace mu::fslayout {
class FsLayoutEngine;

// What the GUI thread reports about a chunk it took earlier (10, "The baseline"). The layout
// thread passes these to fdl_result_applied / fdl_result_dropped in the order they arrive and
// always before the next run of that model starts, which is the only way the applied baseline moves.
struct ChunkReport {
    uint64_t model = 0;
    uint64_t result = 0; // fdl_result_id
    int32_t chunk = 0;
    bool applied = false; // false: dropped (its memo entries are kept all the same)
};

// The delta of one update(): bytes the GUI thread built (LayoutModelExporter). Queued in order.
struct ModelDelta {
    uint64_t model = 0;
    uint64_t generation = 0;    // previous + 1
    std::vector<uint8_t> bytes; // wire format
    // true when the delta changes only the content of measure blocks: no global record, no style
    // value, no change of the block order. A LOCAL EDIT (10, "The limited update window").
    bool local = false;
};

// What to lay out for a model, newest wins (10, "One edit, step by step").
struct LayoutRequest {
    enum class Kind {
        Edit,       // the edited blocks first, in a chunk of their own, then the rest on screen
        Continue,   // the rest of the dependency window, then stale parts; cancellable
        Range,      // ensureLaidOut(): a range
        Whole       // flush(): the whole score
    };

    Kind kind = Kind::Edit;
    uint64_t model = 0;
    uint64_t generation = 0;                // the newest generation queued for this model
    std::vector<uint32_t> editedBlocks;     // block refs; when a request replaces a waiting one, the
                                            // edited blocks of both are kept (a union)
    std::vector<uint32_t> onScreenBlocks;   // block refs in view, plus the bars the playback cursor is about to
                                            // reach when the view follows playback (R2)
    uint32_t rangeFirstBlock = 0;           // Range only
    uint32_t rangeLastBlock = 0;
    std::vector<ChunkReport> reports;       // applies and drops since the previous request of this model
    int priority = 0;                       // the active window's scores first (FD-227); stale parts last (FD-214)
};

// One finished chunk of whole measures, valid under the rules of 04, "Who owns the baseline".
struct ResultChunk {
    uint64_t model = 0;
    uint64_t generation = 0;
    uint64_t result = 0; // fdl_result_id, for the report
    int32_t chunk = 0;
    bool holdsEditedBlocks = false;                             // what a local edit waits for
    std::shared_ptr<const std::vector<uint8_t> > info;          // fdl_chunk_info, window and block refs
    std::shared_ptr<const std::vector<uint8_t> > applyPart;     // wire format of fdl_result_read_chunk
};

class LayoutService
{
public:
    // Step 1. Starts the thread; the thread itself loads nothing but makes EVERY call into the
    // library, start-up included (fdl_abi_version, fdl_init, fdl_font_add) and the log and
    // counters (fdl_take_log, fdl_get_stats), so the GUI thread never enters it (Fable check S4).
    // start() returns when the thread has reported whether the library is usable.
    bool start(FsLayoutEngine* engine);
    void stop(); // cancels the running run, lets queued deltas and reports through, joins

    // GUI thread. Appends the delta to the model's queue (never replaced, M5), replaces the
    // model's waiting request, and sets the cancel flag of a running Continue run, so the thread
    // turns to the newest edit at its next cancel point: BETWEEN STAVES of a measure (one bar of
    // the production score's 40 staves is several ms, so a cancel point per measure would miss
    // the preempt target by construction; Fable check S3).
    // Counter: fslayout.preempt (ms from post to the request's start; target under 2 ms).
    void post(ModelDelta delta, LayoutRequest request);
    void post(LayoutRequest request); // Continue, Range, Whole: no delta

    // GUI thread. Takes finished chunks, in view first, up to `max`; woken by a queued call when
    // chunks are ready (never by a callback from the library).
    std::vector<ResultChunk> take(size_t max);

    // GUI thread, inside MasterScore::update() (Fable check M4).
    //  - A LOCAL EDIT (ModelDelta::local): waits until the chunk that holds the edited blocks is
    //    ready, WITHOUT giving up at the frame deadline, because code right after update() reads
    //    their ldata (selecting the new note, starting to edit a new text, the drag's anchor
    //    lines), and because a drag whose chunk is applied before the next move can never be
    //    overtaken by its own next delta. Only `hardCapNs` ends the wait (to start 250 ms): then
    //    `capped` is set, and FsLayoutEngine lays this update out with classic layout instead
    //    (onClassicLayoutRan), logs it and counts it. A cap reached is a defect to look at, not a
    //    normal path.
    //  - ANYTHING ELSE (a style value, a rename, an inserted bar): waits for the edited blocks up
    //    to `deadlineNs` (to start 8 ms) and returns what is ready; the rest is applied as it
    //    arrives (FD-249 says what the screen shows meanwhile).
    // Counter: fslayout.wait (ms; local and other apart; deadlines missed; caps reached).
    std::vector<ResultChunk> waitForEdit(uint64_t model, uint64_t generation, bool local, int64_t deadlineNs,
                                         int64_t hardCapNs, bool* capped);

    // GUI thread: ensureLaidOut() and flush(). Blocks until the generation is done for the range
    // (or the whole score), handing back chunks as they finish so the caller applies them while it
    // waits; it never waits for an event the caller itself would have to process (Fable check S5).
    std::vector<ResultChunk> waitForRange(uint64_t model, uint64_t generation, uint32_t firstBlock, uint32_t lastBlock);

    // Any thread, debug builds: true on the layout thread. FsLayoutEngine asserts it on every call.
    bool isLayoutThread() const;

private:
    // The thread: reports first, then EVERY queued delta of the model in order, then the newest
    // request's run; copies chunks out and posts them. On an error from the library for a model:
    // its queued deltas and its request are discarded, chunks of it still in m_done are marked so
    // the GUI thread drops them unread, and the score falls back to classic layout (10, "When
    // things go wrong").
    void run();

    std::thread m_thread;
    std::mutex m_mutex;                     // held only to post or take; never while laying out
    std::condition_variable m_jobReady;
    std::condition_variable m_chunkReady;
    std::deque<ModelDelta> m_deltas;        // in order; never replaced
    std::deque<LayoutRequest> m_requests;   // at most one waiting per model and kind
    std::deque<ResultChunk> m_done;
    std::atomic<int32_t> m_cancel { 0 };    // written here, read by F# at its cancel points (fdl_layout_run)
    FsLayoutEngine* m_engine = nullptr;
};
}
