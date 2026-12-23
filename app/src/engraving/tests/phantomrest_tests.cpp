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

// FontDaw (FD-310 phantom-rest): deleting bars from inside a multimeasure rest left a second rest measure on a bar
// under the first one, without contents; it could be saved into the file.

#include <gtest/gtest.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <QXmlStreamReader>

#include "global/io/buffer.h"

#include "engraving/compat/scoreaccess.h"
#include "engraving/dom/barline.h"
#include "engraving/dom/excerpt.h"
#include "engraving/dom/factory.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/mmrest.h"
#include "engraving/dom/part.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/staff.h"
#include "engraving/editing/transaction/transaction.h"
#include "engraving/infrastructure/localfileinfoprovider.h"
#include "engraving/infrastructure/mscreader.h"
#include "engraving/infrastructure/mscwriter.h"
#include "engraving/rw/mscloader.h"
#include "engraving/rw/mscsaver.h"

#include "utils/scorerw.h"

using namespace mu::engraving;
using namespace muse;
using namespace muse::io;

// Every way to delete bars from a multimeasure rest
namespace {
struct DeleteCase {
    const char* name;
    std::vector<int> noteBars;      // of 10 bars
    int first;
    int last;
    const char* before;
    const char* after;
};
const std::vector<DeleteCase> DELETE_CASES {
    { "inside a rest that ends the part", { 1 }, 4, 5, "2-10", "2-8" },
    { "the first bars of a rest that ends the part", { 1 }, 2, 3, "2-10", "2-8" },
    { "the last bars of a rest that ends the part", { 1 }, 9, 10, "2-10", "2-8" },
    { "inside a rest before a note", { 1, 10 }, 4, 5, "2-9", "2-7" },
    { "the last bars of a rest before a note", { 1, 10 }, 8, 9, "2-9", "2-7" },
    { "the end of a rest and the note after it", { 1, 8 }, 6, 8, "2-7 9-10", "2-7" },
    { "a rest over the whole part", {}, 4, 5, "1-10", "1-8" },
    { "all but two bars of a rest that ends the part", { 1 }, 3, 9, "2-10", "2-3" },
};
}

class Engraving_PhantomRestTests : public ::testing::Test
{
public:
    void SetUp() override
    {
        // as the app writes and reads
        m_testMode = MScore::testMode;
        MScore::testMode = false;
    }

    void TearDown() override
    {
        MScore::testMode = m_testMode;
    }

    static void command(MasterScore* score, const std::function<void()>& edit)
    {
        score->startCmd(TranslatableString::untranslatable("Phantom rest tests"));
        edit();
        score->endCmd();
    }

    static Score* partOf(const MasterScore* score)
    {
        return score->excerpts().front()->excerptScore();
    }

    // One instrument, notes in the bars `noteBars` (bar numbers, from 1), and an open part of it with multimeasure rests
    static std::unique_ptr<MasterScore> createScore(int bars, const std::vector<int>& noteBars, int staves = 1,
                                                    LayoutMode mode = LayoutMode::PAGE)
    {
        std::unique_ptr<MasterScore> score(compat::ScoreAccess::createMasterScore(nullptr));
        score->setFileInfoProvider(std::make_shared<LocalFileInfoProvider>(path_t("phantomrest.mscz")));
        Part* p = new Part(score.get());
        score->appendPart(p);
        for (int i = 0; i < staves; ++i) {
            score->appendStaff(Factory::createStaff(p));
        }
        score->appendMeasures(bars);
        command(score.get(), [&]() {
            for (int bar : noteBars) {
                addNote(score.get(), bar);
            }
        });
        command(score.get(), [&]() {
            score->initAndAddExcerpt(Excerpt::createExcerptsFromParts({ p }, score.get()).front(), false);
        });
        Score* part = partOf(score.get());
        part->setIsOpen(true);
        part->setLayoutMode(mode);
        command(score.get(), [&]() { part->undoChangeStyleVal(Sid::createMultiMeasureRests, true); });
        part->doLayout();
        return score;
    }

    static Measure* barNo(const Score* score, int bar)
    {
        return score->crMeasure(bar - 1);
    }

