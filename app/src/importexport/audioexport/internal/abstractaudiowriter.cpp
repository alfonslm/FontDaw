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

#include "abstractaudiowriter.h"

#include "importexport/audioexport/audioexporttypes.h"

#include "arrangement/iarrangementcontroller.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QThread>

#include "global/containers.h"
#include "log.h"

#include "audio/common/audioerrors.h"
#include "global/async/notifylist.h"

#include "notation/inotation.h"
#include "notation/inotationparts.h"
#include "engraving/dom/part.h"

using namespace muse;
using namespace muse::audio;
using namespace mu::iex::audioexport;
using namespace mu::project;
using namespace mu::notation;

std::vector<INotationWriter::UnitType> AbstractAudioWriter::supportedUnitTypes() const
{
    return { UnitType::PER_PART };
}

bool AbstractAudioWriter::supportsUnitType(UnitType unitType) const
{
    std::vector<UnitType> unitTypes = supportedUnitTypes();
    return std::find(unitTypes.cbegin(), unitTypes.cend(), unitType) != unitTypes.cend();
}

Ret AbstractAudioWriter::writeSync(INotationPtr notation, io::IODevice& dstDevice, const Options& options)
{
    IF_ASSERT_FAILED(unitTypeFromOptions(options) == UnitType::PER_PART) {
        return Ret(Ret::Code::NotSupported);
    }

    //! NOTE Blocking variant, for the callers that can't wait asynchronously
    bool isFinished = false;
    Ret result;

    doWriteAsync(notation, dstDevice, options, [&isFinished, &result](const Ret& ret) {
        result = ret;
        isFinished = true;
    });

    while (!isFinished) {
        application()->processEvents();
        QThread::yieldCurrentThread();
    }

    return result;
}

async::Promise<Ret> AbstractAudioWriter::write(INotationPtr notation, io::IODevice& dstDevice, const Options& options)
{
    IF_ASSERT_FAILED(unitTypeFromOptions(options) == UnitType::PER_PART) {
        return async::make_promise<Ret>([](auto resolve) {
            return resolve(Ret(Ret::Code::NotSupported));
        });
    }

    return async::make_promise<Ret>([this, notation, &dstDevice, options](auto resolve) {
        doWriteAsync(notation, dstDevice, options, [resolve](const Ret& ret) {
            (void)resolve(ret);
        });

        return async::Promise<Ret>::Result::unchecked();
    });
}

Ret AbstractAudioWriter::writeListSync(const INotationPtrList&, io::IODevice&, const Options& options)
{
    IF_ASSERT_FAILED(unitTypeFromOptions(options) == UnitType::MULTI_PART) {
        return Ret(Ret::Code::NotSupported);
    }

    if (supportsUnitType(muse::value(options, OptionKey::UNIT_TYPE, Val(UnitType::PER_PAGE)).toEnum<UnitType>())) {
        NOT_IMPLEMENTED;
        return Ret(Ret::Code::NotImplemented);
    }

    NOT_SUPPORTED;
    return Ret(Ret::Code::NotSupported);
}

void AbstractAudioWriter::abort()
{
    if (m_iocContext) {
        //! NOTE If the writing is still waiting for the audio system or the playback, it must not start later
        muse::ContextInject<playback::IPlaybackController> playbackController = { m_iocContext };
        startAudioController()->isAudioStartedChanged().disconnect(this);
        playbackController()->playbackInitedChanged().disconnect(this);
    }

    //! FontDaw: nor after the audio tracks are loaded
    if (m_waitingArrangement) {
        m_waitingArrangement->isLoadedChanged().disconnect(this);
        m_waitingArrangement = nullptr;
    }

    //! FontDaw: writeParts() waits for this
    m_writeRet = make_ret(Ret::Code::Cancel);
    m_isCompleted = true;

    muse::ContextInject<muse::audio::IPlayback> playback = { m_iocContext };
    playback()->abortSavingAllSoundTracks();

    //! NOTE The engine settles the saving later, that must not touch what is going on then (e.g. the next write),
    //! so the saving is finished here
    ++m_writeId;

    const Ret ret = make_ret(Ret::Code::Cancel);
    if (m_isSaving) {
        finishSaving(ret);
    } else {
        finish(ret);
    }
}

