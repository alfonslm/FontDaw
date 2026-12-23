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

#pragma once

#include <deque>

#include <QObject>

#include "modularity/ioc.h"

#include "iexportprojectscenario.h"
#include "iprojectconfiguration.h"
#include "interactive/iinteractive.h"
#include "interactive/iplatforminteractive.h"
#include "inotationwritersregister.h"
#include "importexport/imagesexport/iimagesexportconfiguration.h"
#include "project/iprojectsession.h"
#include "io/ifilesystem.h"
#include "async/asyncable.h"
#include "notation/types/viewmode.h"
#include "importexport/audioexport/iaudioexportconfiguration.h"
#include "exportclipwarning.h"

namespace mu::project {
class ExportProjectScenario : public IExportProjectScenario, public muse::async::Asyncable, public muse::Contextable
{
public:
    muse::GlobalInject<muse::io::IFileSystem> fileSystem;
    muse::GlobalInject<IProjectConfiguration> configuration;
    muse::GlobalInject<iex::imagesexport::IImagesExportConfiguration> imagesExportConfiguration;
    muse::GlobalInject<INotationWritersRegister> writers;
    muse::GlobalInject<iex::audioexport::IAudioExportConfiguration> audioExportConfiguration; //! FontDaw: the clipping warning setting
    muse::GlobalInject<muse::IPlatformInteractive> platformInteractive;
    muse::ContextInject<muse::IInteractive> interactive = { this };
    muse::ContextInject<project::IProjectSession> context = { this };

    ExportProjectScenario(const muse::modularity::ContextPtr& iocCtx)
        : muse::Contextable(iocCtx)
    {
    }

    std::vector<INotationWriter::UnitType> supportedUnitTypes(const ExportType& exportType) const override;

    muse::async::Promise<muse::io::path_t> askExportPath(const notation::INotationPtrList& notations, const ExportType& exportType,
                                                         INotationWriter::UnitType unitType = INotationWriter::UnitType::PER_PART,
                                                         muse::io::path_t defaultDirPath = "", bool withMidiTempoMap = false) const override;

    muse::async::Promise<muse::Ret> exportScores(notation::INotationPtrList notations, const muse::io::path_t destinationPath,
                                                 INotationWriter::UnitType unitType = INotationWriter::UnitType::PER_PART,
                                                 bool openDestinationFolderOnExport = false,
                                                 bool askAboutClipping = false,
                                                 bool withMidiTempoMap = false) const override;

    muse::async::Channel<muse::io::path_t> fileExported() const override;

    const ExportInfo& exportInfo() const override;
    void setExportInfo(const ExportInfo& exportInfo) override;

    //! NOTE See IExportProjectScenario::exportProgress()
    muse::Progress exportProgress() const override;
    //! NOTE See IExportProjectScenario::exportFilesProgress()
    const ExportFilesProgress& exportFilesProgress() const override;

private:
    enum class FileConflictPolicy {
        Undefined,
        SkipAll,
        ReplaceAll
    };

    struct ExportFile {
        muse::io::path_t path;
        notation::INotationPtrList notations; // one notation, or a list of them if it is multi-part
        bool isMultiPart = false;
        INotationWriter::Options options;
    };

    struct ExportState;
    using ExportStatePtr = std::shared_ptr<ExportState>;

    /// When the user is trying to export a part that is a "potential excerpt", the corresponding score
    /// is not initialized yet, so we can't be certain about the page count. We should not initialize
    /// these scores either, until the user really starts the export, because initializing these scores
    /// means making changes to the file, which can't be done without the user's consent.
    bool guessIsCreatingOnlyOneFile(const notation::INotationPtrList& notations, INotationWriter::UnitType unitType,
                                    bool withMidiTempoMap = false) const;

    bool isMainNotation(notation::INotationPtr notation) const;
    notation::IMasterNotationPtr masterNotation() const;

    muse::io::path_t completeExportPath(const muse::io::path_t& basePath, notation::INotationPtr notation, bool isMain,
                                        bool isExportingOnlyOneScore, int pageIndex = -1) const;

    std::vector<ExportFile> makeExportFiles(const notation::INotationPtrList& notations, const muse::io::path_t& destinationPath,
                                            INotationWriter::UnitType unitType, bool isCreatingOnlyOneFile,
                                            bool withMidiTempoMap = false) const;

    void startNextExportLater() const;
    void startExport(const notation::INotationPtrList& notations, const muse::io::path_t& destinationPath,
                     INotationWriter::UnitType unitType, bool openDestinationFolderOnExport, bool askAboutClipping,
                     bool withMidiTempoMap,
                     const muse::async::Promise<muse::Ret>::Resolve& resolve) const;

    void exportNextFiles(const ExportStatePtr& state) const;
    void finishExport(const ExportStatePtr& state, const muse::Ret& ret) const;

    void askForReplaceFile(const ExportStatePtr& state) const;
    void askForRetry(const ExportStatePtr& state) const;

    //! NOTE FontDaw: after all the files are written and closed: asks once about the files whose mix is above full scale,
    //! then finishes the export (Cancel removes all the files). Logs only when the export may not ask
    void finishOrAskAboutClipping(const ExportStatePtr& state) const;
    void collectWrittenFiles(const ExportStatePtr& state, const std::vector<muse::io::path_t>& paths, const muse::Ret& ret) const;
    //! NOTE Removes a file, trying again a few times: on Windows remove() may fail right after close()
    bool removeFileWithRetry(const muse::io::path_t& path) const;
    void continueExportLater(const ExportStatePtr& state) const;

    muse::async::Promise<muse::Ret> writeFile(const INotationWriterPtr& writer, const ExportFile& file) const;

    //! Returns true if the export should go on with the next file
    bool onFileWritten(const ExportStatePtr& state, const muse::Ret& ret) const;

    //! NOTE FontDaw: used for writers that support INotationWriter::supportsBatchPartExport(): writes the
    //! confirmed files of the state in a single writer->writeParts() call instead of one write() per notation
    muse::Ret writeBatchPartFiles(const ExportStatePtr& state) const;
    //! NOTE One attempt of exportPartsInOnePass(): opens the files, writes them, and removes them again on failure
    muse::Ret doExportPartsInOnePass(INotationWriterPtr writer, const std::vector<notation::INotationPtr>& notations,
                                     const std::vector<muse::io::path_t>& filePaths, const INotationWriter::Options& options,
                                     bool showFilesProgress) const;

    void showExportProgress(bool isAudioExport) const;

    void openFolder(const muse::io::path_t& path) const;

    std::vector<notation::ViewMode> viewModes(const notation::INotationPtrList& notations) const;
    void setViewModes(const notation::INotationPtrList& notations, const std::vector<notation::ViewMode>& viewModes) const;
    void setViewModes(const notation::INotationPtrList& notations, notation::ViewMode viewMode) const;

    mutable muse::Progress m_exportProgress;
    mutable ExportFilesProgress m_exportFilesProgress;
    mutable muse::async::Channel<muse::io::path_t> m_fileExported;
    ExportInfo m_exportInfo;

    mutable std::deque<std::function<void()> > m_pendingExports;
    mutable bool m_isExporting = false;

    //! NOTE The context of the timers, so that they do not outlive the scenario
    mutable QObject m_timersContext;
};
}
