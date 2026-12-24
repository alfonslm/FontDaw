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

/*
 * DRAFT - NOT BUILT YET (0.1.3, docs/fontdaw/design/fsharp-rewrite/).
 *
 * The C interface of FontDaw's F# layout library (libfontdawlayout, NativeAOT). Implemented by
 * FontDaw.Layout/Interop.fs with [<UnmanagedCallersOnly(EntryPoint = "...")>] exports.
 * The app does not link against the library: FsLayoutEngine loads it at run time and resolves
 * these names, so a library that fails to load leaves the app on classic layout (07).
 *
 * Rules (plan, 04-threading.md):
 * - Called ONLY FROM THE LAYOUT THREAD (bridge/layoutservice.h), through the C++ wrapper
 *   FsLayoutEngine, which asserts it in debug builds (10-architecture.md, departure D2). That
 *   includes start-up (fdl_abi_version, fdl_init, fdl_font_add) and the log and counters
 *   (fdl_take_log, fdl_get_stats). Never from the GUI thread, never from the audio thread.
 * - No function pointers go in: the library never calls back into C++.
 * - Blittable types only (fixed-size integers, doubles, pointers to plain buffers). No bool, no char.
 * - No exception crosses: every function returns an fdl_status; fdl_last_error gives the text.
 * - Bulk data crosses as one binary buffer per call (the wire format, include/fdlayout_wire.h, step 3),
 *   never as one call per item.
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Raised whenever a signature or the wire format changes; FsLayoutEngine refuses a library with
 * another value and falls back to classic layout. */
#define FDL_ABI_VERSION 1

typedef int32_t fdl_status;
enum {
    FDL_OK = 0,
    FDL_ERR_INVALID_ARGUMENT = 1,
    FDL_ERR_STALE_GENERATION = 2,   /* the model has moved on; the request is dropped */
    FDL_ERR_CANCELLED = 3,          /* reserved: a cancelled run returns FDL_OK with completed = 0 */
    FDL_ERR_OUT_OF_MEMORY = 4,      /* the heap hard limit was reached */
    FDL_ERR_INTERNAL = 5            /* a bug: logged, the score falls back to classic layout */
};

typedef uint64_t fdl_model_id;      /* one per score (main score and each part) */
typedef uint64_t fdl_result_id;     /* an immutable layout result held by the library until freed */

/* ---- Step 1: the toolchain proof ---------------------------------------------------------- */

int32_t fdl_abi_version(void);

typedef struct fdl_init_params {
    int32_t abi_version;            /* must equal FDL_ABI_VERSION */
    int32_t log_level;              /* 0 off … 4 debug; messages are read with fdl_take_log */
    int64_t heap_hard_limit_bytes;  /* 0: the library's default (1 GiB) */
} fdl_init_params;

fdl_status fdl_init(const fdl_init_params* params);

/* Copies the calling thread's last error text (UTF-8, NUL-terminated, truncated to size).
 * Returns the full length. */
int32_t fdl_last_error(uint8_t* buffer, int32_t size);

/* Moves queued log lines (UTF-8, one per line) into buffer; the bridge forwards them to the app's
 * log (a queued call to the GUI thread carries the text). Returns the number of bytes written. */
int32_t fdl_take_log(uint8_t* buffer, int32_t size);

typedef struct fdl_stats {
    int64_t gc_count_gen0;
    int64_t gc_count_gen1;
    int64_t gc_count_gen2;
    int64_t gc_pause_total_ns;
    int64_t gc_pause_max_ns;
    int64_t heap_bytes;
    int64_t models;
    int64_t results_held;
} fdl_stats;

fdl_status fdl_get_stats(fdl_stats* out);

/* ---- Step 1: fonts -------------------------------------------------------------------------- */

/* One engraving font's SMuFL metrics (glyph boxes, anchors, advances) as a wire buffer, sent once
 * per font at start and when a font is added. */
fdl_status fdl_font_add(const uint8_t* metrics, int64_t size, int32_t* out_font_index);

/* ---- Step 2: shadow mode -------------------------------------------------------------------- */

/* Runs one F# piece on inputs captured from the classic layout (bridge/layoutcapture.h) and
 * returns its output for comparison. piece: FDL_PIECE_*. Test builds and FONTDAW_LAYOUT_SHADOW only. */
enum {
    FDL_PIECE_HORIZONTAL_SPACING = 1
    /* step 5 adds one value per piece (06-steps.md, "The pieces of step 5") */
};

fdl_status fdl_shadow_run(int32_t piece, const uint8_t* captured_input, int64_t size, fdl_result_id* out);

/* ---- Step 3: the layout model --------------------------------------------------------------- */

fdl_status fdl_model_create(fdl_model_id* out);
fdl_status fdl_model_destroy(fdl_model_id model);

/* Applies one delta (changed measure blocks, the block order, global records; written by
 * LayoutModelExporter at MasterScore::update(), undo, redo and rollback) and makes model
 * generation `generation`, which must be the previous one plus one. A full build is a delta from
 * the empty model. The delta bytes are built on the GUI thread and travel in a LayoutJob; this
 * call is made on the layout thread. */
fdl_status fdl_model_apply(fdl_model_id model, uint64_t generation, const uint8_t* delta, int64_t size);

/* Hash of a range of measure blocks, for the incremental-vs-full check (05-correctness.md). */
fdl_status fdl_model_hash(fdl_model_id model, uint64_t generation, int32_t first_measure, int32_t count,
                          uint64_t* out);

/* ---- Step 6: layout ------------------------------------------------------------------------- */