muse::Progress* AbstractAudioWriter::progress()
{
    return &m_progress;
}

void AbstractAudioWriter::whenReady(const std::function<bool()>& isReady, const std::function<async::Channel<bool>()>& changed,
                                    const std::function<void()>& callback)
{
    if (isReady()) {
        callback();
        return;
    }

    //! NOTE The channel is not captured (only the way to get it), otherwise the callback would hold the channel that holds it,
    //! and it would never be released if the channel doesn't notify (e.g. the writing is aborted)
    changed().onReceive(this, [this, isReady, changed, callback](bool) {
        if (!isReady()) {
            return;
        }

        changed().disconnect(this);
        callback();
    }, Asyncable::Mode::SetReplace);
}

void AbstractAudioWriter::doWriteAsync(INotationPtr notation, io::IODevice& dstDevice, const Options& options,
                                       const Finished& onFinished)
{
    //! NOTE Temporary fix for the context injection
    m_iocContext = notation->iocContext();

    //! NOTE Stored before waiting, so that abort() can complete the writing that has not started yet
    m_onFinished = onFinished;
    const uint64_t writeId = ++m_writeId;

    muse::ContextInject<playback::IPlaybackController> playbackController = { m_iocContext };

    //! NOTE Waiting for the audio system to start if it is not already running,
    //! and then for the playback (tracks and duration), which loads asynchronously:
    //! rendering before it is ready yields 0 tracks and 0 duration ("No audio to export")
    auto start = [this, notation, &dstDevice, options, onFinished, writeId]() {
        if (writeId != m_writeId) {
            return;
        }

        muse::ContextInject<playback::IPlaybackController> controller = { m_iocContext };

        controller()->setNotation(notation);
        controller()->setIsExportingAudio(true);

        SoundTrackFormat actualFormat = soundTrackFormat();

        double leadingSilenceSec = muse::value(options, OptionKey::LEADING_SILENCE_SEC, Val(0.0)).toDouble();
        actualFormat.leadingSilenceDuration = std::isfinite(leadingSilenceSec) ? secs_t(leadingSilenceSec) : secs_t(0.0);

        double trailingSilenceSec = muse::value(options, OptionKey::TRAILING_SILENCE_SEC, Val(0.0)).toDouble();
        actualFormat.trailingSilenceDuration = std::isfinite(trailingSilenceSec) ? secs_t(trailingSilenceSec) : secs_t(0.0);

        const bool waitForCompletion = muse::value(options, OptionKey::WAIT_FOR_COMPLETION, Val(true)).toBool();
        if (!waitForCompletion) {
            m_onFinished = nullptr;
        }

        doWrite(dstDevice, actualFormat, writeId);

        if (!waitForCompletion) {
            onFinished(muse::make_ok());
        }
    };

    //! FontDaw: audio tracks (src/arrangement) are engine tracks of the same sequence, so the
    //! mixdown includes them (a part's export leaves them out, see PlaybackController::updateSoloMuteStates),
    //! and the exported length covers them (PlaybackController::totalPlayTime).
    //! They are added after the instruments: wait until the engine has them all.
    auto startWhenArrangementLoaded = [this, start]() {
        muse::ContextInject<arrangement::IArrangementController> arrangementController = { m_iocContext };
        whenArrangementLoaded(arrangementController.get(), start);
    };

    whenReady([this]() { return startAudioController()->isAudioStarted(); },
              [this]() { return startAudioController()->isAudioStartedChanged(); },
              [this, playbackController, startWhenArrangementLoaded]() {
        whenReady([playbackController]() { return playbackController()->isPlaybackInited(); },
                  [playbackController]() { return playbackController()->playbackInitedChanged(); },
                  startWhenArrangementLoaded);
    });
}

//! FontDaw: calls the function now if there is no arrangement or it is loaded, otherwise when it is
void AbstractAudioWriter::whenArrangementLoaded(const std::shared_ptr<arrangement::IArrangementController>& arrangementController,
                                                const std::function<void()>& callback)
{
    if (!arrangementController || arrangementController->isLoaded()) {
        callback();
        return;
    }

    m_waitingArrangement = arrangementController;
    arrangementController->isLoadedChanged().onNotify(this, [this, callback]() {
        if (!m_waitingArrangement || !m_waitingArrangement->isLoaded()) {
            return;
        }

        m_waitingArrangement->isLoadedChanged().disconnect(this);
        m_waitingArrangement = nullptr;
        callback();
    }, Asyncable::Mode::SetReplace);
}

