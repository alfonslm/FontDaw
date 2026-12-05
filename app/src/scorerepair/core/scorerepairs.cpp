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

#include "scorerepairs.h"

#include <algorithm>
#include <functional>
#include <set>

#include "engraving/dom/linkedobjects.h"
#include "engraving/dom/lyrics.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/spanner.h"
#include "engraving/dom/stafftypechange.h"
#include "engraving/editing/addremoveelement.h"
#include "engraving/editing/repairstafftypechanges.h"
#include "engraving/dom/staff.h"

#include "log.h"

#include "partalignment.h"
#include "scorechecker.h"

using namespace muse;
using namespace mu::engraving;
using namespace mu::scorerepair;

namespace {
Ret refuse(const std::string& why)
{
    LOGW() << "Score repair: not removing the bars: " << why;
    return make_ret(Ret::Code::NotSupported, why);
}

//! The spanner's linked twins in other scores (the full score and other parts).
std::vector<const Spanner*> twinsElsewhere(const Spanner* sp)
{
    std::vector<const Spanner*> result;
    const LinkedObjects* links = sp->links();
    if (!links) {
        return result;
    }
    for (const EngravingObject* o : *links) {
        if (o != sp && o->score() != sp->score() && o->isSpanner()) {
            result.push_back(static_cast<const Spanner*>(o));
        }
    }
    return result;
}

void takeMeasure(Measure* m, const std::function<void(EngravingObject*)>& take)
{
    if (!m) {
        return;
    }
    take(m);
    for (EngravingItem* e : m->el()) {
        take(e);
    }
    for (Segment* s = m->first(); s; s = s->next()) {
        for (EngravingItem* a : s->annotations()) {
            take(a);
        }
        for (EngravingItem* e : s->elist()) {
            take(e);
        }
    }
}

//! Everything in [m1, m2] that has links: the bars themselves (Excerpt::linkMeasures links them to
//! the full score's by counting), a multimeasure rest over them, and anything in them.
std::vector<EngravingObject*> linkedIn(Measure* m1, Measure* m2)
{
    std::vector<EngravingObject*> result;
    std::set<EngravingObject*> seen;
    auto take = [&result, &seen](EngravingObject* o) {
        if (o && o->links() && seen.insert(o).second) {
            result.push_back(o);
        }
    };
    for (Measure* m = m1; m; m = m->nextMeasure()) {
        takeMeasure(m, take);
        // and a multimeasure rest that starts at this bar, with what MMRestLayout::changeMeasureElParents
        // moved onto it (Fable's check of #493, M2). Not a rest that starts before the range: it is not
        // removed, and its contents include its first bar's (with the opening time and key signature
        // when it starts at bar 1, exempt in barHoldsOnlyRests), which must stay linked (delta check S-a).
        // Such a rest holding anything is refused in step 1.
        takeMeasure(m->mmRest(), take);
        if (m == m2) {
            break;
        }
    }
    return result;
}
}