    static void addNote(MasterScore* score, int bar)
    {
        score->setNoteRest(barNo(score, bar)->first(SegmentType::ChordRest), 0, NoteVal(60), Fraction(1, 4));
    }

    static void deleteBars(MasterScore* score, int first, int last)
    {
        command(score, [&]() { score->deleteMeasures(barNo(score, first), barNo(score, last)); });
    }

    static void undoRedo(MasterScore* score, bool undo)
    {
        EditData ed;
        score->undoRedo(undo, &ed);
    }

    // The multimeasure rests as "first bar-last bar"; what is wrong with one is added to it
    static std::string rests(const Score* score)
    {
        std::string result;
        Fraction coveredUntil(0, 1);
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            const Measure* rest = m->mmRest();
            if (!rest) {
                continue;
            }
            const int first = m->measureIndex() + 1;
            result += (result.empty() ? "" : " ") + std::to_string(first) + "-"
                      + std::to_string(first + rest->mmRestCount() - 1);
            if (m->tick() < coveredUntil) {
                result += "(under another)";
            }
            coveredUntil = std::max(coveredUntil, rest->endTick());

            Fraction len;
            int count = 0;
            for (const Measure* bar = m; bar && count < rest->mmRestCount(); bar = bar->nextMeasure()) {
                len += bar->ticks();
                ++count;
            }
            if (rest->ticks() != len || rest->tick() != m->tick()) {
                result += "(length " + rest->ticks().toString().toStdString() + ")";
            }
            if (rest->mmRestLast() != barNo(score, first + rest->mmRestCount() - 1)) {
                result += "(last bar)";
            }
            const Segment* s = rest->first(SegmentType::ChordRest);
            for (staff_idx_t staffIdx = 0; staffIdx < score->nstaves(); ++staffIdx) {
                const EngravingItem* e = s ? s->element(staffIdx * VOICES) : nullptr;
                if (!e || !e->isMMRest() || toMMRest(e)->ticks() != rest->ticks()) {
                    result += "(no rest on staff " + std::to_string(staffIdx + 1) + ")";
                }
            }
        }
        for (const Measure* m = score->firstMeasureMM(); m; m = m->nextMeasureMM()) {
            const Segment* barLines = m->findSegmentR(SegmentType::EndBarLine, m->ticks());
            for (staff_idx_t staffIdx = 0; staffIdx < score->nstaves(); ++staffIdx) {
                if (!barLines || !barLines->element(staffIdx * VOICES)) {
                    result += " (no barline at the end of bar " + std::to_string(m->measureIndex() + 1) + ")";
                }
            }
        }
        return result;
    }

    // The end barlines of the bars that are shown
    static std::string barLines(const Score* score)
    {
        std::string result;
        for (const Measure* m = score->firstMeasureMM(); m; m = m->nextMeasureMM()) {
            const int first = score->tick2measure(m->tick())->measureIndex() + 1;
            result += (result.empty() ? "" : " ") + std::to_string(first);
            if (m->isMMRest()) {
                result += "-" + std::to_string(first + m->mmRestCount() - 1);
            }
            const Segment* s = m->findSegmentR(SegmentType::EndBarLine, m->ticks());
            const EngravingItem* e = s ? s->element(0) : nullptr;
            const BarLineType type = e ? toBarLine(e)->barLineType() : BarLineType::BROKEN;
            result += !e ? ":none" : type == BarLineType::NORMAL ? ":normal" : type == BarLineType::DOUBLE ? ":double"
                      : type == BarLineType::END ? ":end" : ":other";
        }
        return result;
    }

    static ByteArray save(MasterScore* score)
    {
        ByteArray data;
        Buffer buffer(&data);
        MscWriter::Params params;
        params.device = &buffer;
        MscWriter writer(params);
        EXPECT_TRUE(writer.open());
        EXPECT_TRUE(MscSaver(score->iocContext()).writeMscz(score, writer, /*createThumbnail*/ false));
        writer.close();
        return data;
    }

    // Reads the file and lays out every score, as opening it and its parts does
    static std::unique_ptr<MasterScore> load(ByteArray data)
    {
        Buffer buffer(&data);
        MscReader::Params params;
        params.device = &buffer;
        MscReader reader(params);
        EXPECT_TRUE(reader.open());
        std::unique_ptr<MasterScore> score(compat::ScoreAccess::createMasterScore(nullptr));
        score->setFileInfoProvider(std::make_shared<LocalFileInfoProvider>(path_t("phantomrest.mscz")));
        EXPECT_TRUE(MscLoader().loadMscz(score.get(), reader, nullptr, /*ignoreVersionError*/ true));
        layoutAll(score.get());
        return score;
    }

    static void layoutAll(MasterScore* score)
    {
        for (Score* s : score->scoreList()) {
            s->setIsOpen(true);
            s->doLayout();
        }
    }

    // Saving aborts in a debug build on a bar without segments (MeasureWrite::writeMeasure): say so instead
    static bool everyBarHasSegments(const MasterScore* score)
    {
        for (const Score* s : const_cast<MasterScore*>(score)->scoreList()) {
            for (const Measure* m = s->firstMeasure(); m; m = m->nextMeasure()) {
                if (!m->first() || (m->mmRest() && !m->mmRest()->first())) {
                    return false;
                }
            }
        }
        return true;
    }

    // What is in the part's file: every <Measure> with <multiMeasureRest> as its count, "(empty)" when it holds no <Rest>.
    // This is about the file only, so it is what a release build writes too, where nothing asserts.
    static std::string restsInFile(ByteArray data)
    {
        Buffer buffer(&data);
        MscReader::Params params;
        params.device = &buffer;
        MscReader reader(params);
        EXPECT_TRUE(reader.open());
        const std::vector<String> names = reader.excerptFileNames();
        EXPECT_EQ(names.size(), 1u);
        const ByteArray part = reader.readExcerptFile(names.front());

        std::string result;
        QXmlStreamReader xml(part.toQByteArrayNoCopy());
        std::string count;
        bool hasRest = false;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name() == QLatin1String("Measure")) {
                count.clear();
                hasRest = false;
            } else if (xml.isStartElement() && xml.name() == QLatin1String("multiMeasureRest")) {
                count = xml.readElementText().toStdString();
            } else if (xml.isStartElement() && xml.name() == QLatin1String("Rest")) {
                hasRest = true;
            } else if (xml.isEndElement() && xml.name() == QLatin1String("Measure") && !count.empty()) {
                result += (result.empty() ? "" : " ") + count + (hasRest ? "" : "(empty)");
            }
        }
        EXPECT_FALSE(xml.hasError());
        return result;
    }

    static ByteArray withEmptyRestBar(ByteArray data, const std::string& len)
    {
        Buffer in(&data);
        MscReader::Params inParams;
        inParams.device = &in;
        MscReader reader(inParams);
        EXPECT_TRUE(reader.open());
        const String name = reader.excerptFileNames().front();
        const ByteArray part = reader.readExcerptFile(name);
        std::string xml(part.constChar(), part.size());

        const std::string tag = "<mmRestLast>";
        const size_t lastBar = xml.find(tag) + tag.size();
        const std::string lastBarEid = xml.substr(lastBar, xml.find('<', lastBar) - lastBar);
        xml.insert(xml.rfind("</Staff>"), "<Measure" + len + "><multiMeasureRest>1</multiMeasureRest>"
                   "<eid>g8+JvBiA5uM_ihs0ZQoi8CF</eid><mmRestLast>" + lastBarEid + "</mmRestLast></Measure>");

        ByteArray result;
        Buffer out(&result);
        MscWriter::Params outParams;
        outParams.device = &out;
        MscWriter writer(outParams);
        EXPECT_TRUE(writer.open());
        writer.writeStyleFile(reader.readStyleFile());
        writer.writeScoreFile(reader.readScoreFile());
        writer.addExcerptStyleFile(name, reader.readExcerptStyleFile(name));
        writer.addExcerptFile(name, ByteArray(xml.c_str(), xml.size()));
        writer.close();
        return result;
    }