//! FontDaw: the Ret of a finished export: ok, with the peaks and what the format does with samples above full scale
Ret AbstractAudioWriter::successRet(const SoundTrackFormat& format, const std::vector<float>& peaks)
{
    Ret ret = muse::make_ok();
    ret.setData(EXPORT_PEAKS_KEY, peaks);
    ret.setData(EXPORT_KEEPS_OVER_FULL_SCALE_KEY, keepsOverFullScale(format));
    ret.setData(EXPORT_IS_LOSSY_KEY, isLossyFromFloat(format));
    return ret;
}

void AbstractAudioWriter::finish(const Ret& ret)
{
    Finished onFinished = std::move(m_onFinished);
    m_onFinished = nullptr;

    if (onFinished) {
        onFinished(ret);
    }
}

void AbstractAudioWriter::finishSaving(const Ret& ret)
{
    muse::ContextInject<playback::IPlaybackController> playbackController = { m_iocContext };
    playbackController()->setIsExportingAudio(false);
    playbackController()->setNotation(m_notationForRestore);

    muse::ContextInject<muse::audio::IPlayback> playback = { m_iocContext };
    playback()->saveSoundTrackProgressChanged().disconnect(this);

    m_isSaving = false;
    m_progress.finish(ret);

    finish(ret);
}

void AbstractAudioWriter::doWrite(io::IODevice& dstDevice, const SoundTrackFormat& format, uint64_t writeId)
{
    muse::ContextInject<muse::audio::IPlayback> playbackInj = { m_iocContext };

    const std::string processingOnlineSoundsMsg = trc("iex_audio", "Processing online sounds…");

    muse::ContextInject<project::IProjectSession> projectSession = { m_iocContext };
    m_notationForRestore = projectSession()->currentNotation();

    auto sendProgress = [this, processingOnlineSoundsMsg](int64_t current, int64_t total, SaveSoundTrackStage stage) {
        switch (stage) {
        case SaveSoundTrackStage::ProcessingOnlineSounds:
            m_progress.progress(current, total, processingOnlineSoundsMsg);
            break;
        case SaveSoundTrackStage::WritingSoundTrack:
        case SaveSoundTrackStage::Unknown:
            m_progress.progress(current, total);
            break;
        case SaveSoundTrackStage::LoadingEffects:
        case SaveSoundTrackStage::WritingSoundTrackFile:
            // multi-file export only
            break;
        }
    };

    m_isSaving = true;
    m_progress.start();

    auto playback = playbackInj();

    playback->saveSoundTrackProgressChanged()
    .onReceive(this, [this, writeId, sendProgress](int64_t current, int64_t total, SaveSoundTrackStage stage) {
        if (writeId != m_writeId) {
            return;
        }

        sendProgress(current, total, stage);
    });

    playback->saveSoundTrack(format, dstDevice)
    .onResolve(this, [this, writeId, format](const SoundTrackResult& result) {
        if (writeId != m_writeId) {
            return;
        }

        LOGI() << "Successfully saved sound track";

        //! FontDaw: the result carries the peaks (successRet)
        finishSaving(successRet(format, result.peaks));
    })
    .onReject(this, [this, writeId](int errorCode, const std::string& msg) {
        if (writeId != m_writeId) {
            return;
        }

        finishSaving(make_ret(errorCode, msg));
    });
}

bool AbstractAudioWriter::supportsBatchPartExport() const
{
    //! NOTE "Multi-stem render" in the export dialog; off means one export per part, one after another
    return configuration()->multiStemRender();
}