Ret ScoreRepairs::removeBarsFromPartOnly(Score* part, int firstBar, int lastBar)
{
    if (!part || part->isMaster() || firstBar < 0 || lastBar < firstBar) {
        return refuse("not a part, or no bars");
    }
    MasterScore* fullScore = part->masterScore();
    Measure* m1 = part->crMeasure(firstBar);
    Measure* m2 = part->crMeasure(lastBar);
    if (!fullScore || !m1 || !m2) {
        return refuse("the bars are not in the part");
    }

    // 1. Refuse first, changing nothing.
    const PartAlignment a = PartAligner::align(fullScore, part);
    const std::set<int> extra(a.extraBars.begin(), a.extraBars.end());
    const std::set<int> withContent(a.extraBarsWithContent.begin(), a.extraBarsWithContent.end());
    for (int i = firstBar; i <= lastBar; ++i) {
        if (!extra.count(i)) {
            return refuse("a bar in the range matches a bar of the full score");
        }
        if (withContent.count(i)) {
            return refuse("a bar in the range holds more than rests");
        }
    }

    const Fraction startTick = m1->tick();
    const Fraction endTick = m2->endTick();
    const Fraction len = endTick - startTick;

    // A staff type entry that starts inside the range without a change element there (older files,
    // FD-213): barHoldsOnlyRests cannot see it, and removing the bars would leave it behind.
    for (const Staff* staff : part->staves()) {
        for (Measure* m = m1; m; m = m->nextMeasure()) {
            if (!m->tick().isZero() && staff->isStaffTypeStartFrom(m->tick())) {
                return refuse("a staff type starts inside the bars");
            }
            if (m == m2) {
                break;
            }
        }
    }

    // Every linked spanner that the part's undoInsertTime adjusts (tick2 >= startTick): SPANNER_TICK
    // and SPANNER_TICKS are always linked, so the value it writes lands on every twin, in the full
    // score and in other parts. That value must be each twin's own (Fable's check of #493, S1: not only
    // the full score's twin; a line linked into another score but not into the full score is refused).
    // Spanners that start or end inside the range were refused above, through barHoldsOnlyRests.
    for (const auto& [tick, sp] : part->spanner()) {
        const std::vector<const Spanner*> twins = twinsElsewhere(sp);
        if (twins.empty() || sp->tick2() < startTick) {
            continue; // the part's own (shortened or removed with the bars, as any deletion does), or before the range
        }
        const bool inFullScore = std::any_of(twins.begin(), twins.end(), [fullScore](const Spanner* t) {
            return t->score() == fullScore;
        });
        if (!inFullScore) {
            return refuse("a line is linked into another part but not into the full score");
        }
        Fraction newTick = sp->tick();
        const Fraction newTicks = sp->ticks();
        if (sp->tick() >= endTick) {
            newTick = sp->tick() - len;               // moved back with its bars
        } else if (sp->tick2() > startTick) {
            return refuse("a line linked to the full score crosses the bars"); // shortened or removed
        }
        // else: it ends exactly where the range starts; undoInsertTime leaves it as it is
        for (const Spanner* twin : twins) {
            if (newTick != twin->tick() || newTicks != twin->ticks()) {
                return refuse("a line linked to the full score would move in the full score too");
            }
        }
    }

    // The part's undoInsertTime ends with InsertTimeUnmanagedSpanner over **every** score in scoreList():
    // the lines of lyrics there are shifted, shortened or removed by the same ticks as the part's. A
    // melisma line whose length changes writes the lyric's own LYRIC_TICKS back (LyricsLine::setProperty,
    // SPANNER_TICKS), and layout does not restore it. So a melisma line in any score that overlaps the
    // range is refused (Fable's check of #493, M1). Dashes are drawn from their lyrics again by the layout.
    // The lines exist once the score has been laid out, which it is when the wizard runs.
    for (Score* s : fullScore->scoreList()) {
        for (const Spanner* sp : s->unmanagedSpanners()) {
            if (sp->isLyricsLine() && toLyricsLine(sp)->isEndMelisma() && sp->tick() < endTick && sp->tick2() > startTick) {
                return refuse("a melisma in the full score or a part runs over the bars");
            }
        }
    }

    // 2. Selection may point into the bars: clear it before anything is removed.
    part->select(nullptr, SelectType::SINGLE, 0);

    // 3. Unlink first, undoably (undoUnlink also unlinks what an element carries, e.g. a rest's lyrics),
    //    so removing the bars cannot reach their twins.
    for (EngravingObject* o : linkedIn(m1, m2)) {
        o->undoUnlink();
    }

    // 4. Remove the bars and shift time, in the part only. moveStaffTypeChanges is true: it also moves
    //    the staff type entries of every later change back with their bars (InsertRemoveMeasures::
    //    removeMeasures); its other half, deleting changes inside the range, finds none (step 1).
    part->undoRemoveMeasures(m1, m2, /*preserveTies*/ false, /*moveStaffTypeChanges*/ true);
    part->undoInsertTime(startTick, -len);

    // undoInsertTime ends with InsertTimeUnmanagedSpanner, which shifts the unmanaged spanners (the
    // lines of lyrics) of **every** score in scoreList(), not only the part's (edit.cpp, inserttime.cpp).
    // Melismas over the range were refused in step 1, so what moves elsewhere are dashes and lines after
    // the range, which the layout draws from their lyrics again: lay every score out in full.
    for (Score* s : fullScore->scoreList()) {
        s->setLayoutAll();
    }

    // 5. The note-input position may point into the removed bars.
    part->inputState().setNoteEntryMode(false);
    part->inputState().setSegment(nullptr);

    return make_ok();
}

//---------------------------------------------------------
//   b1: the repairs that the wizard applies, each inside the caller's transaction
//---------------------------------------------------------

