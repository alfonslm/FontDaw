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

#include "partalignment.h"

#include <map>

#include "engraving/dom/chordrest.h"
#include "engraving/dom/linkedobjects.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/spanner.h"

using namespace mu::engraving;
using namespace mu::scorerepair;

namespace {
std::vector<const Measure*> measuresOf(const Score* score)
{
    std::vector<const Measure*> result;
    for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
        result.push_back(m);
    }
    return result;
}

//! The chord or rest of the full score that `cr` is linked to, or nullptr.
const ChordRest* linkedInFullScore(const ChordRest* cr, const MasterScore* fullScore)
{
    const LinkedObjects* links = cr->links();
    if (!links) {
        return nullptr;
    }
    for (const EngravingObject* o : *links) {
        if (o != cr && o->score() == fullScore && o->isChordRest()) {
            return toChordRest(o);
        }
    }
    return nullptr;
}

constexpr int NO_MATCH = -1;
constexpr int AMBIGUOUS = -2;

//! The full-score bar (0-based) that part bar `m` matches: every linked chord or rest in it is linked
//! to a chord or rest of that one bar, at the same position in the bar. NO_MATCH when nothing in it is
//! linked; AMBIGUOUS when its links point at different bars or at another position.
int matchOf(const Measure* m, const MasterScore* fullScore, const std::map<const Measure*, int>& fullIndex)
{
    int match = NO_MATCH;
    const track_idx_t tracks = m->score()->nstaves() * VOICES;
    for (const Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
        for (track_idx_t track = 0; track < tracks; ++track) {
            const EngravingItem* e = s->element(track);
            if (!e || !e->isChordRest()) {
                continue;
            }
            const ChordRest* twin = linkedInFullScore(toChordRest(e), fullScore);
            if (!twin) {
                continue;
            }
            const Measure* twinBar = twin->measure();
            auto it = twinBar ? fullIndex.find(twinBar) : fullIndex.end();
            if (it == fullIndex.end() || twin->rtick() != toChordRest(e)->rtick()) {
                return AMBIGUOUS;
            }
            if (match == NO_MATCH) {
                match = it->second;
            } else if (match != it->second) {
                return AMBIGUOUS;
            }
        }
    }
    return match;
}
}

PartAlignment PartAligner::align(const MasterScore* fullScore, const Score* part)
{
    PartAlignment a;
    a.part = part;
    if (!fullScore || !part || part == fullScore) {
        return a;
    }

    const std::vector<const Measure*> fullBars = measuresOf(fullScore);
    const std::vector<const Measure*> partBars = measuresOf(part);
    a.fullScoreBars = static_cast<int>(fullBars.size());
    a.partBars = static_cast<int>(partBars.size());

    std::map<const Measure*, int> fullIndex;
    for (int i = 0; i < a.fullScoreBars; ++i) {
        fullIndex[fullBars[i]] = i;
    }

    bool ambiguous = false;
    a.fullScoreBarOfPartBar.reserve(partBars.size());
    for (int i = 0; i < a.partBars; ++i) {
        int match = matchOf(partBars[i], fullScore, fullIndex);
        if (match == AMBIGUOUS) {
            ambiguous = true;
            match = NO_MATCH;
            // An ambiguous bar is not extra: it holds linked content. It is never cut, and it
            // makes the part out of step.
            a.ambiguousBars.push_back(i);
        } else if (match == NO_MATCH) {
            a.extraBars.push_back(i);
            if (!barHoldsOnlyRests(part, i)) {
                a.extraBarsWithContent.push_back(i);
            }
        }
        a.fullScoreBarOfPartBar.push_back(match);
    }

    // A part with no surplus bars has no extra bars: an unmatched bar there holds only unlinked
    // elements, as a voice part's filled full-bar rests do (Excerpt::createExcerpt fills empty voices
    // with unlinked rests). Such bars are "unlinked", and the part is in step if every matched bar is at
    // its own index (Fable's check of #493, S5).
    if (a.partBars <= a.fullScoreBars) {
        a.unlinkedBars = a.extraBars;
        a.extraBars.clear();
        a.extraBarsWithContent.clear();
        a.inStep = !ambiguous && a.partBars == a.fullScoreBars;
        for (int i = 0; a.inStep && i < a.partBars; ++i) {
            const int match = a.fullScoreBarOfPartBar[i];
            if (match >= 0 && match != i) {
                a.inStep = false;
            }
        }
        if (!a.inStep) {
            for (int i = 0; i < a.partBars; ++i) {
                const int match = a.fullScoreBarOfPartBar[i];
                if (match >= 0 && match != i) {
                    a.outOfStepFromPartBar = i;
                    break;
                }
            }
        }
        return a;
    }

    // The matched bars, in the part's order
    std::vector<int> matched;
    int lastMatchedPartBar = -1;
    for (int i = 0; i < a.partBars; ++i) {
        if (a.fullScoreBarOfPartBar[i] >= 0) {
            matched.push_back(a.fullScoreBarOfPartBar[i]);
            lastMatchedPartBar = i;
        }
    }
    bool matchesEveryBarInOrder = !ambiguous && static_cast<int>(matched.size()) == a.fullScoreBars;
    for (int k = 0; matchesEveryBarInOrder && k < static_cast<int>(matched.size()); ++k) {
        matchesEveryBarInOrder = matched[k] == k;
    }

    // In step: the matched bars are the full score's 0, 1, 2, … at the part's own bars 0, 1, 2, …,
    // and every extra bar comes after the last of them.
    a.inStep = matchesEveryBarInOrder;
    for (int i = 0; a.inStep && i <= lastMatchedPartBar; ++i) {
        if (a.fullScoreBarOfPartBar[i] != i) {
            a.inStep = false;
            a.outOfStepFromPartBar = i;
        }
    }
    if (!a.inStep && a.outOfStepFromPartBar < 0) {
        for (int i = 0; i < a.partBars; ++i) {
            if (a.fullScoreBarOfPartBar[i] != i) {
                a.outOfStepFromPartBar = i;
                break;
            }
        }
    }

    // Version 6's rule: removing the extra bars lines the part up, and they hold only rests.
    a.lineUpIsUnambiguous = !a.inStep && matchesEveryBarInOrder && a.extraBarsWithContent.empty() && !a.extraBars.empty();
    if (a.lineUpIsUnambiguous) {
        a.lineUpBars = a.extraBars;
    }

    return a;
}