Ret AbstractAudioWriter::writeParts(INotationPtr masterNotation, const PartExportTargetList& targets, const Options& options)
{
    IF_ASSERT_FAILED(masterNotation) {
        return Ret(Ret::Code::InternalError);
    }

    //! NOTE Temporary fix for the context injection
    m_iocContext = masterNotation->iocContext();

    muse::ContextInject<playback::IPlaybackController> playbackController = { m_iocContext };

    //! NOTE Waiting for the audio system to start if it is not already running
    while (!startAudioController()->isAudioStarted()) {
        application()->processEvents();
        QThread::yieldCurrentThread();
    }

    m_isCompleted = false;
    m_writeRet = muse::Ret();

    playbackController()->setNotation(masterNotation);
    playbackController()->setIsExportingAudio(true);

    //! NOTE Playback (tracks, instrumentTrackIdMap and duration) loads asynchronously for the
    //! notation that was just set; wait for it before mapping the requested parts to tracks.
    //! isPlaybackInited() comes first; the tracks (and so instrumentTrackIdMap) only arrive with isLoaded(),
    //! e.g. for a score that was opened just before the export, as in the command-line converter.
    while (!playbackController()->isPlaybackInited() || !playbackController()->isLoaded()) {
        application()->processEvents();
        QThread::yieldCurrentThread();
    }

    //! FontDaw: the audio tracks are added after the instruments; wait until the engine has them all
    muse::ContextInject<arrangement::IArrangementController> arrangementController = { m_iocContext };
    while (arrangementController() && !arrangementController()->isLoaded()) {
        application()->processEvents();
        QThread::yieldCurrentThread();
    }

    const playback::IPlaybackController::InstrumentTrackIdMap& instrumentTrackIdMap = playbackController()->instrumentTrackIdMap();

    std::vector<muse::audio::SoundTrackTarget> engineTargets;
    engineTargets.reserve(targets.size());
    m_partsProgress.clear();
    std::vector<size_t> givenIndexes; // FontDaw: the index in `targets` of each engine target
    givenIndexes.reserve(targets.size());

    //! NOTE One engine target (one output file) per part, containing all of the part's tracks
    //! (a part has several when it has instrument changes)
    for (size_t targetIndex = 0; targetIndex < targets.size(); ++targetIndex) {
        const PartExportTarget& target = targets[targetIndex];
        IF_ASSERT_FAILED(target.notation && target.device) {
            continue;
        }

        muse::audio::SoundTrackTarget engineTarget;
        engineTarget.dstDevice = target.device;

        for (const mu::engraving::Part* part : target.notation->parts()->partList()) {
            for (const mu::engraving::InstrumentTrackId& instrumentTrackId : part->instrumentTrackIdList()) {
                auto it = instrumentTrackIdMap.find(instrumentTrackId);
                if (it == instrumentTrackIdMap.cend()) {
                    continue;
                }

                if (!muse::contains(engineTarget.trackIds, it->second)) {
                    engineTarget.trackIds.push_back(it->second);
                }
            }
        }

        //! FontDaw: audio tracks belong to the full score only (no part), as in the per-part export
        if (arrangementController() && target.notation == masterNotation) {
            for (const arrangement::IArrangementController::AudioTrack& audioTrack : arrangementController()->audioTracks()) {
                if (audioTrack.engineTrackId >= 0 && !muse::contains(engineTarget.trackIds, audioTrack.engineTrackId)) {
                    engineTarget.trackIds.push_back(audioTrack.engineTrackId);
                }
            }
        }

        if (engineTarget.trackIds.empty()) {
            LOGE() << "Could not find a mixer track for part: " << target.notation->name();
            continue;
        }

        engineTargets.push_back(std::move(engineTarget));
        m_partsProgress.push_back(target.progress);
        givenIndexes.push_back(targetIndex);
    }

    if (engineTargets.empty()) {
        //! NOTE Switch playback back to the notation the user has open, as doWriteParts() does after an export
        muse::ContextInject<project::IProjectSession> projectSession = { m_iocContext };
        playbackController()->setIsExportingAudio(false);
        playbackController()->setNotation(projectSession()->currentNotation());
        return make_ret(Err::NoAudioToExport);
    }

    SoundTrackFormat actualFormat = soundTrackFormat();

    double leadingSilenceSec = muse::value(options, OptionKey::LEADING_SILENCE_SEC, Val(0.0)).toDouble();
    actualFormat.leadingSilenceDuration = std::isfinite(leadingSilenceSec) ? secs_t(leadingSilenceSec) : secs_t(0.0);

    double trailingSilenceSec = muse::value(options, OptionKey::TRAILING_SILENCE_SEC, Val(0.0)).toDouble();
    actualFormat.trailingSilenceDuration = std::isfinite(trailingSilenceSec) ? secs_t(trailingSilenceSec) : secs_t(0.0);

    doWriteParts(engineTargets, givenIndexes, targets.size(), actualFormat);

    const bool waitForCompletion = muse::value(options, OptionKey::WAIT_FOR_COMPLETION, Val(true)).toBool();
    if (waitForCompletion) {
        while (!m_isCompleted) {
            application()->processEvents();
            QThread::yieldCurrentThread();
        }
    }

    return m_writeRet;
}

