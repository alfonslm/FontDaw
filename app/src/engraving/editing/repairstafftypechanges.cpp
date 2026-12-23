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

// FontDaw (FD-240, score repair b1): the undoable repairs of staff type changes. The contract, step by
// step, is in repairstafftypechanges.h; the step numbers below refer to it.

#include "repairstafftypechanges.h"

#include <algorithm>

#include "../dom/measure.h"
#include "../dom/score.h"
#include "../dom/staff.h"
#include "../dom/stafftype.h"
#include "../dom/stafftypechange.h"

using namespace mu::engraving;

namespace {
bool holds(const Measure* m, const EngravingItem* e)
{
    return m && std::find(m->el().begin(), m->el().end(), e) != m->el().end();
}

size_t indexIn(const Measure* m, const EngravingItem* e)
{
    const auto it = std::find(m->el().begin(), m->el().end(), e);
    return static_cast<size_t>(it - m->el().begin());
}

//! MeasureBase::add appends; put `e` back at `index` (S2, N4: the order decides which change is first).
void addRawAt(Measure* m, EngravingItem* e, size_t index)
{
    m->MeasureBase::add(e);
    ElementList& el = m->el();
    const auto it = std::find(el.begin(), el.end(), e);
    if (it == el.end()) {
        return;
    }
    el.erase(it);
    el.insert(el.begin() + static_cast<std::ptrdiff_t>(std::min(index, el.size())), e);
}

StaffTypeChange* ownChange(const Measure* m, staff_idx_t staffIdx, const EngravingItem* except = nullptr)
{
    if (!m) {
        return nullptr;
    }
    for (EngravingItem* e : m->el()) {
        if (e && e != except && e->isStaffTypeChange() && e->staffIdx() == staffIdx) {
            return toStaffTypeChange(e);
        }
    }
    return nullptr;
}

//! The change gets an owned copy of its type, as a change off a measure must (FD-296 dangling-staff-types, M2, N3).
void ownCopy(StaffTypeChange* stc)
{
    if (stc->staffType()) {
        stc->setStaffType(new StaffType(*stc->staffType()), true);
    }
}

//! Points the change at its staff's entry at `tick`, inserting it from the change's own copy if there is
//! none (FD-296's attachStaffTypeChanges). No rescale: Staff::setStaffType does not rescale.
void attach(StaffTypeChange* stc, const Fraction& tick)
{
    Staff* staff = stc->staff();
    if (!staff || !stc->staffType()) {
        return;
    }
    StaffType* entry = staff->setStaffType(tick, *stc->staffType());
    staff->staffTypeListChanged(tick);
    stc->setStaffType(entry, false);
}
}

//---------------------------------------------------------
//   MoveHeldStaffTypeChange
//---------------------------------------------------------

bool MoveHeldStaffTypeChange::canMove(const StaffTypeChange* held, const Measure* rest)
{
    if (!held || !rest || !rest->isMMRest() || !holds(rest, held) || !held->staff()) {
        return false;
    }
    const Measure* first = rest->mmRestFirst();
    if (!first || first->mmRest() != rest || first->tick() != rest->tick()) {
        return false;
    }
    // #490's guard
    const Measure* last = rest->mmRestLast();
    if (!last || last == rest || last->isMMRest() || last->endTick() != rest->endTick() || last->tick() < rest->tick()) {
        return false;
    }
    return !rest->tick().isZero();
}

MoveHeldStaffTypeChange::MoveHeldStaffTypeChange(StaffTypeChange* held, Measure* rest, Target target)
    : m_held(held), m_rest(rest), m_targetKind(target)
{
    m_firstBar = rest ? rest->mmRestFirst() : nullptr;
    m_home = rest;
}