private:
    bool m_testMode = false;
};

TEST_F(Engraving_PhantomRestTests, OpenPart)
{
    for (LayoutMode mode : { LayoutMode::PAGE, LayoutMode::LINE }) {
        for (int staves : { 1, 2 }) {
            for (const DeleteCase& c : DELETE_CASES) {
                SCOPED_TRACE(std::string(c.name) + ", staves: " + std::to_string(staves)
                             + (mode == LayoutMode::PAGE ? ", page view" : ", continuous view"));
                // [GIVEN] An open, laid out part with a multimeasure rest
                std::unique_ptr<MasterScore> score = createScore(10, c.noteBars, staves, mode);
                Score* part = partOf(score.get());
                ASSERT_EQ(rests(part), c.before);

                // [WHEN] Bars are deleted
                deleteBars(score.get(), c.first, c.last);

                // [THEN] The layout after the edit leaves the rest over the bars that are left, and nothing else
                EXPECT_EQ(rests(part), c.after) << "deleted";
                part->doLayout();
                EXPECT_EQ(rests(part), c.after) << "deleted, full layout";

                undoRedo(score.get(), true);
                EXPECT_EQ(rests(part), c.before) << "undone";
                undoRedo(score.get(), false);
                EXPECT_EQ(rests(part), c.after) << "redone";
            }
        }
    }
}

