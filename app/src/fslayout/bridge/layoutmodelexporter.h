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

// DRAFT - NOT BUILT YET (0.1.3 step 3; docs/fontdaw/design/fsharp-rewrite/02-boundary.md,
// "The layout model", and 03-history.md). Turns the C++ model into deltas of the F# layout model.
// GUI thread only. Holds no history: it reads committed changes and can always rebuild from the
// C++ model.

#pragma once

#include <cstdint>
#include <vector>

namespace mu::engraving {
class EngravingItem;
class Score;
struct ScoreChanges;
}

namespace mu::fslayout {
// ItemRef <-> EngravingItem*. A slot is filled when an item enters the model and cleared on
// Score::elementDestroyed(); F# sees only the index, C++ never dereferences a cleared slot.
// SLOTS ARE NEVER REUSED while the model lives (Fable check S3): a stale ItemRef in an old result
// finds a cleared slot, never another item. A full rebuild makes a new model with a new table.
class HandleTable
{
public:
    uint32_t refFor(engraving::EngravingItem* item);
    engraving::EngravingItem* itemAt(uint32_t ref) const; // nullptr for a cleared slot
    void clear(engraving::EngravingItem* item);

private:
    std::vector<engraving::EngravingItem*> m_items;
};

class LayoutModelExporter
{
public:
    explicit LayoutModelExporter(engraving::Score* score);

    // The changed-object tracking (command objects, the CmdState range, markEdited) is its own
    // class, ChangeTracker (bridge/changetracker.h, step 3), built in every configuration, also
    // without the F# library, so it works under classic layout and FD-186's journal and other
    // consumers can use it whether or not the F# engine is on (03-history.md; Fable round 4, notes).
    // The exporter uses it.
    // The third change source: an element changed without a command and without a CmdState range.
    void markEdited(const engraving::EngravingItem* item);

    // After load (and after a fall-back is lifted): every measure block and global record.
    std::vector<uint8_t> fullBuild();

    // At every MasterScore::update() that changed something (inside an open transaction too), and
    // after undo, redo and rollback (Fable check M2). THE CHANGE SOURCE (Fable delta check M2a) is
    // the union of:
    //  - the objects of the commands pushed since the last delta, or ScoreChanges::changedObjects
    //    after undo and redo;
    //  - the CmdState's element (CmdState::element()) and its layout range (startTick..endTick,
    //    the staff range): Note::verticalDrag calls setPitch and triggerLayout, which sets the
    //    range; the blocks in that range are rebuilt and COMPARED BY HASH with the blocks of the
    //    last delta, and only blocks whose hash changed go into the delta;
    //  - THE EDITED ELEMENTS (a third source, Fable round 3, S3): EngravingItem::drag calls
    //    setOffset and sets NO CmdState range, so NotationInteraction reports each dragged element
    //    with markEdited() on every move; their blocks are rebuilt and compared by hash too.
    // Which source covers each commandless mutation is decided per mutation in the step-0 audit.
    // Each changed object is mapped to the measure block that holds it; only those blocks are
    // rebuilt. Inserted or removed measures change the
    // block order and the tick table, not the other blocks. Global records are rebuilt when their
    // style ids or properties changed. The tick range is used only when an object cannot be
    // mapped (a deleted object). Texts that changed are measured here, with the C++ text code, so
    // no font call happens on the layout thread.
    std::vector<uint8_t> delta(const engraving::ScoreChanges& changes);

    // 05-correctness.md, "Model and copy stay in step": the touched blocks built from scratch,
    // hashed the same way as fdl_model_hash.
    uint64_t hashFromScratch(int32_t firstMeasure, int32_t count);

    uint64_t generation() const;

    // The generation in which a block last changed, by block ref, for LayoutApply's window check.
    // Raised by the block's own change, by a change of its entry context (a clef, key, time
    // signature, staff type or transposition before it that reaches it) and, for every block, by a
    // change of a style id that any piece reads (Fable round 3, S1).
    uint64_t blockChangedGeneration(uint32_t blockRef) const;
    // The newest generation of a change to any spanner or cross-barline beam touching the block, and
    // of the vertical level's inputs (skyline maxima, the style ids it reads).
    uint64_t crossChangedGeneration(uint32_t blockRef) const;
    uint64_t verticalChangedGeneration() const;

    // Rollback (Fable round 3, notes): the exporter does NOT walk the unwound commands' objects (they
    // may be deleted). It rebuilds every block whose changed generation is newer than the generation
    // at the transaction's begin, plus the block order, from the C++ model as it is after the unwind.
    std::vector<uint8_t> deltaAfterRollback(uint64_t generationAtBegin);
    HandleTable& handles();

private:
    engraving::Score* m_score = nullptr;
    uint64_t m_generation = 0;
    HandleTable m_handles;
};
}
