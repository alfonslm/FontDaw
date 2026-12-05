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

#include "scorechecker.h"

#include <algorithm>
#include <map>

#include "engraving/dom/chord.h"
#include "engraving/dom/excerpt.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/stafftypechange.h"

#include "engraving/editing/repairstafftypechanges.h"

#include "partalignment.h"

using namespace muse;
using namespace mu::engraving;
using namespace mu::scorerepair;

namespace {

//! Names a bar of `score` by the full score's number, with the part's own where it differs.
class BarNamer
{
public:
    explicit BarNamer(const MasterScore* fullScore)
        : m_fullScore(fullScore) {}

    BarRef operator()(const Score* score, int barIndex)
    {
        BarRef ref;
        if (score == m_fullScore) {
            ref.fullScoreBar = barIndex + 1;
            return ref;
        }
        auto it = m_alignments.find(score);
        if (it == m_alignments.end()) {
            it = m_alignments.emplace(score, PartAligner::align(m_fullScore, score)).first;
        }
        const PartAlignment& a = it->second;
        const int match = barIndex >= 0 && barIndex < static_cast<int>(a.fullScoreBarOfPartBar.size())
                          ? a.fullScoreBarOfPartBar[barIndex] : -1;
        ref.fullScoreBar = match >= 0 ? match + 1 : 0;
        if (match != barIndex) {
            ref.partBar = barIndex + 1;
        }
        return ref;
    }

private:
    const MasterScore* m_fullScore = nullptr;
    std::map<const Score*, PartAlignment> m_alignments;
};

//! Score::scoreList() and Score::excerpt() are not const; the checker only reads.
std::vector<Score*> scoresOf(const MasterScore* fullScore)
{
    return const_cast<MasterScore*>(fullScore)->scoreList();
}

String partNameOf(const Score* score)
{
    if (!score || score->isMaster()) {
        return String();
    }
    const Excerpt* ex = const_cast<Score*>(score)->excerpt();
    return ex ? ex->name() : String();
}

Finding makeFinding(FindingKind kind, RepairGroup group, Score* score)
{
    Finding f;
    f.kind = kind;
    f.group = group;
    f.score = score;
    f.partName = partNameOf(score);
    return f;
}

std::vector<const StaffTypeChange*> staffTypeChangesIn(const MeasureBase* m)
{
    std::vector<const StaffTypeChange*> result;
    for (const EngravingItem* e : m->el()) {
        if (e && e->isStaffTypeChange()) {
            result.push_back(toStaffTypeChange(e));
        }
    }
    return result;
}

//! A chord on the staff that starts at the bar's start and lasts the whole bar.
bool holdsOneNoteThroughTheBar(const Measure* m, staff_idx_t staffIdx)
{
    const Segment* s = m->first(SegmentType::ChordRest);
    if (!s) {
        return false;
    }
    for (voice_idx_t v = 0; v < VOICES; ++v) {
        const EngravingItem* e = s->element(staffIdx * VOICES + v);
        if (e && e->isChord() && toChord(e)->actualTicks() >= m->ticks()) {
            return true;
        }
    }
    return false;
}

const Score* liveScore(const MasterScore* fullScore, const Score* score)
{
    if (!fullScore || !score) {
        return nullptr;
    }
    const std::vector<Score*> scores = scoresOf(fullScore);
    return std::find(scores.begin(), scores.end(), score) != scores.end() ? score : nullptr;
}
}

Findings ScoreChecker::check(const MasterScore* score)
{
    Findings f;
    if (!score) {
        return f;
    }
    // The owner's order (design README, version 8) is the wizard's business; the checker lists by kind.
    findPartBarCountMismatches(score, f);
    findStaffTypeChangesOnMMRests(score, f);
    findDuplicateStaffTypeChanges(score, f);
    findDoubledNotes(score, f);
    return f;
}