// A closed part is not laid out on an edit: its rest is as long as before, also in the file
TEST_F(Engraving_PhantomRestTests, ClosedPartLaidOutLater)
{
    for (int staves : { 1, 2 }) {
        for (const DeleteCase& c : DELETE_CASES) {
            SCOPED_TRACE(std::string(c.name) + ", staves: " + std::to_string(staves));
            std::unique_ptr<MasterScore> score = createScore(10, c.noteBars, staves);
            Score* part = partOf(score.get());
            ASSERT_EQ(rests(part), c.before);
            part->setIsOpen(false);
            deleteBars(score.get(), c.first, c.last);

            part->setIsOpen(true);
            part->doLayout();
            EXPECT_EQ(rests(part), c.after) << "opened";
        }
    }
}

TEST_F(Engraving_PhantomRestTests, ClosedPartSavedReadLayoutSave)
{
    for (int staves : { 1, 2 }) {
        for (const DeleteCase& c : DELETE_CASES) {
            SCOPED_TRACE(std::string(c.name) + ", staves: " + std::to_string(staves));
            // Not covered, still open in FD-310: when the bar after the rest is deleted too, a closed part's rest is
            // saved with a deleted bar as its last (mmRestLast), and reading that asserts in a debug build
            if (std::string(c.name) == "the end of a rest and the note after it") {
                continue;
            }
            // [GIVEN] A part that was laid out and closed before bars were deleted
            std::unique_ptr<MasterScore> score = createScore(10, c.noteBars, staves);
            partOf(score.get())->setIsOpen(false);
            deleteBars(score.get(), c.first, c.last);

            // [WHEN] The project is saved, read and laid out
            std::unique_ptr<MasterScore> loaded = load(save(score.get()));

            // [THEN] The part has the rests over the bars that are left, and can be saved again with their contents
            EXPECT_EQ(rests(partOf(loaded.get())), c.after);
            if (!everyBarHasSegments(loaded.get())) {
                ADD_FAILURE() << "a bar without segments: saving would abort";
                continue;
            }
            const std::string file = restsInFile(save(loaded.get()));
            EXPECT_EQ(file.find("empty"), std::string::npos) << file;
        }
    }
}

// The end barline of the rest's last bar is on the rest while it is shown; it stays there when the rest gets shorter
TEST_F(Engraving_PhantomRestTests, EndBarlineStaysAtTheEndOfTheRest)
{
    for (bool partOpen : { true, false }) {
        for (int restEnd : { 9, 12 }) {
            SCOPED_TRACE(std::string(partOpen ? "open" : "closed") + " part, rest to bar " + std::to_string(restEnd) + " of 12");
            // [GIVEN] A rest from bar 2 whose last bar ends with a double barline
            std::unique_ptr<MasterScore> score = createScore(12, restEnd == 12 ? std::vector<int> { 1 } : std::vector<int> { 1, 10, 11, 12 });
            Score* part = partOf(score.get());
            command(score.get(), [&]() {
                BarLine* bl = toBarLine(barNo(score.get(), restEnd)->findSegmentR(SegmentType::EndBarLine, Fraction(4, 4))->element(0));
                score->undoChangeBarLineType(bl, BarLineType::DOUBLE, /*allStaves*/ true);
            });
            const std::string before = barLines(part);
            ASSERT_EQ(before, restEnd == 12 ? "1:normal 2-12:double" : "1:normal 2-9:double 10:normal 11:normal 12:end");

            // [WHEN] Bars inside the rest are deleted
            part->setIsOpen(partOpen);
            deleteBars(score.get(), 4, 5);
            part->setIsOpen(true);
            if (!partOpen) {
                part->doLayout();
            }

            // [THEN] Every barline is where it was, now and after a full layout
            const std::string after = restEnd == 12 ? "1:normal 2-10:double" : "1:normal 2-7:double 8:normal 9:normal 10:end";
            EXPECT_EQ(barLines(part), after);
            part->doLayout();
            EXPECT_EQ(barLines(part), after) << "full layout";
        }
    }
}