typedef struct fdl_layout_request {
    int32_t view_mode;              /* 1 line view; 2 page view (step 8) */
    int32_t first_measure;          /* the range to lay out, in measure indices of `generation` (the
                                       request is made and used in the same generation) */
    int32_t measure_count;          /* -1: to the end */
    int32_t visible_first_measure;  /* laid out first */
    int32_t visible_measure_count;
    int32_t chunk_measures;         /* result granularity for apply; 0: one chunk */
    int64_t time_budget_ns;         /* 0: no budget. The edit deadline is kept by the WAITING side
                                       (LayoutService::waitForEdit), not inside the run (10, D2) */
    int32_t edited_first;           /* 1: the blocks passed to fdl_layout_set_edited come first, in
                                       a chunk of their own, then the visible range */
} fdl_layout_request;

/* The blocks of the edit (block refs), laid out before anything else in the next run of `model`:
 * what the GUI thread waits for up to its deadline. Layout thread. */
fdl_status fdl_layout_set_edited(fdl_model_id model, const uint32_t* block_refs, int32_t count);

/* Lays out `request` on model generation `generation`, on the calling thread, synchronously.
 * Incremental (04-threading.md, "Incremental layout"): the run reads the model's committed layout
 * state (memo caches and the APPLIED baseline, which only fdl_result_applied advances) and changes
 * nothing; the result holds only measures whose layout differs from the applied baseline, plus the
 * run's memo entries. Reads *cancel between the staves of a measure (written by C++, never by F#; Fable check S3). When cancelled
 * or out of budget it returns FDL_OK and a result with what it finished (whole measures and memo
 * entries), with fdl_result_info.completed = 0, so finished work is never thrown away (Fable
 * round 3, S2) and the result is freed like any other: every FDL_OK result must be released with
 * fdl_result_free, and no error status ever comes with a live result (Fable round 4, S-5). */
fdl_status fdl_layout_run(fdl_model_id model, uint64_t generation, const fdl_layout_request* request,
                          const volatile int32_t* cancel, fdl_result_id* out);

typedef struct fdl_chunk_info {
    uint64_t generation;
    uint64_t base_version;          /* applied-baseline version the chunk was diffed against */
    int32_t block_count;            /* the chunk's own measures, read with fdl_result_chunk_blocks */
    int32_t window_block_count;     /* the dependency window, read with fdl_result_chunk_window */
    uint64_t window_input_generation; /* valid while no input in the window changed after this */
    uint64_t cross_input_generation;  /* spanners and cross-barline beams the chunk read */
    uint64_t vertical_input_generation; /* 0 if the chunk has no vertical result */
} fdl_chunk_info;

fdl_status fdl_result_chunk_info(fdl_result_id result, int32_t chunk, fdl_chunk_info* out);

/* The chunk's dependency window as BLOCK REFS (HandleTable indices of the measures) in score order,
 * not as measure indices, which an insert would shift (Fable round 3, S1). LayoutApply checks that
 * the score still has exactly these blocks in this order. */
fdl_status fdl_result_chunk_window(fdl_result_id result, int32_t chunk, uint32_t* block_refs, int32_t count);

/* The chunk's own measures as block refs, in score order: always a contiguous part of its window
 * (Fable round 4, S-2). */
fdl_status fdl_result_chunk_blocks(fdl_result_id result, int32_t chunk, uint32_t* block_refs, int32_t count);

typedef struct fdl_result_info {
    uint64_t generation;
    int32_t completed;              /* 1: everything asked was laid out; 0: budget or cancel, partial */
    int32_t measure_count;          /* measures actually laid out (less than asked if partial) */
    int32_t chunk_count;
    int64_t bytes;                  /* size of the whole result in the wire format */
} fdl_result_info;

/* A classic layout ran on this score: the next result covers every measure. Layout thread. */
fdl_status fdl_layout_forget_applied(fdl_model_id model);

/* THE BASELINE ADVANCES ONLY HERE (Fable delta check M1a; 04-threading.md, "Who owns the
 * baseline"). After LayoutApply applied a chunk, C++ reports it: the model's applied baseline for
 * those measures becomes the chunk's result (a chunk that only shifted measures raises their base
 * version too) and the run's memo entries are kept. A chunk C++ did not apply (stale window, stale
 * base version, stale cross-measure or vertical version, the score closed) is reported as dropped:
 * the baseline does not change, but the memo entries ARE kept, so the next run does not redo the
 * work (Fable round 3, S2). Both are called on the layout thread, from the GUI thread's ChunkReports
 * in the order they were posted and before the next run of the model starts, so the committed
 * layout state of a model has exactly one writer and one thread (10, "The baseline"). Memo eviction
 * runs inside both (04, "Memo eviction"). */
fdl_status fdl_result_applied(fdl_result_id result, int32_t chunk);
fdl_status fdl_result_dropped(fdl_result_id result, int32_t chunk);

fdl_status fdl_result_info_get(fdl_result_id result, fdl_result_info* out);

/* Copies one chunk of the result (wire format: per item position, shape, flags; generated items;
 * skylines) into buffer. */
fdl_status fdl_result_read_chunk(fdl_result_id result, int32_t chunk, uint8_t* buffer, int64_t size,
                                 int64_t* out_written);

/* The chunk format has a version and room to grow: a later part (for example a display list per
 * block, if the owner decides for drawing in F#: FD-248) would be read by a call of its own beside
 * fdl_result_read_chunk and change nothing above. */

fdl_status fdl_result_free(fdl_result_id result);

#ifdef __cplusplus
}
#endif
