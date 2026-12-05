/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2025 MuseScore Limited and others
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

#include "../inotationproject.h"

#include "async/asyncable.h"

#include "modularity/ioc.h"
#include "io/ifilesystem.h"
#include "../iprojectconfiguration.h"
#include "inotationreadersregister.h"
#include "inotationwritersregister.h"

#include "engraving/engravingproject.h"
#include "engraving/rendering/iscorerenderer.h"

#include "notation/inotationconfiguration.h"
#include "projectaudiosettings.h"
#include "iprojectmigrator.h"

#include "global/iapplication.h"
#include "global/iglobalconfiguration.h"
#include "project/iprojectsession.h"

#include "arrangement/iarrangement.h"
#include "arrangement/iarrangementcontroller.h"
#include "arrangement/iaudioassetstore.h"

namespace mu::engraving {
class MscReader;
class MscWriter;

namespace write {
class WriteContext;
}
}

namespace mu::project {
class NotationProject : public INotationProject, public muse::Contextable, public muse::async::Asyncable
{
    muse::GlobalInject<muse::io::IFileSystem> fileSystem;
    muse::GlobalInject<muse::IApplication> application; // FontDaw (FD-183): null-checked, absent in some tests
    muse::GlobalInject<IProjectConfiguration> configuration;
    muse::GlobalInject<muse::IGlobalConfiguration> globalConfiguration;
    muse::GlobalInject<notation::INotationConfiguration> notationConfiguration;
    muse::GlobalInject<INotationReadersRegister> readers;
    muse::GlobalInject<INotationWritersRegister> writers;
    muse::GlobalInject<engraving::rendering::IScoreRenderer> renderer;
    muse::ContextInject<project::IProjectSession> projectSession = { this };
    muse::ContextInject<IProjectMigrator> migrator = { this };

    // FontDaw: audio tracks next to the score. All three are absent when the arrangement module is not built.
    muse::ContextInject<arrangement::IArrangement> arrangement = { this };
    muse::ContextInject<arrangement::IAudioAssetStore> audioAssetStore = { this };
    muse::ContextInject<arrangement::IArrangementController> arrangementController = { this };

public:
    NotationProject(const muse::modularity::ContextPtr& iocCtx)
        : muse::Contextable(iocCtx) {}
    ~NotationProject() override;

    static QString scoreDefaultTitle();

    muse::Ret load(const muse::io::path_t& path, const OpenParams& params = {}, const std::string& format = "") override;
    muse::Ret createNew(const ProjectCreateOptions& projectInfo) override;

    muse::io::path_t path() const override;
    void setPath(const muse::io::path_t& path) override;
    muse::async::Notification pathChanged() const override;

    QString displayName() const override;
    muse::async::Notification displayNameChanged() const override;

    bool isCloudProject() const override;
    const CloudProjectInfo& cloudInfo() const override;
    void setCloudInfo(const CloudProjectInfo& info) override;

    const CloudAudioInfo& cloudAudioInfo() const override;
    void setCloudAudioInfo(const CloudAudioInfo& audioInfo) override;

    bool isNewlyCreated() const override;
    void markAsNewlyCreated() override;

    bool isImported() const override;
    bool isSavedByMuseScore() const override; // FontDaw (FD-183)
    muse::String savedByNewerFontDawVersion() const override; // FontDaw (FD-183)

    // FontDaw (FD-183): tells a score saved by MuseScore from one saved by FontDaw.
    // FontDaw writes its own version (0.x) as programVersion; MuseScore writes 3.x, 4.x (and later 5.x).
    // Rule: the major number (text before the first '.') is >= 3 -> MuseScore. An empty programVersion
    // is MuseScore's only if mscVersion < 500 (MuseScore always writes programVersion, and a file in
    // an older format without it is not FontDaw's, which writes format 500). Anything else
    // (major 0-2, unparsable) -> not MuseScore.
    // Revisit this rule before FontDaw reaches version 3.
    static bool isSavedByMuseScore(int mscVersion, const muse::String& programVersion);

    // FontDaw (FD-183): not saved by MuseScore (rule above), programVersion given and higher than appVersion,
    // patch included (a patch release can fix how files are saved), so 0.1.1 is newer than 0.1.0.
    static bool isSavedByNewerFontDaw(int mscVersion, const muse::String& programVersion, const muse::Version& appVersion);

    // FontDaw (FD-183): the marks of the score file at filePath, read from its header only. Used for a
    // recovered autosave, whose own header says "FontDaw" although the original may be MuseScore's.
    // A file that can't be read, or is older than format 4.00 (treated as imported), gets no marks.
    struct OverwriteProtection {
        bool savedByMuseScore = false;
        muse::String newerFontDawVersion;
    };
    static OverwriteProtection readOverwriteProtection(const muse::io::path_t& filePath, const muse::Version& appVersion,
                                                       bool detectNewerFontDaw = true);
    void takeOverwriteProtectionFrom(const muse::io::path_t& originalPath) override;