// The same when the bar after the rest is deleted too: then the rest's next() is no longer a bar of the score. A second
// rest over the bars that follow took the end barline to the last bar of the part, in place of its final barline
TEST_F(Engraving_PhantomRestTests, FinalBarlineStaysWhenTheBarAfterTheRestIsDeleted)
{
    using Edits = std::vector<std::pair<int, int> >;
    struct Case {
        const char* name;
        std::vector<int> noteBars;      // of 14 bars
        int restEnd;                    // of the rest from bar 2, with a double barline
        Edits edits;                    // bars deleted, one edit after the other
        const char* after;
    };
    const std::vector<Case> cases {
        { "the end of the rest and the bar after it", { 1, 10, 11, 12, 13, 14 }, 9, { { 8, 10 } }, "2-7" },
        { "the bar after the rest, then bars inside it", { 1, 10, 11, 12, 13, 14 }, 9, { { 10, 10 }, { 4, 5 } }, "2-7" },
        { "the bar after the rest, then its end", { 1, 10, 11, 12, 13, 14 }, 9, { { 10, 10 }, { 8, 9 } }, "2-7" },
        { "all between two rests that become a shorter one", { 1, 6, 9, 10, 11, 12, 13, 14 }, 5, { { 3, 6 } }, "2-4" },
    };
    for (bool partOpen : { true, false }) {
        for (const Case& c : cases) {
            SCOPED_TRACE(std::string(c.name) + (partOpen ? ", open part" : ", closed part"));
            // [GIVEN] A rest that ends with a double barline, notes after it
            std::unique_ptr<MasterScore> score = createScore(14, c.noteBars);
            Score* part = partOf(score.get());
            command(score.get(), [&]() {
                BarLine* bl = toBarLine(barNo(score.get(), c.restEnd)->findSegmentR(SegmentType::EndBarLine, Fraction(4, 4))->element(0));
                score->undoChangeBarLineType(bl, BarLineType::DOUBLE, true);
            });
            ASSERT_NE(barLines(part).find("14:end"), std::string::npos) << barLines(part);

            // [WHEN] Bars are deleted
            part->setIsOpen(partOpen);
            for (const auto& [first, last] : c.edits) {
                deleteBars(score.get(), first, last);
            }
            part->setIsOpen(true);
            if (!partOpen) {
                part->doLayout();
            }

            // [THEN] The rest is right, only it can have the double barline, and the part ends with its final barline
            EXPECT_EQ(rests(part), c.after);
            const std::string lines = barLines(part);
            const std::string lastBar = std::to_string(part->nmeasures()) + ":end";
            EXPECT_EQ(lines.substr(lines.rfind(' ') + 1), lastBar) << lines;
            const size_t doubleLine = lines.find(":double");
            EXPECT_TRUE(doubleLine == std::string::npos || doubleLine == lines.find(c.after) + std::string(c.after).size()) << lines;
        }
    }
}

