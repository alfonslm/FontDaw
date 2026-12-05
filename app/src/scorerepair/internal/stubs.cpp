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

// The skeleton's bodies. Each function says which PR fills it (README.md, "PR order"); until then
// it does nothing and reports NotImplemented. Nothing calls them in the app yet.

#include "backupcopy.h"

using namespace muse;
using namespace mu::scorerepair;

static Ret notYet()
{
    return make_ret(Ret::Code::NotImplemented);
}

// --- PR c: backup copy and the temporary bar copy -------------------------------------------

io::path_t BackupCopy::pathFor(const io::path_t& scorePath, const String& dateTime)
{
    // TODO(FontDaw FD-240 c)
    (void)dateTime;
    return scorePath;
}

RetVal<io::path_t> BackupCopy::make(io::IFileSystem*, const io::path_t&, const io::path_t&)
{
    // TODO(FontDaw FD-240 c)
    return RetVal<io::path_t>::make_ret(notYet());
}