    void markAsUnsaved() override;

    bool isNeedSave() const override;
    muse::async::Notification needSaveChanged() const override;
    muse::Ret canSave() const override;

    bool needAutoSave() const override;
    void setNeedAutoSave(bool val) override;

    muse::Ret save(
        const muse::io::path_t& path = muse::io::path_t(), SaveMode saveMode = SaveMode::Save, bool createBackup = true) override;
    muse::Ret savePage(const muse::io::path_t& path, const size_t pageNum) override;
    muse::async::Channel<muse::io::path_t, SaveMode> saveComplited() const override;

    muse::Ret writeToDevice(QIODevice* device) override;

    ProjectMeta metaInfo() const override;
    void setMetaInfo(const ProjectMeta& meta, bool undoable = false) override;

    notation::IMasterNotationPtr masterNotation() const override;
    IProjectAudioSettingsPtr audioSettings() const override;

private:
    void setupProject();

    //! FontDaw: the window's arrangement (audio tracks, clips, audio files) belongs to the
    //! project that loaded or created it last; only that project saves and clears it.
    void claimArrangement();
    bool ownsArrangement() const;
    void releaseArrangement();
    muse::Ret readArrangement(const engraving::MscReader& reader);
    muse::Ret writeArrangement(engraving::MscWriter& writer);

    muse::Ret loadTemplate(const ProjectCreateOptions& projectOptions);

    muse::Ret doLoad(const muse::io::path_t& path, const OpenParams& params, const std::string& format);
    muse::Ret doImport(const muse::io::path_t& path, const OpenParams& params);

    muse::Ret saveScore(const muse::io::path_t& path, const std::string& fileSuffix, bool generateBackup = true,
                        bool createThumbnail = true, bool isAutosave = false, const engraving::write::WriteContext* ctx = nullptr);
    //! FontDaw (FD-213): the body of save(); save() turns an exception into an error
    muse::Ret doSaveWithMode(const muse::io::path_t& path, SaveMode saveMode, bool createBackup);
    muse::Ret saveSelectionOnScore(const muse::io::path_t& path = muse::io::path_t());
    muse::Ret exportProject(const muse::io::path_t& path, const std::string& suffix);
    muse::Ret doSave(const muse::io::path_t& path, engraving::MscIoMode ioMode, bool generateBackup = true, bool createThumbnail = true,
                     bool isAutosave = false, const engraving::write::WriteContext* ctx = nullptr);
    muse::Ret makeBackup(muse::io::path_t filePath);
    muse::Ret writeProject(const muse::io::path_t& path, const engraving::write::WriteContext* ctx = nullptr);
    muse::Ret writeProject(engraving::MscWriter& msczWriter, bool createThumbnail = true,
                           const engraving::write::WriteContext* ctx = nullptr);
    muse::Ret checkSavedFileForCorruption(engraving::MscIoMode ioMode, const muse::io::path_t& path, const muse::io::path_t& scoreFileName,
                                         const muse::io::path_t& displayPath); // FontDaw (FD-213): the path named in the texts

    void listenIfNeedSaveChanges();
    void markAsSaved(const muse::io::path_t& path);
    void setNeedSave(bool needSave);

    mu::engraving::EngravingProjectPtr m_engravingProject = nullptr;
    notation::IMasterNotationPtr m_masterNotation = nullptr;
    ProjectAudioSettingsPtr m_projectAudioSettings = nullptr;
    mutable CloudProjectInfo m_cloudInfo;
    mutable CloudAudioInfo m_cloudAudioInfo;

    muse::io::path_t m_path;

    arrangement::WriteOptions m_arrangementWriteOptions; // for the save in progress
    bool m_isSavingCopy = false;
    muse::async::Notification m_pathChanged;
    muse::async::Notification m_displayNameChanged;

    muse::async::Notification m_needSaveChanged;

    muse::async::Channel<muse::io::path_t, SaveMode> m_saved;

    bool m_isNewlyCreated = false; /// true if the file has never been saved yet
    bool m_isImported = false;
    bool m_isSavedByMuseScore = false; // FontDaw (FD-183)
    muse::String m_savedByNewerFontDawVersion; // FontDaw (FD-183)
    bool m_isNeedSave = false;
    bool m_saveReplacedTarget = false; // FontDaw (FD-213): the save in progress has replaced the target (or begun to)
    bool m_needAutoSave = false;
    bool m_hasNonUndoStackChanges = false;
};
}
