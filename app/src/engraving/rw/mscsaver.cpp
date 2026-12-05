/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited and others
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
#include "mscsaver.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "global/io/buffer.h"
#include "muse_framework_config.h"

#ifdef MUSE_THREADS_SUPPORT
#include <future>
#endif

#include "draw/painter.h"

#include "dom/masterscore.h"
#include "dom/excerpt.h"
#include "dom/imageStore.h"
#include "dom/mscore.h"
#include "dom/page.h"

#include "engraving/automation/internal/automationrw.h"

#include "rwregister.h"
#include "inoutdata.h"

#include "log.h"

using namespace mu;
using namespace muse;
using namespace muse::io;
using namespace mu::engraving;
using namespace mu::engraving::rw;

bool MscSaver::writeMscz(MasterScore* score, MscWriter& mscWriter, bool createThumbnail,
                         const write::WriteContext* ctx)
{
    TRACEFUNC;

    IF_ASSERT_FAILED(mscWriter.isOpened()) {
        return false;
    }

    // FontDaw (FD-213): per-score serialisation times and sizes go to the log
    using SaveClock = std::chrono::steady_clock;
    auto elapsedMs = [](SaveClock::time_point since) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(SaveClock::now() - since).count();
    };

    const SaveClock::time_point masterStart = SaveClock::now();
    size_t masterBytes = 0;

    // Write style of MasterScore
    {
        //! NOTE The style is writing to a separate file only for the master score.
        //! At the moment, the style for the parts is still writing to the score file.
        ByteArray styleData;
        auto styleBuf = Buffer::opened(IODevice::WriteOnly, &styleData);
        score->style().write(&styleBuf);
        mscWriter.writeStyleFile(styleData);
        masterBytes += styleData.size();
    }

    WriteInOutData masterWriteOutData(score);

    if (ctx) {
        masterWriteOutData.ctx = *ctx;
    }

    // Write MasterScore
    {
        ByteArray scoreData;
        auto scoreBuf = Buffer::opened(IODevice::ReadWrite, &scoreData);

        RWRegister::writer()->writeScore(score, &scoreBuf, &masterWriteOutData);

        mscWriter.writeScoreFile(scoreData);
        masterBytes += scoreData.size();
    }
    LOGI() << "save timing: master score " << elapsedMs(masterStart) << " ms, " << masterBytes << " bytes";

    // Write Excerpts
    {
        if (!ctx || !ctx->shouldWriteRange()) {
            const std::vector<Excerpt*>& excerpts = score->excerpts();

            struct ExcerptData {
                String fileName;
                ByteArray styleData;
                ByteArray scoreData;
                long long ms = 0; // FontDaw (FD-213): serialisation time, measured in the worker, logged by the caller
            };

            auto serializeExcerpt = [masterWriteOutData, score](Excerpt* excerpt, size_t excerptIndex) -> ExcerptData {
                Score* partScore = excerpt->excerptScore();
                IF_ASSERT_FAILED(partScore && partScore != score) {
                    return ExcerptData();
                }

                const SaveClock::time_point start = SaveClock::now();
                excerpt->updateFileName(excerptIndex);

                ExcerptData data;
                data.fileName = excerpt->fileName();

                auto styleBuf = Buffer::opened(IODevice::WriteOnly, &data.styleData);
                partScore->style().write(&styleBuf);

                WriteInOutData writeOutData = masterWriteOutData;
                auto scoreBuf = Buffer::opened(IODevice::ReadWrite, &data.scoreData);
                RWRegister::writer()->writeScore(partScore, &scoreBuf, &writeOutData);

                data.ms = std::chrono::duration_cast<std::chrono::milliseconds>(SaveClock::now() - start).count();
                return data;
            };

            auto logExcerpt = [](const ExcerptData& data) {
                LOGI() << "save timing: part '" << data.fileName << "' " << data.ms << " ms, "
                       << (data.styleData.size() + data.scoreData.size()) << " bytes";
            };

#ifdef MUSE_THREADS_SUPPORT
            // Parallelize excerpt serialization (CPU-bound, independent per excerpt)
            std::vector<std::future<ExcerptData> > futures;
            futures.reserve(excerpts.size());

            for (size_t excerptIndex = 0; excerptIndex < excerpts.size(); ++excerptIndex) {
                Excerpt* excerpt = excerpts.at(excerptIndex);

                futures.push_back(std::async(std::launch::async, [serializeExcerpt, excerpt, excerptIndex]() {
                    return serializeExcerpt(excerpt, excerptIndex);
                }));
            }

            // Wait for all serializations to complete, then write to mscWriter sequentially
            // (MscWriter is not thread-safe)
            for (auto& future : futures) {
                ExcerptData data = future.get();
                mscWriter.addExcerptStyleFile(data.fileName, data.styleData);
                mscWriter.addExcerptFile(data.fileName, data.scoreData);
                logExcerpt(data);
            }
#else
            for (size_t excerptIndex = 0; excerptIndex < excerpts.size(); ++excerptIndex) {
                Excerpt* excerpt = excerpts.at(excerptIndex);

                ExcerptData data = serializeExcerpt(excerpt, excerptIndex);
                mscWriter.addExcerptStyleFile(data.fileName, data.styleData);
                mscWriter.addExcerptFile(data.fileName, data.scoreData);
                logExcerpt(data);
            }
#endif
        }
    }

    // Write ChordList
    {
        ChordList* chordList = score->chordList();
        if (chordList->customChordList() && !chordList->empty()) {
            ByteArray chlData;
            auto chlBuf = Buffer::opened(IODevice::WriteOnly, &chlData);
            chordList->write(&chlBuf);
            mscWriter.writeChordListFile(chlData);
        }
    }

    // Write images
    {
        for (ImageStoreItem* ip : imageStore) {
            if (!ip->isUsed(score)) {
                continue;
            }
            ByteArray data = ip->buffer();
            mscWriter.addImageFile(String::fromStdString(ip->hashName()), data);
        }
    }

    // Write thumbnail
    {
        if (createThumbnail && !score->pages().empty()) {
            const SaveClock::time_point thumbStart = SaveClock::now();
            auto pixmap = this->createThumbnail(score);

            ByteArray ba;
            auto b = Buffer::opened(IODevice::WriteOnly, &ba);
            imageProvider()->saveAsPng(pixmap, &b);
            mscWriter.writeThumbnailFile(ba);
            LOGI() << "save timing: thumbnail " << elapsedMs(thumbStart) << " ms, " << ba.size() << " bytes";
        }
    }

    // Write automation
    {
        if (score->automationData()) {
            const SaveClock::time_point automationStart = SaveClock::now();
            ByteArray data = AutomationRW::write(*score->automationData(), false /*writeGenerated*/);
            if (!data.empty()) {
                mscWriter.writeAutomationJsonFile(data);
                LOGI() << "save timing: automation " << elapsedMs(automationStart) << " ms, " << data.size() << " bytes";
            }
        }
    }

    return true;
}