bool ScoreChecker::recheck(const MasterScore* score, Finding& f)
{
    if (!liveScore(score, f.score)) {
        return false;
    }

    Findings now;
    switch (f.kind) {
    case FindingKind::StaffTypeChangeOnMMRest: findStaffTypeChangesOnMMRests(score, now);
        break;
    case FindingKind::DuplicateStaffTypeChanges: findDuplicateStaffTypeChanges(score, now);
        break;
    case FindingKind::DoubledNotes: findDoubledNotes(score, now);
        break;
    case FindingKind::PartLongerThanFullScore:
    case FindingKind::PartShorterThanFullScore:
    case FindingKind::PartOutOfStep: findPartBarCountMismatches(score, now);
        break;
    }

    const bool perPart = f.kind == FindingKind::PartLongerThanFullScore || f.kind == FindingKind::PartShorterThanFullScore
                         || f.kind == FindingKind::PartOutOfStep;
    for (Finding& n : now) {
        if (n.score != f.score) {
            continue;
        }
        if (perPart || (n.kind == f.kind && n.staffIdx == f.staffIdx && n.tick == f.tick && n.voice == f.voice && n.pitch == f.pitch)) {
            f = n;
            return true;
        }
    }
    return false;
}

void ScoreChecker::findStaffTypeChangesOnMMRests(const MasterScore* fullScore, Findings& out)
{
    // The detection half of #489's CompatUtils::moveStaffTypeChangesOutOfMMRests: the same bars, the
    // same guards. A multimeasure rest is read from 5.0 files with its elements, so the rest measure
    // can hold a change before any layout.
    BarNamer barName(fullScore);
    for (Score* score : scoresOf(fullScore)) {
        int index = 0;
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure(), ++index) {
            const Measure* rest = m->mmRest();
            if (!rest) {
                continue;
            }
            for (const StaffTypeChange* stc : staffTypeChangesIn(rest)) {
                const Measure* last = rest->mmRestLast();
                const bool lastKnown = last && last != rest && !last->isMMRest() && last->endTick() == rest->endTick()
                                       && last->tick() >= rest->tick();
                const bool atBarOne = rest->tick().isZero();
                // N5: the same predicate as the repair command, so what is offered can be repaired
                const bool canMove = MoveHeldStaffTypeChange::canMove(stc, rest);

                Finding f = makeFinding(FindingKind::StaffTypeChangeOnMMRest, RepairGroup::OnlyRests, score);
                f.staffIdx = stc->staffIdx();
                f.tick = m->tick();
                f.bar = barName(score, index);
                if (lastKnown) {
                    f.lastBar = barName(score, last->measureIndex());
                }

                if (!canMove) {
                    // #490 leaves these in place: the rest's last bar is not known, or reading the change at bar 1
                    // already replaced the staff's first type. Listed, not repaired here; the hint says what the
                    // user can do (wording to the owner).
                    f.group = RepairGroup::ReportOnly;
                    f.hint = atBarOne
                             ? TranslatableString("scorerepair", "Set the staff type in the part's staff properties.")
                             : TranslatableString("scorerepair", "FontDaw cannot tell which bar this staff type change belongs to; it stays where it is.");
                } else {
                    RepairOption toEnd;
                    toEnd.id = RepairOptionId::MoveChangeToRestEnd;
                    toEnd.label = TranslatableString("scorerepair", "Move it to the rest's last bar, as in the full score");
                    toEnd.recommended = true;
                    RepairOption toStart;
                    toStart.id = RepairOptionId::MoveChangeToRestStart;
                    toStart.label = TranslatableString("scorerepair", "Move it to the rest's first bar");
                    f.options = { toEnd, toStart };
                }
                out.push_back(f);
            }
        }
    }
}