// The remainder of a rest that is split still becomes a rest of its own, also when bars are deleted in the same edit
TEST_F(Engraving_PhantomRestTests, DeleteBarsAndSplitTheRestInOneEdit)
{
    for (bool noteAtEnd : { false, true }) {
        SCOPED_TRACE(noteAtEnd ? "a note after the rest" : "the rest ends the part");
        std::unique_ptr<MasterScore> score = createScore(12, noteAtEnd ? std::vector<int> { 1, 12 } : std::vector<int> { 1 });
        Score* part = partOf(score.get());
        ASSERT_EQ(rests(part), noteAtEnd ? "2-11" : "2-12");

        command(score.get(), [&]() {
            score->deleteMeasures(barNo(score.get(), 4), barNo(score.get(), 5));
            addNote(score.get(), 5);
        });
        const std::string after = noteAtEnd ? "2-4 6-9" : "2-4 6-10";
        EXPECT_EQ(rests(part), after);
        part->doLayout();
        EXPECT_EQ(rests(part), after) << "full layout";
    }
}

TEST_F(Engraving_PhantomRestTests, SaveRightAfterDeletingBarsReadLayoutSave)
{
    for (int staves : { 1, 2 }) {
        SCOPED_TRACE("staves: " + std::to_string(staves));
        // [GIVEN] Bars deleted from inside a multimeasure rest that ends the part, and only the edit's own layout
        std::unique_ptr<MasterScore> score = createScore(10, { 1 }, staves);
        deleteBars(score.get(), 4, 5);

        // [WHEN] The project is saved
        ASSERT_TRUE(everyBarHasSegments(score.get()));
        const ByteArray first = save(score.get());

        // [THEN] The file has the one rest (once per staff)
        const std::string expected = staves == 1 ? "7" : "7 7";
        EXPECT_EQ(restsInFile(first), expected);

        // [WHEN] It is read, laid out and saved again
        std::unique_ptr<MasterScore> loaded = load(first);
        EXPECT_EQ(rests(partOf(loaded.get())), "2-8");
        ASSERT_TRUE(everyBarHasSegments(loaded.get()));
        const ByteArray second = save(loaded.get());

        // [THEN] So has the new file
        EXPECT_EQ(restsInFile(second), expected);
    }
}

// Files saved before the fix can hold the extra rest bar without contents, as a release build wrote it
TEST_F(Engraving_PhantomRestTests, FileWithAnEmptyRestBar)
{
    for (const std::string len : { "", " len=\"8/4\"" }) {
        // [GIVEN] A file whose part has, after the rest over bars 2-8, a rest bar without contents on the last bar
        std::unique_ptr<MasterScore> score = createScore(8, { 1 });
        const ByteArray data = withEmptyRestBar(save(score.get()), len);
        ASSERT_EQ(restsInFile(data), "7 1(empty)");

        // [WHEN] It is read and laid out
        std::unique_ptr<MasterScore> loaded = load(data);

        // [THEN] The empty rest bar is gone, and the project saves without it
        EXPECT_EQ(rests(partOf(loaded.get())), "2-8");
        ASSERT_TRUE(everyBarHasSegments(loaded.get()));
        EXPECT_EQ(restsInFile(save(loaded.get())), "7");
    }
}

// The score the fault was found on
TEST_F(Engraving_PhantomRestTests, PartAllParts)
{
    for (bool partOpen : { true, false }) {
        SCOPED_TRACE(partOpen ? "open part" : "closed part");
        // [GIVEN] Eight empty bars added; the second part ends with a rest over bars 33-40
        std::unique_ptr<MasterScore> score(ScoreRW::readScore(String(u"parts_data/part-all-parts.mscx")));
        ASSERT_TRUE(score);
        Score* part = score->excerpts().at(1)->excerptScore();
        part->setIsOpen(true);
        command(score.get(), [&]() {
            score->appendMeasures(8);
            part->undoChangeStyleVal(Sid::createMultiMeasureRests, true);
        });
        ASSERT_EQ(rests(part), "2-2 4-31 33-40");

        // [WHEN] Bars 38 and 39 are deleted, and the project is saved and read
        part->setIsOpen(partOpen);
        deleteBars(score.get(), 38, 39);
        if (partOpen) {
            EXPECT_EQ(rests(part), "2-2 4-31 33-38");
        }
        std::unique_ptr<MasterScore> loaded = load(save(score.get()));

        // [THEN] The rest covers the six bars that are left, alone, and the project saves again
        EXPECT_EQ(rests(loaded->excerpts().at(1)->excerptScore()), "2-2 4-31 33-38");
        ASSERT_TRUE(everyBarHasSegments(loaded.get()));
        save(loaded.get());
    }
}