namespace {
//! "Gone": the finding no longer holds (re-checked first); not an error (README, "Contracts").
Ret gone()
{
    return make_ret(Ret::Code::Cancel, "gone");
}

//! The selection may point at what is about to change: clear it in every score (S3).
void deselectEverywhere(MasterScore* score)
{
    for (Score* s : score->scoreList()) {
        s->deselectAll();
    }
}

std::vector<StaffTypeChange*> changesOfStaff(Measure* m, staff_idx_t staffIdx)
{
    std::vector<StaffTypeChange*> result;
    for (EngravingItem* e : m->el()) {
        if (e && e->isStaffTypeChange() && e->staffIdx() == staffIdx) {
            result.push_back(toStaffTypeChange(e));
        }
    }
    return result;
}

//! The changes linked to this one: its twins in other scores, and on linked staves of the same score. Not
//! filtered by score: a file can also link two changes of one staff to each other (one link set), so the
//! callers drop repeats themselves (Fable's check of #495, S-b).
std::vector<StaffTypeChange*> twinsOf(StaffTypeChange* stc)
{
    std::vector<StaffTypeChange*> result;
    if (const LinkedObjects* links = stc->links()) {
        for (EngravingObject* o : *links) {
            if (o != stc && o->isStaffTypeChange()) {
                result.push_back(toStaffTypeChange(o));
            }
        }
    }
    return result;
}

//! One held change (M4, N7): Unlink before a drop, the command, Link to the bar's own change after.
void moveOneHeldChange(StaffTypeChange* held, Measure* rest, MoveHeldStaffTypeChange::Target target)
{
    // An earlier command of this repair may have taken it off its rest already (S-b)
    if (!MoveHeldStaffTypeChange::canMove(held, rest)) {
        return;
    }
    Score* score = held->score();
    Measure* first = rest->mmRestFirst();
    Measure* targetBar = target == MoveHeldStaffTypeChange::Target::RestLastBar ? rest->mmRestLast() : first;
    StaffTypeChange* own = nullptr;
    for (StaffTypeChange* c : changesOfStaff(targetBar, held->staffIdx())) {
        own = c;
        break;
    }

    std::vector<StaffTypeChange*> twins;
    if (own) {
        twins = twinsOf(held);
        if (held->links()) {
            score->undo(new Unlink(held));
        }
    }
    score->undo(new MoveHeldStaffTypeChange(held, rest, target));
    if (own) {
        // #490's guard, evaluated after the unlink
        for (StaffTypeChange* twin : twins) {
            if (twin != own && !own->links()) {
                score->undo(new Link(own, twin));
                break;
            }
        }
    }
}
}

Ret ScoreRepairs::moveStaffTypeChangeOffMMRest(MasterScore* score, const Finding& f, bool toRestEnd)
{
    Measure* first = f.score ? f.score->tick2measure(f.tick) : nullptr;
    Measure* rest = first ? first->mmRest() : nullptr;
    if (!rest) {
        return gone();
    }
    std::vector<StaffTypeChange*> held = changesOfStaff(rest, f.staffIdx);
    if (held.empty() || !MoveHeldStaffTypeChange::canMove(held.front(), rest)) {
        return gone();
    }

    // The held changes of this staff on this rest, in el() order (M5), and their twins held by a rest in
    // other scores (the full score can hold one too). Each change once: two held changes on one rest can
    // share a link set, and then each is the other's twin (Fable's check of #495, S-b).
    std::vector<std::pair<StaffTypeChange*, Measure*> > todo;
    std::set<StaffTypeChange*> queued;
    for (StaffTypeChange* stc : held) {
        if (queued.insert(stc).second) {
            todo.push_back({ stc, rest });
        }
    }
    for (StaffTypeChange* stc : held) {
        for (StaffTypeChange* twin : twinsOf(stc)) {
            Measure* twinRest = twin->parent() && twin->parent()->isMeasure()
                                ? toMeasure(twin->parent()) : nullptr;
            if (twinRest && twinRest->isMMRest() && MoveHeldStaffTypeChange::canMove(twin, twinRest)
                && queued.insert(twin).second) {
                todo.push_back({ twin, twinRest });
            }
        }
    }

    deselectEverywhere(score);
    const auto target = toRestEnd ? MoveHeldStaffTypeChange::Target::RestLastBar : MoveHeldStaffTypeChange::Target::RestFirstBar;
    for (const auto& [stc, r] : todo) {
        moveOneHeldChange(stc, r, target);
    }
    return make_ok();
}

