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

#include <functional>
#include <memory>

#include "engraving/compat/scoreaccess.h"
#include "engraving/dom/chord.h"
#include "engraving/dom/excerpt.h"
#include "engraving/dom/factory.h"
#include "engraving/dom/hairpin.h"
#include "engraving/dom/lyrics.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/note.h"
#include "engraving/dom/part.h"
#include "engraving/dom/rest.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/sig.h"
#include "engraving/dom/spanner.h"
#include "engraving/dom/staff.h"
#include "engraving/dom/stafftype.h"
#include "engraving/dom/stafftypechange.h"
#include "engraving/editing/addremoveelement.h"
#include "engraving/editing/editmeasures.h"
#include "types/translatablestring.h"

namespace mu::scorerepair::tests {
//! Builds the scores the score repair tests need: a full score with parts, and the broken states
//! FD-240 met (a part with bars the full score does not have, at the start, the end or in between),
//! made the only way they can be made: by inserting bars into one score's list, not through the
//! commands, which keep every score in step.
class ScoreRepairFixture
{
public:
    using MasterScore = mu::engraving::MasterScore;
    using Score = mu::engraving::Score;
    using Measure = mu::engraving::Measure;

    static void cmd(Score* score, const std::function<void()>& f)
    {
        score->startCmd(muse::TranslatableString::untranslatable("Score repair tests"));
        f();
        score->endCmd();
    }

    //! A full score with `instruments` one-staff instruments and `bars` bars of 4/4, each holding a
    //! full-bar rest (so that parts made from it link their rests to the full score's).
    static std::unique_ptr<MasterScore> createScore(int bars, int instruments = 1)
    {
        using namespace mu::engraving;
        MasterScore* score = compat::ScoreAccess::createMasterScore(nullptr);
        for (int i = 0; i < instruments; ++i) {
            Part* part = new Part(score);
            score->appendPart(part);
            score->appendStaff(Factory::createStaff(part));
        }
        score->sigmap()->add(0, Fraction(4, 4));
        cmd(score, [score, bars]() {
            Score::InsertMeasureOptions options;
            options.createMeasureRests = false; // false: insertMeasure fills the bar with rests itself (masterscore.cpp)
            for (int i = 0; i < bars; ++i) {
                static_cast<Score*>(score)->insertMeasure(ElementType::MEASURE, nullptr, options);
            }
        });
        return std::unique_ptr<MasterScore>(score);
    }

    //! The part (excerpt) of instrument `instrument`, as File ▸ Parts makes it: linked to the full score.
    static Score* addPart(MasterScore* score, size_t instrument = 0)
    {
        using namespace mu::engraving;
        Score* result = nullptr;
        cmd(score, [score, instrument, &result]() {
            Excerpt* ex = Excerpt::createExcerptsFromParts({ score->parts().at(instrument) }, score).front();
            score->initAndAddExcerpt(ex, false);
            result = ex->excerptScore();
        });
        return result;
    }

    //! Puts a quarter note of `pitch` on beat 1 of bar `bar` (0-based) of `score`, voice 1 of its first
    //! staff, with the usual command, so it reaches the linked scores.
    static void addNote(Score* score, int bar, int pitch = 67, mu::engraving::staff_idx_t staffIdx = 0)
    {
        using namespace mu::engraving;
        cmd(score, [score, bar, pitch, staffIdx]() {
            Measure* m = score->crMeasure(bar);
            Segment* s = m->first(SegmentType::ChordRest);
            NoteVal nval(pitch);
            score->setNoteRest(s, staffIdx * VOICES, nval, Fraction(1, 4));
        });
    }

    //! Inserts `count` bars of 4/4 into `score` only, before its bar `beforeBar` (0-based; -1 appends),
    //! each with a full-bar rest on every staff that is linked to nothing. This is the broken state:
    //! no command does it, since inserting bars through the commands adds them to every score.
    static void insertBarsInOneScoreOnly(Score* score, int beforeBar, int count)
    {
        using namespace mu::engraving;
        cmd(score, [score, beforeBar, count]() {
            for (int i = 0; i < count; ++i) {
                Measure* before = beforeBar >= 0 ? score->crMeasure(beforeBar) : nullptr;
                Measure* m = Factory::createMeasure(score);
                m->setTick(before ? before->tick() : score->last()->endTick());
                m->setTimesig(Fraction(4, 4));
                m->setTicks(Fraction(4, 4));
                m->setNext(before);
                m->setPrev(before ? before->prev() : score->last());
                // moveStc: the score's staff type entries after the new bar move with their bars
                score->undo(new InsertMeasures(m, m, /*moveStc*/ true));
                // The score's own lines at or after the new bar move with their bars, as in a file
                // that went out of step; directly, so the change does not reach their linked twins.
                std::vector<Spanner*> later;
                for (const auto& [t, sp] : score->spanner()) {
                    if (sp->tick() >= m->tick()) {
                        later.push_back(sp);
                    }
                }
                for (Spanner* sp : later) {
                    const Fraction tick = sp->tick() + m->ticks();
                    const Fraction tick2 = sp->tick2() + m->ticks();
                    score->removeSpanner(sp);
                    sp->setTick(tick);
                    sp->setTick2(tick2);
                    score->addSpanner(sp);
                }
                for (staff_idx_t staffIdx = 0; staffIdx < score->nstaves(); ++staffIdx) {
                    Segment* s = m->getSegment(SegmentType::ChordRest, m->tick());
                    Rest* r = Factory::createRest(s, TDuration(DurationType::V_MEASURE));
                    r->setTicks(m->ticks());
                    r->setTrack(staffIdx * VOICES);
                    score->undo(new AddElement(r));
                }
            }
        });
    }