bool MscSaver::exportPart(Score* partScore, MscWriter& mscWriter)
{
    // Write excerpt style as main
    {
        ByteArray excerptStyleData;
        auto styleStyleBuf = Buffer::opened(IODevice::WriteOnly, &excerptStyleData);
        partScore->style().write(&styleStyleBuf);

        mscWriter.writeStyleFile(excerptStyleData);
    }

    // Add the master score's metaTags to the part
    const std::map<String, String> partTags = partScore->metaTags();
    std::map<String, String> effectiveTags = partScore->masterScore()->metaTags();
    for (const auto& [key, val] : partTags) {
        effectiveTags.insert_or_assign(key, val);
    }
    partScore->setMetaTags(effectiveTags);

    // Write excerpt as main score
    {
        ByteArray excerptData;
        auto excerptBuf = Buffer::opened(IODevice::WriteOnly, &excerptData);

        rw::RWRegister::writer()->writeScore(partScore, &excerptBuf);

        mscWriter.writeScoreFile(excerptData);
    }

    // restore in-memory part score's metaTags
    partScore->setMetaTags(partTags);

    // Write thumbnail
    {
        if (!partScore->pages().empty()) {
            auto pixmap = createThumbnail(partScore);

            ByteArray ba;
            auto b = Buffer::opened(IODevice::WriteOnly, &ba);
            imageProvider()->saveAsPng(pixmap, &b);
            mscWriter.writeThumbnailFile(ba);
        }
    }

    return true;
}

std::shared_ptr<muse::draw::Pixmap> MscSaver::createThumbnail(Score* score)
{
    TRACEFUNC;

    // FontDaw (FD-213): the thumbnail is drawn from the layout the score has now. Switching to page
    // view and back laid the whole score out twice outside any undo transaction, which deletes
    // layout-created elements that other parts of the app may still point to. In other views the
    // thumbnail shows the start of the score, cut to the size of a page.
    if (score->pages().empty()) {
        return nullptr;
    }

    Page* page = score->pages().at(0);
    const bool pageView = score->layoutMode() == LayoutMode::PAGE;

    RectF fr = page->pageBoundingRect();
    if (!pageView) {
        const double pageWidth = score->style().styleD(Sid::pageWidth) * DPI;
        const double pageHeight = score->style().styleD(Sid::pageHeight) * DPI;
        fr = RectF(0.0, 0.0, std::min(fr.width(), pageWidth), pageHeight);
    }
    double mag = 512.0 / std::max(fr.width(), fr.height());
    int w = int(fr.width() * mag);
    int h = int(fr.height() * mag);

    int dpm = lrint(DPMM * 1000.0);

    auto pixmap = imageProvider()->createPixmap(w, h, dpm, configuration()->thumbnailBackgroundColor());

    auto painterProvider = imageProvider()->painterForImage(pixmap);
    muse::draw::Painter p(painterProvider, "thumbnail");

    p.setAntialiasing(true);
    p.scale(mag, mag);
    if (!pageView) {
        p.translate(-page->pos());
    }

    rendering::IScoreRenderer::ScorePaintOptions opt;
    opt.isPrinting = true;
    opt.isSetViewport = false;
    opt.printPageBackground = false;
    opt.fromPage = 0;
    opt.toPage = 0;
    if (!pageView) {
        opt.frameRect = fr.translated(page->pos());
    }
    scoreRenderer()->paintScore(&p, score, opt);

    p.endDraw();

    return pixmap;
}