void MoveHeldStaffTypeChange::redo()
{
    // 0. The precondition (N1)
    if (m_applied || !m_held || !m_firstBar || !holds(m_home, m_held)) {
        return;
    }
    if (m_home == m_rest && m_firstBar->mmRest() != m_rest) {
        return; // the rest it sits on is no longer the first bar's
    }
    if (!m_decided) {
        if (!canMove(m_held, m_rest)) {
            return;
        }
        m_target = m_targetKind == Target::RestLastBar ? m_rest->mmRestLast() : m_firstBar;
        m_dropped = ownChange(m_target, m_held->staffIdx()) != nullptr;
        m_decided = true;
    }

    Staff* staff = m_held->staff();
    const staff_idx_t staffIdx = m_held->staffIdx();
    const Fraction restTick = m_firstBar->tick();
    const Fraction targetTick = m_target->tick();

    // 1. Off its holder, raw
    m_homeIndex = indexIn(m_home, m_held);
    m_home->MeasureBase::remove(m_held);

    if (m_dropped) {
        // 2a. Leaves the score with a copy of its type; the command owns it (cleanup)
        ownCopy(m_held);
    } else {
        // 2b. Onto the target with Measure::add, which points it at the target's entry
        m_targetEntryCreated = !(targetTick.isZero() || staff->isStaffTypeStartFrom(targetTick));
        m_overwrittenTargetEntry.reset();
        if (!m_targetEntryCreated && !targetTick.isZero() && m_target != m_firstBar) {
            m_overwrittenTargetEntry = std::make_unique<StaffType>(*staff->staffType(targetTick));
        }
        m_held->setOwnershipParent(m_target);
        m_target->add(m_held);
    }

    // 3. Erase the rest's entry raw, unless another change of the staff still uses it (M5)
    m_erasedRestEntry.reset();
    const bool otherOnFirst = ownChange(m_firstBar, staffIdx, m_held) != nullptr;
    const bool otherOnRest = m_firstBar->mmRest() && ownChange(m_firstBar->mmRest(), staffIdx, m_held) != nullptr;
    if (m_target != m_firstBar && !otherOnFirst && !otherOnRest && staff->isStaffTypeStartFrom(restTick)) {
        m_erasedRestEntry = std::make_unique<StaffType>(*staff->staffType(restTick));
        staff->eraseStaffTypeEntryRaw(restTick);
    }

    // 4.
    m_firstBar->triggerLayout();
    m_target->triggerLayout();
    m_applied = true;
}

void MoveHeldStaffTypeChange::undo()
{
    if (!m_applied || !m_held || !m_firstBar || !m_target) {
        return;
    }
    Staff* staff = m_held->staff();
    const Fraction restTick = m_firstBar->tick();
    const Fraction targetTick = m_target->tick();

    // N3. An owned copy first, so nothing below reads an entry that is being erased
    if (!m_dropped) {
        ownCopy(m_held);
    }

    // 3'. Re-insert the rest's entry
    if (m_erasedRestEntry) {
        staff->setStaffType(restTick, *m_erasedRestEntry);
        staff->staffTypeListChanged(restTick);
        m_erasedRestEntry.reset();
    }

    // 2b'. Off the target raw, and its entry as it was (N2: never rescale)
    if (!m_dropped) {
        m_target->MeasureBase::remove(m_held);
        if (m_overwrittenTargetEntry) {
            staff->setStaffType(targetTick, *m_overwrittenTargetEntry);
            staff->staffTypeListChanged(targetTick);
            m_overwrittenTargetEntry.reset();
        } else if (m_targetEntryCreated) {
            staff->eraseStaffTypeEntryRaw(targetTick);
        }
    }
    // 2a'. Ownership of a dropped change returns to the score below (cleanup checks m_applied)

    // 1'. Never skipped (N1): back on the rest when the first bar still points at it, otherwise onto the
    //     first bar; then re-pointed at the rest's entry
    m_home = m_firstBar->mmRest() == m_rest ? m_rest : m_firstBar;
    m_held->setOwnershipParent(m_home);
    addRawAt(m_home, m_held, m_homeIndex);
    attach(m_held, restTick);

    // 4'.
    m_firstBar->triggerLayout();
    m_target->triggerLayout();
    m_applied = false;
}

void MoveHeldStaffTypeChange::cleanup(bool wasDone)
{
    if (wasDone && m_applied && m_dropped) {
        delete m_held;
        m_held = nullptr;
    }
}

//---------------------------------------------------------
//   RemoveDuplicateStaffTypeChange
//---------------------------------------------------------

RemoveDuplicateStaffTypeChange::RemoveDuplicateStaffTypeChange(StaffTypeChange* extra, Measure* bar)
    : m_extra(extra), m_bar(bar)
{
}

bool RemoveDuplicateStaffTypeChange::isValid() const
{
    return m_extra && m_bar && holds(m_bar, m_extra) && ownChange(m_bar, m_extra->staffIdx(), m_extra) != nullptr;
}

void RemoveDuplicateStaffTypeChange::redo()
{
    if (m_applied || !isValid()) {
        return;
    }
    m_index = indexIn(m_bar, m_extra);
    m_bar->MeasureBase::remove(m_extra);
    ownCopy(m_extra); // M2: off the measure, it must not point at the shared entry
    if (Staff* staff = m_extra->staff()) {
        staff->staffTypeListChanged(m_bar->tick());
    }
    m_bar->triggerLayout();
    m_applied = true;
}

void RemoveDuplicateStaffTypeChange::undo()
{
    if (!m_applied || !m_extra || !m_bar) {
        return;
    }
    m_extra->setOwnershipParent(m_bar);
    addRawAt(m_bar, m_extra, m_index);
    attach(m_extra, m_bar->tick());
    m_bar->triggerLayout();
    m_applied = false;
}

void RemoveDuplicateStaffTypeChange::cleanup(bool wasDone)
{
    if (wasDone && m_applied) {
        delete m_extra;
        m_extra = nullptr;
    }
}
