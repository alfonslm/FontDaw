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
#ifndef MU_IMPORTEXPORT_ABSTRACTAUDIOWRITER_H
#define MU_IMPORTEXPORT_ABSTRACTAUDIOWRITER_H

#include <functional>

#include "async/asyncable.h"
#include "modularity/ioc.h"
#include "audio/main/iplayback.h"
#include "audio/main/istartaudiocontroller.h"
#include "iaudioexportconfiguration.h"
#include "project/iprojectsession.h"
#include "playback/iplaybackcontroller.h"
#include "global/iapplication.h"

#include "project/inotationwriter.h"

namespace mu::arrangement {
class IArrangementController;
}

namespace mu::iex::audioexport {
class AbstractAudioWriter : public project::INotationWriter, public muse::Contextable, public muse::async::Asyncable
{
public:
    muse::GlobalInject<IAudioExportConfiguration> configuration;
    muse::GlobalInject<muse::IApplication> application;
    muse::GlobalInject<muse::audio::IStartAudioController> startAudioController;

public:
    AbstractAudioWriter(const muse::modularity::ContextPtr& iocCtx)
        : muse::Contextable(iocCtx) {}

    std::vector<UnitType> supportedUnitTypes() const override;
    bool supportsUnitType(UnitType unitType) const override;

    muse::Ret writeSync(notation::INotationPtr notation, muse::io::IODevice& dstDevice, const Options& options = Options()) override;
    muse::async::Promise<muse::Ret> write(notation::INotationPtr notation, muse::io::IODevice& dstDevice,
                                          const Options& options = Options()) override;
    muse::Ret writeListSync(const notation::INotationPtrList& notations, muse::io::IODevice& dstDevice,
                            const Options& options = Options()) override;

    //! NOTE True when "Multi-stem render" is on
    bool supportsBatchPartExport() const override;
    //! NOTE Renders all targets with one IPlayback::saveSoundTracks() call
    muse::Ret writeParts(notation::INotationPtr masterNotation, const PartExportTargetList& targets,
                         const Options& options = Options()) override;

    muse::Progress* progress() override;
    void abort() override;

protected:
    //! NOTE Implemented by each concrete format writer (WAV, MP3, ...), built from the
    //! current export configuration. Shared by write() and FontDaw's writeParts().
    virtual muse::audio::SoundTrackFormat soundTrackFormat() const = 0;

private:
    using Finished = std::function<void (const muse::Ret&)>;

    void doWriteAsync(notation::INotationPtr notation, muse::io::IODevice& dstDevice, const Options& options, const Finished& onFinished);
    void doWrite(muse::io::IODevice& dstDevice, const muse::audio::SoundTrackFormat& format, uint64_t writeId);
    void finishSaving(const muse::Ret& ret);
    void finish(const muse::Ret& ret);

    //! NOTE Calls the function now if the condition is met, otherwise when the channel notifies and the condition is met
    void whenReady(
        const std::function<bool()>& isReady, const std::function<muse::async::Channel<bool>()>& changed,
        const std::function<void()>& callback);

    //! FontDaw: calls the function now if there is no arrangement or it is loaded, otherwise when it is
    void whenArrangementLoaded(const std::shared_ptr<arrangement::IArrangementController>& arrangementController,
                               const std::function<void()>& callback);

    //! NOTE Starts the engine export and forwards its progress, overall and per file
    //! NOTE FontDaw: givenIndexes[i] is the index in the targets given to writeParts() of engineTargets[i]
    void doWriteParts(const std::vector<muse::audio::SoundTrackTarget>& engineTargets, const std::vector<size_t>& givenIndexes,
                      size_t givenTargetCount, const muse::audio::SoundTrackFormat& format);
    static muse::Ret successRet(const muse::audio::SoundTrackFormat& format, const std::vector<float>& peaks);

    UnitType unitTypeFromOptions(const Options& options) const;

    muse::modularity::ContextPtr m_iocContext;
    muse::Progress m_progress;
    Finished m_onFinished;
    std::shared_ptr<arrangement::IArrangementController> m_waitingArrangement; // FontDaw: see whenArrangementLoaded()
    //! NOTE FontDaw: the state of writeParts(), which waits for the engine
    std::vector<muse::Progress> m_partsProgress; // per engine target of writeParts()
    bool m_isCompleted = false;
    muse::Ret m_writeRet;

    notation::INotationPtr m_notationForRestore;

    //! NOTE The id of the current write, the callbacks of a canceled (or replaced) write are ignored
    uint64_t m_writeId = 0;
    bool m_isSaving = false;
};
}

#endif // MU_IMPORTEXPORT_ABSTRACTAUDIOWRITER_H
