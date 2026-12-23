// SPDX-License-Identifier: GPL-3.0-only
//
// FontDaw
// The notation-first DAW
//
// Copyright (C) 2026 FontDaw contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 3 as
// published by the Free Software Foundation.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

// DRAFT - NOT BUILT YET (0.1.3 step 1 on; docs/fontdaw/design/fsharp-rewrite/04-threading.md).
// The exports of include/fdlayout.h, written as
//     [<UnmanagedCallersOnly(EntryPoint = "fdl_abi_version")>]
//     let abiVersion () : int32 = 1
// one per function of the header, in the step the header names. Every export:
// - takes and returns blittable types only (no bool: int32 0/1);
// - wraps its body in try/with, stores the message for fdl_last_error and returns an fdl_status;
//   no exception ever leaves an export;
// - copies its input out of the caller's buffer before returning, and keeps results only in its
//   own tables (fdl_result_id), so C++ owns every byte it passed in;
// - is called on the C++ layout thread only, start-up and log included (10-architecture.md,
//   departure D2); nothing here starts a thread, uses
//   the thread pool, a Timer or a Task (step 1 adds a build check), and nothing calls back into C++;
// - no type has a finalizer (the runtime's finalizer thread must have nothing to run).
// Models (fdl_model_id) live in a plain table: with one calling thread it needs no lock.

module FontDaw.Layout.Interop