namespace {
//! Everything in `m` (a bar, or the multimeasure rest over it) that is content, not layout.
bool measureHoldsOnlyRests(const Score* score, const Measure* m)
{
    // Anything attached to the bar itself: text, staff type changes, breaks, markers, …
    for (const EngravingItem* e : m->el()) {
        if (e && !e->generated()) {
            return false;
        }
    }

    const track_idx_t tracks = score->nstaves() * VOICES;
    for (const Segment* s = m->first(); s; s = s->next()) {
        // Annotations: dynamics, staff and system text, chord symbols, …
        for (const EngravingItem* a : s->annotations()) {
            if (a && !a->generated()) {
                return false;
            }
        }
        for (track_idx_t track = 0; track < tracks; ++track) {
            const EngravingItem* e = s->element(track);
            if (!e || e->generated()) {
                continue;
            }
            if (s->isChordRestType()) {
                if (!e->isRest() && !e->isMMRest()) {
                    return false;
                }
                continue;
            }
            // The score's opening clef, key and time signature are its setup, not content
            const bool opening = m->tick().isZero() && s->rtick().isZero()
                                 && (s->isHeaderClefType() || s->isClefType() || s->isKeySigType() || s->isTimeSigType());
            if (opening) {
                continue;
            }
            // Other clefs, key and time signatures, breaths, end barlines, ambitus, … that the layout does not draw
            return false;
        }
    }
    return true;
}
}

const Measure* PartAligner::restOver(const Measure* m)
{
    if (!m) {
        return nullptr;
    }
    if (m->mmRest()) {
        return m->mmRest(); // the rest starts at this bar
    }
    const Measure* covering = m->coveringMMRestOrThis();
    if (!covering || covering == m) {
        return nullptr;
    }
    // read500 does not set a loaded rest's next, so on a part that has not been laid out (a part that
    // is not open) mmRestLast() and coveringMMRestOrThis() reach to the part's last bar. A rest covers a
    // bar only up to its own length, as the detector's guard for the rest's last bar also requires.
    if (m->tick() >= covering->tick() + covering->ticks()) {
        return nullptr;
    }
    return covering;
}

bool PartAligner::barHoldsOnlyRests(const Score* score, int barIndex)
{
    const Measure* m = score ? score->crMeasure(barIndex) : nullptr;
    if (!m) {
        return false;
    }

    // The bar, and a multimeasure rest over it (its own, or one that starts earlier): the rest measure
    // holds what MMRestLayout::changeMeasureElParents moved onto it, from the first bar (time and key
    // signatures, ambitus, first-segment annotations) and the last (el(), end barline, clef, breath), and
    // 5.0 files load in that state (#489).
    if (!measureHoldsOnlyRests(score, m)) {
        return false;
    }
    const Measure* rest = PartAligner::restOver(m);
    if (rest && !measureHoldsOnlyRests(score, rest)) {
        return false;
    }

    // Lines that start or end in the bar
    const int start = m->tick().ticks();
    const int end = m->endTick().ticks();
    for (const auto& interval : score->spannerMap().findOverlapping(start, end - 1)) {
        const Spanner* sp = interval.value;
        const int s0 = sp->tick().ticks();
        const int s1 = sp->tick2().ticks();
        if ((s0 >= start && s0 < end) || (s1 > start && s1 <= end)) {
            return false;
        }
    }
    return true;
}