    //! A hairpin on the first staff of the full score from the start of bar `fromBar` to the start of bar
    //! `toBar` (0-based), added with the usual command, so a part made afterwards has it linked.
    static void addHairpin(MasterScore* score, int fromBar, int toBar)
    {
        using namespace mu::engraving;
        cmd(score, [score, fromBar, toBar]() {
            Hairpin* hairpin = Factory::createHairpin(score->dummy());
            hairpin->setTick(score->crMeasure(fromBar)->tick());
            hairpin->setTick2(score->crMeasure(toBar)->tick());
            hairpin->setTrack(0);
            hairpin->setTrack2(0);
            score->undoAddElement(hairpin);
        });
    }

    //! A staff type change on the first staff of the full score at bar `bar` (0-based), to a type with
    //! `lines` lines, added as stafftypechange_dup_tests.cpp's addChange does, so a part made afterwards
    //! has it linked.
    static void addStaffTypeChange(MasterScore* score, int bar, int lines)
    {
        using namespace mu::engraving;
        cmd(score, [score, bar, lines]() {
            Measure* m = score->crMeasure(bar);
            StaffTypeChange* stc = Factory::createStaffTypeChange(m);
            stc->setTrack(0);
            score->undoAddElement(stc);
            score->staff(0)->staffType(m->tick())->setLines(lines);
        });
    }

    //! A lyric `text` with `syllabic` under the first chord of bar `bar` (0-based) of the full score
    //! (addNote first), added with the usual command, so a part made afterwards has it linked.
    static void addLyric(MasterScore* score, int bar, const char* text, mu::engraving::LyricsSyllabic syllabic)
    {
        using namespace mu::engraving;
        cmd(score, [score, bar, text, syllabic]() {
            Segment* s = score->crMeasure(bar)->first(SegmentType::ChordRest);
            ChordRest* cr = toChordRest(s->element(0));
            Lyrics* l = Factory::createLyrics(cr);
            l->setTrack(0);
            l->setPlainText(muse::String::fromUtf8(text));
            l->setSyllabic(syllabic);
            score->undoAddElement(l);
        });
    }

    //! Turns multimeasure rests on in `score` (a part), of at least `minEmpty` bars, and lays it out.
    static void multimeasureRests(Score* score, int minEmpty = 2)
    {
        using namespace mu::engraving;
        cmd(score, [score, minEmpty]() {
            score->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
            score->undoChangeStyleVal(Sid::minEmptyMeasures, minEmpty);
        });
        score->doLayout();
    }

    //! Puts a staff type change on the multimeasure rest that covers bar `bar` (0-based) of `score`,
    //! as a 5.0 file loads it (#489): on the rest measure's el(), not on a bar. Returns the rest measure,
    //! or nullptr when no rest covers the bar (lay out with multimeasureRests first).
    static Measure* holdChangeOnRest(Score* score, int bar, mu::engraving::staff_idx_t staffIdx = 0)
    {
        using namespace mu::engraving;
        Measure* m = score->crMeasure(bar);
        Measure* rest = m ? (m->mmRest() ? m->mmRest() : m->coveringMMRestOrThis()) : nullptr;
        if (!rest || rest == m) {
            return nullptr;
        }
        StaffTypeChange* held = Factory::createStaffTypeChange(rest);
        held->setTrack(staffIdx * VOICES);
        rest->add(held);
        return rest;
    }

    //! `count` staff type changes of the first staff in bar `bar` (0-based) of `score`, added as a file or
    //! the plug-in API does, without the drop's check (FD-213).
    static void addDuplicateChanges(Score* score, int bar, int count = 2, mu::engraving::staff_idx_t staffIdx = 0)
    {
        using namespace mu::engraving;
        cmd(score, [score, bar, count, staffIdx]() {
            Measure* m = score->crMeasure(bar);
            for (int i = 0; i < count; ++i) {
                StaffTypeChange* stc = Factory::createStaffTypeChange(m);
                stc->setTrack(staffIdx * VOICES);
                score->undoAddElement(stc);
            }
        });
    }

    //! The number of lines of the first staff's type in effect at bar `bar` (0-based) of `score`.
    static int linesAt(const Score* score, int bar)
    {
        return score->staff(0)->staffType(score->crMeasure(bar)->tick())->lines();
    }

    //! Replaces the rest of part-only bar `bar` (0-based) of `score` with a whole note of `pitch` that
    //! is linked to nothing (content the full score does not have).
    static void putUnlinkedNote(Score* score, int bar, int pitch = 72)
    {
        using namespace mu::engraving;
        cmd(score, [score, bar, pitch]() {
            Measure* m = score->crMeasure(bar);
            Segment* s = m->first(SegmentType::ChordRest);
            EngravingItem* old = s->element(0);
            if (old) {
                score->undo(new RemoveElement(old));
            }
            Chord* chord = Factory::createChord(s);
            chord->setTrack(0);
            chord->setDurationType(DurationType::V_WHOLE);
            chord->setTicks(m->ticks());
            Note* note = Factory::createNote(chord);
            note->setPitch(pitch);
            note->setTpcFromPitch();
            chord->add(note);
            score->undo(new AddElement(chord));
        });
    }

    static int bars(const Score* score)
    {
        int n = 0;
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            ++n;
        }
        return n;
    }
};
}
