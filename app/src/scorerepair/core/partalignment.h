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

#include <vector>

namespace mu::engraving {
class MasterScore;
class Measure;
class Score;
}

namespace mu::scorerepair {
//! How a part's bars line up with the full score's (README, "Parts with more bars than the full
//! score"). Matching goes by content links, not bar numbers: a part's bar matches a bar of the
//! full score when its chords and rests are linked to chords and rests of that bar, at the same
//! position. The bars' own links are only a hint: Excerpt::linkMeasures links them by counting
//! from the start on load, so an extra bar in between would make every later bar look linked.
struct PartAlignment {
    const mu::engraving::Score* part = nullptr;
    int partBars = 0;
    int fullScoreBars = 0;

    //! For each bar of the part (0-based), the matching bar of the full score (0-based), or -1
    //! for an extra bar.
    std::vector<int> fullScoreBarOfPartBar;

    //! Matched bars are the full score's 0, 1, 2, … in order with no gaps, and every extra bar
    //! comes after the last matched one.
    bool inStep = true;
    int outOfStepFromPartBar = -1;   // 0-based, when !inStep

    std::vector<int> extraBars;               // part bars, 0-based
    std::vector<int> extraBarsWithContent;    // the ones that hold anything but rests
    //! Bars whose linked chords and rests point at different full-score bars, or at another
    //! position in the bar. Not extra (they hold linked content) and never cut; the part is out
    //! of step, and line-up is not unambiguous.
    std::vector<int> ambiguousBars;
    //! In a part with no surplus bars: bars whose chords and rests are all unlinked (a voice part's
    //! filled rests). Not extra; they do not make the part out of step.
    std::vector<int> unlinkedBars;

    //! "Remove bars 41–42, so the part lines up again" applies (version 6's rule): out of step,
    //! the bars where it begins hold only rests, and everything else matches in order.
    bool lineUpIsUnambiguous = false;
    std::vector<int> lineUpBars;              // the part bars that rule removes

    bool hasExtraBars() const { return !extraBars.empty(); }
    bool isShorter() const { return partBars < fullScoreBars; }
};

class PartAligner
{
public:
    static PartAlignment align(const mu::engraving::MasterScore* fullScore, const mu::engraving::Score* part);

    //! Only rests, and nothing attached: no text, dynamics, lines that start or end in the bar,
    //! staff type, clef, key or time signature changes, chord symbols (README, "What may be cut").
    static bool barHoldsOnlyRests(const mu::engraving::Score* score, int barIndex);

    //! The multimeasure rest over bar `m`: the one that starts at it, or one that starts earlier and
    //! reaches it (counted by the rest's own length, not mmRestLast(), which reaches to the part's last
    //! bar on a part that has not been laid out). nullptr when there is none.
    static const mu::engraving::Measure* restOver(const mu::engraving::Measure* m);
};
}