Ret ScoreRepairs::keepOneStaffTypeChange(MasterScore* score, const Finding& f)
{
    Measure* bar = f.score ? f.score->tick2measure(f.tick) : nullptr;
    if (!bar) {
        return gone();
    }
    std::vector<StaffTypeChange*> here = changesOfStaff(bar, f.staffIdx);
    if (here.size() < 2) {
        return gone();
    }

    // This bar, and the bars that hold the twins of its changes (the same duplicates in the linked scores)
    std::vector<std::pair<Measure*, staff_idx_t> > bars { { bar, f.staffIdx } };
    for (StaffTypeChange* stc : here) {
        for (StaffTypeChange* twin : twinsOf(stc)) {
            Measure* tb = twin->parent() && twin->parent()->isMeasure() ? toMeasure(twin->parent()) : nullptr;
            if (tb && !tb->isMMRest()) {
                const std::pair<Measure*, staff_idx_t> key { tb, twin->staffIdx() };
                if (std::find(bars.begin(), bars.end(), key) == bars.end()) {
                    bars.push_back(key);
                }
            }
        }
    }

    // The change kept in the finding's bar is its first; in each twin bar the one linked to it is kept, so
    // the kept changes stay linked to each other whatever the order of el() in each score (Fable's check
    // of #495, S-a). A twin bar with no change linked to it keeps its first, linked to the kept one after
    // the removals when one of the two has no links (Link's constructor asserts its first has none).
    StaffTypeChange* kept = here.front();
    std::vector<StaffTypeChange*> keptElsewhere;
    deselectEverywhere(score);
    for (const auto& [b, staffIdx] : bars) {
        std::vector<StaffTypeChange*> changes = changesOfStaff(b, staffIdx);
        if (changes.empty()) {
            continue;
        }
        StaffTypeChange* keep = changes.front();
        if (b == bar && staffIdx == f.staffIdx) {
            keep = kept;
        } else {
            for (StaffTypeChange* c : changes) {
                if (c->isLinked(kept)) {
                    keep = c;
                    break;
                }
            }
            keptElsewhere.push_back(keep);
        }
        // each other one goes (Unlink first when it has links, N7)
        for (StaffTypeChange* extra : changes) {
            if (extra == keep) {
                continue;
            }
            if (extra->links()) {
                b->score()->undo(new Unlink(extra));
            }
            b->score()->undo(new RemoveDuplicateStaffTypeChange(extra, b));
        }
    }
    for (StaffTypeChange* k : keptElsewhere) {
        if (k->isLinked(kept)) {
            continue;
        }
        if (!k->links()) {
            k->score()->undo(new Link(k, kept));
        } else if (!kept->links()) {
            kept->score()->undo(new Link(kept, k));
        }
    }
    return make_ok();
}

Ret ScoreRepairs::cutEmptyExtraBars(MasterScore* score, const Finding& f)
{
    Score* part = f.score;
    if (!part || part->isMaster()) {
        return gone();
    }
    const PartAlignment a = PartAligner::align(score, part);
    if (!a.inStep || a.extraBars.empty() || !a.extraBarsWithContent.empty()) {
        return gone();
    }
    // In step: the extra bars are one stretch at the end
    return removeBarsFromPartOnly(part, a.extraBars.front(), a.extraBars.back());
}

Ret ScoreRepairs::apply(MasterScore* score, const Finding& finding, RepairOptionId option)
{
    Finding f = finding;
    if (!ScoreChecker::recheck(score, f)) {
        return gone();
    }
    switch (option) {
    case RepairOptionId::MoveChangeToRestEnd: return moveStaffTypeChangeOffMMRest(score, f, true);
    case RepairOptionId::MoveChangeToRestStart: return moveStaffTypeChangeOffMMRest(score, f, false);
    case RepairOptionId::KeepOneChange: return keepOneStaffTypeChange(score, f);
    case RepairOptionId::CutEmptyExtraBars: return cutEmptyExtraBars(score, f);
    case RepairOptionId::KeepTiedNote:
    case RepairOptionId::KeepFirstNote: return removeDoubledNotes(score, f, option);
    case RepairOptionId::KeepBoth: return make_ok(); // the bar stays as it is
    }
    return make_ret(Ret::Code::NotSupported);
}

Ret ScoreRepairs::applyGroup(MasterScore* score, const Findings& group)
{
    Ret result = make_ok();
    for (const Finding& f : group) {
        if (f.options.empty()) {
            continue;
        }
        const Ret ret = apply(score, f, f.options.front().id);
        if (!ret && ret.code() != static_cast<int>(Ret::Code::Cancel)) {
            result = ret; // keep going; the wizard lists what failed
        }
    }
    return result;
}