void AbstractAudioWriter::doWriteParts(const std::vector<muse::audio::SoundTrackTarget>& engineTargets,
                                       const std::vector<size_t>& givenIndexes, size_t givenTargetCount,
                                       const SoundTrackFormat& format)
{
    muse::ContextInject<muse::audio::IPlayback> playbackInj = { m_iocContext };

    const std::string processingOnlineSoundsMsg = trc("iex_audio", "Processing online sounds…");
    const std::string loadingEffectsMsg = trc("iex_audio", "Loading effects…");

    muse::ContextInject<project::IProjectSession> projectSession = { m_iocContext };
    m_notationForRestore = projectSession()->currentNotation();

    auto restorePlaybackState = [this]() {
        muse::ContextInject<playback::IPlaybackController> playbackController = { m_iocContext };
        playbackController()->setIsExportingAudio(false);
        playbackController()->setNotation(m_notationForRestore);
    };

    auto sendProgress = [this, processingOnlineSoundsMsg, loadingEffectsMsg](int64_t current, int64_t total, SaveSoundTrackStage stage) {
        switch (stage) {
        case SaveSoundTrackStage::ProcessingOnlineSounds:
            m_progress.progress(current, total, processingOnlineSoundsMsg);
            break;
        case SaveSoundTrackStage::LoadingEffects:
            m_progress.progress(0, 100, loadingEffectsMsg);
            break;
        case SaveSoundTrackStage::WritingSoundTrackFile:
            //! NOTE current = percent, total = file index
            if (total >= 0 && static_cast<size_t>(total) < m_partsProgress.size()) {
                m_partsProgress.at(static_cast<size_t>(total)).progress(current, 100);
            }
            break;
        case SaveSoundTrackStage::WritingSoundTrack:
        case SaveSoundTrackStage::Unknown:
            m_progress.progress(current, total);
            break;
        }
    };

    m_progress.start();

    auto playback = playbackInj();

    playback->saveSoundTrackProgressChanged()
    .onReceive(this, [sendProgress](int64_t current, int64_t total, SaveSoundTrackStage stage) {
        sendProgress(current, total, stage);
    });

    SoundTracksExportOptions exportOptions;
    exportOptions.idleUntilFirstNote = configuration()->idleUntilFirstNote();

    playback->saveSoundTracks(format, engineTargets, exportOptions)
    .onResolve(this, [this, playback, restorePlaybackState, format, givenIndexes, givenTargetCount](const SoundTrackResult& result) {
        LOGI() << "Successfully saved sound tracks";

        restorePlaybackState();

        //! FontDaw: one peak per given target, in the given order; -1 for the targets that were skipped
        const std::vector<float> peaks = peaksForTargets(result.peaks, givenIndexes, givenTargetCount);

        m_writeRet = successRet(format, peaks);
        m_isCompleted = true;
        m_progress.finish(muse::make_ok());
        playback->saveSoundTrackProgressChanged().disconnect(this);    })
    .onReject(this, [this, playback, restorePlaybackState](int errorCode, const std::string& msg) {
        restorePlaybackState();

        m_writeRet = Ret(errorCode, msg);
        m_isCompleted = true;
        m_progress.finish(make_ret(errorCode, msg));
        playback->saveSoundTrackProgressChanged().disconnect(this);
    });
}

INotationWriter::UnitType AbstractAudioWriter::unitTypeFromOptions(const Options& options) const
{
    std::vector<UnitType> supported = supportedUnitTypes();
    IF_ASSERT_FAILED(!supported.empty()) {
        return UnitType::PER_PART;
    }

    UnitType defaultUnitType = supported.front();
    UnitType unitType = muse::value(options, OptionKey::UNIT_TYPE, Val(defaultUnitType)).toEnum<UnitType>();
    if (!supportsUnitType(unitType)) {
        return defaultUnitType;
    }

    return unitType;
}
