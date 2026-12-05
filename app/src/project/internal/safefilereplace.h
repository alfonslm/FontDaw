/*
 * SPDX-License-Identifier: GPL-3.0-only
 * FontDaw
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

#include "global/io/path.h"
#include "global/types/ret.h"

namespace mu::project {
//! FontDaw (FD-213): replaces `target` with `replacement` in one step. Afterwards the target is
//! either the old file or the new one, never missing or half-written. `replacement` must be on the
//! same volume (write it next to the target). On success `replacement` no longer exists.
//! The data of `replacement` is flushed to permanent storage before the rename (F_FULLFSYNC on
//! macOS), and the target's folder after it (POSIX); if the flush fails, nothing is renamed and an
//! error is returned. On Windows, the rename is retried for a short while (about 2 s in total) when another program
//! (a virus scanner, the search indexer, a sync client) holds the target open.

//! FontDaw (FD-213): forces the data of an existing file to permanent storage (macOS: F_FULLFSYNC,
//! falling back to fsync where unsupported; other POSIX: fsync; Windows: FlushFileBuffers).
//! Returns io::Err::FSWriteError with the system's text on failure.
//! Some network and FUSE volumes refuse a flush itself; that is logged and treated as done (the data
//! was written, only the guarantee is missing). Other errors (EIO, ENOSPC, ...) are still errors.
muse::Ret flushFileToDisk(const muse::io::path_t& path);

//! FontDaw (FD-213): true when `error` (errno on POSIX, GetLastError() on Windows) means "this volume
//! cannot flush a file" and not "the data could not be written".
bool isFlushNotSupportedError(int error);

muse::Ret replaceFileAtomically(const muse::io::path_t& replacement, const muse::io::path_t& target);
}