void ScoreChecker::findDuplicateStaffTypeChanges(const MasterScore* fullScore, Findings& out)
{
    // The detection half of CompatUtils::removeDuplicateStaffTypeChanges (FD-213). In a part and the
    // full score both, when linked: the wizard shows the full score's; the repair of b1 reaches the
    // linked bar too.
    // TODO(FontDaw FD-240 c): fold a part's finding into its linked full-score finding in the wizard.
    BarNamer barName(fullScore);
    for (Score* score : scoresOf(fullScore)) {
        int index = 0;
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure(), ++index) {
            std::map<staff_idx_t, int> perStaff;
            for (const StaffTypeChange* stc : staffTypeChangesIn(m)) {
                ++perStaff[stc->staffIdx()];
            }
            for (const auto& [staffIdx, count] : perStaff) {
                if (count < 2) {
                    continue;
                }
                const RepairGroup group = holdsOneNoteThroughTheBar(m, staffIdx) ? RepairGroup::OneHeldNote : RepairGroup::LookTheSame;
                Finding f = makeFinding(FindingKind::DuplicateStaffTypeChanges, group, score);
                f.staffIdx = staffIdx;
                f.tick = m->tick();
                f.bar = barName(score, index);

                RepairOption keepOne;
                keepOne.id = RepairOptionId::KeepOneChange;
                keepOne.label = TranslatableString("scorerepair", "Keep one change");
                keepOne.recommended = true;
                RepairOption keepBoth;
                keepBoth.id = RepairOptionId::KeepBoth;
                keepBoth.label = TranslatableString("scorerepair", "Keep both");
                keepBoth.enabled = false;
                keepBoth.disabledReason = TranslatableString("scorerepair",
                                                             "Two staff type changes in one bar cannot both apply, and keeping both can make saving the score fail.");
                f.options = { keepOne, keepBoth };
                out.push_back(f);
            }
        }
    }
}

void ScoreChecker::findDoubledNotes(const MasterScore*, Findings&)
{
    // TODO(FontDaw FD-240 b2): one pass over all chords; same voice only; not on two tab strings.
}

void ScoreChecker::findPartBarCountMismatches(const MasterScore* fullScore, Findings& out)
{
    for (const Excerpt* ex : fullScore->excerpts()) {
        Score* part = ex ? ex->excerptScore() : nullptr;
        if (!part) {
            continue;
        }
        const PartAlignment a = PartAligner::align(fullScore, part);

        if (a.extraBars.empty() && a.ambiguousBars.empty() && a.inStep) {
            continue; // well formed
        }

        if (a.extraBars.empty()) {
            // Fewer bars, or as many that do not line up: reported only.
            const FindingKind kind = a.partBars < a.fullScoreBars ? FindingKind::PartShorterThanFullScore : FindingKind::PartOutOfStep;
            Finding f = makeFinding(kind, RepairGroup::ReportOnly, part);
            if (a.outOfStepFromPartBar >= 0) {
                f.bar.partBar = a.outOfStepFromPartBar + 1;
            }
            // Wording to the owner. Cut and paste cannot add the bars a shorter part lacks.
            f.hint = kind == FindingKind::PartShorterThanFullScore
                     ? TranslatableString("scorerepair", "The part has fewer bars than the full score. Make the part again from the full score, or add the missing bars in the full score.")
                     : TranslatableString("scorerepair", "Use cut and paste in the part to line it up with the full score.");
            out.push_back(f);
            continue;
        }

        Finding f = makeFinding(FindingKind::PartLongerThanFullScore, RepairGroup::ReportOnly, part);
        f.bar.partBar = a.extraBars.front() + 1;
        f.lastBar.partBar = a.extraBars.back() + 1;
        if (!a.inStep && a.outOfStepFromPartBar >= 0) {
            f.bar.partBar = a.outOfStepFromPartBar + 1;
        }

        if (a.inStep && a.extraBarsWithContent.empty()) {
            // The simple case: panel 2's "Cut N parts"
            f.group = RepairGroup::PartBarCounts;
            RepairOption cut;
            cut.id = RepairOptionId::CutEmptyExtraBars;
            cut.label = TranslatableString("scorerepair", "Remove the extra bars; they hold only rests");
            cut.recommended = true;
            f.options = { cut };
            out.push_back(f);
            continue;
        }

        // Out of step, or content in its extra bars: reported only (owner, 2 December 2026); the user lines
        // the part up with cut and paste.
        f.hint = TranslatableString("scorerepair", "Use cut and paste in the part to line it up with the full score.");
        out.push_back(f);
    }
}
