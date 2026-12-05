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

#include "global/types/retval.h"
#include "global/io/path.h"
#include "global/io/ifilesystem.h"

namespace mu::scorerepair {
//! The copy saved before the first repair (design README, "Backup copy"): the file on disk, byte
//! for byte, as it was opened, next to it as "<name> (before repair).<suffix>". Not saved through
//! the app, so making it cannot hit a save problem. MuseScore's own backup (.mscbackup/.<name>~) is
//! not used: the next save overwrites it.
//!
//! TODO(FontDaw FD-240 c, must 9): the cases where "the file on disk as it was opened" is not one
//! plain .mscz, each with a test or a stated refusal, decided before c:
//! - **restored from autosave:** the score in memory is the autosave, not the file on disk; copy the
//!   autosave file (or save a copy of the restored state) and say which it is;
//! - **imported files** (MusicXML, MIDI, Guitar Pro, …): keep their own suffix; the copy is of the
//!   imported file, which is what "as it was opened" means there;
//! - **folder-format projects** (.mscx in a folder with its own files): not one file; copy the
//!   folder, or refuse with the reason;
//! - **cloud-cache paths:** a cloud score's local file lives in a cache folder, where a copy is
//!   neither expected nor found; put the copy where the user will find it (the scores folder) and
//!   show its path.
class BackupCopy
{
public:
    //! "<name> (before repair).mscz"; with a date and time when an earlier, different copy exists
    //! ("<name> (before repair 2026-12-02 14.30).mscz"). An earlier copy is never overwritten.
    static muse::io::path_t pathFor(const muse::io::path_t& scorePath, const muse::String& dateTime = muse::String());

    //! Makes the copy, or finds an identical one and keeps it. On failure the wizard does not
    //! start and says why (panel 1b: Choose another folder… / Cancel).
    static muse::RetVal<muse::io::path_t> make(muse::io::IFileSystem* fs, const muse::io::path_t& scorePath,
                                                const muse::io::path_t& targetDir = muse::io::path_t());
};
}
