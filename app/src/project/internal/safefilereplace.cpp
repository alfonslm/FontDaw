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

#include "safefilereplace.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>

#include <QDir>
#include <QFileInfo>

#include "global/io/ioretcodes.h"
#include "global/log.h"

#ifdef Q_OS_WIN
#include <chrono>
#include <thread>

#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace muse;

namespace mu::project {
bool isFlushNotSupportedError(int error)
{
#ifndef Q_OS_WIN
    if (error == EINVAL) {
        return true;
    }
#ifdef ENOTSUP
    if (error == ENOTSUP) {
        return true;
    }
#endif
#ifdef EOPNOTSUPP
    if (error == EOPNOTSUPP) {
        return true;
    }
#endif
    return false;
#else
    return error == ERROR_INVALID_FUNCTION || error == ERROR_NOT_SUPPORTED;
#endif
}

Ret flushFileToDisk(const io::path_t& path)
{
#ifndef Q_OS_WIN
    const int fd = ::open(path.toStdString().c_str(), O_RDONLY);
    if (fd < 0) {
        Ret ret = make_ret(io::Err::FSWriteError);
        ret.setText(std::strerror(errno));
        return ret;
    }

    bool ok = false;
    int err = 0;
#ifdef Q_OS_MACOS
    // F_FULLFSYNC reaches the drive's permanent storage; some file systems (network shares) don't support it
    ok = ::fcntl(fd, F_FULLFSYNC) == 0;
#endif
    if (!ok) {
        ok = ::fsync(fd) == 0;
        err = errno;
    }
    ::close(fd);

    if (!ok && isFlushNotSupportedError(err)) {
        LOGW() << "flush not supported on this volume, continuing: " << path << ": " << std::strerror(err);
        return make_ok();
    }

    if (!ok) {
        Ret ret = make_ret(io::Err::FSWriteError);
        ret.setText(std::strerror(err));
        return ret;
    }
    return make_ok();
#else
    const std::wstring wpath = QDir::toNativeSeparators(path.toQString()).toStdWString();
    HANDLE h = CreateFileW(wpath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        Ret ret = make_ret(io::Err::FSWriteError);
        ret.setText("error code " + std::to_string(GetLastError()));
        return ret;
    }

    const bool ok = FlushFileBuffers(h) != 0;
    const DWORD error = ok ? 0 : GetLastError();
    CloseHandle(h);

    if (!ok && isFlushNotSupportedError(static_cast<int>(error))) {
        LOGW() << "flush not supported on this volume, continuing: " << path << ": error code " << error;
        return make_ok();
    }

    if (!ok) {
        Ret ret = make_ret(io::Err::FSWriteError);
        ret.setText("error code " + std::to_string(error));
        return ret;
    }
    return make_ok();
#endif
}

Ret replaceFileAtomically(const io::path_t& replacement, const io::path_t& target)
{
    if (!QFileInfo::exists(replacement.toQString())) {
        return make_ret(io::Err::FSNotExist);
    }

    // Data first, then the rename: otherwise a crash or power loss can leave a renamed but empty file
    const Ret flushed = flushFileToDisk(replacement);
    if (!flushed) {
        return flushed;
    }

#ifndef Q_OS_WIN
    if (::rename(replacement.toStdString().c_str(), target.toStdString().c_str()) != 0) {
        Ret ret = make_ret(io::Err::FSMoveErrors);
        ret.setText(std::strerror(errno));
        return ret;
    }

    // Make the rename itself durable. It has already happened, so a failure is only logged.
    const std::string folder = QFileInfo(target.toQString()).absolutePath().toStdString();
    const int dirFd = ::open(folder.c_str(), O_RDONLY);
    if (dirFd < 0) {
        LOGW() << "save: cannot open folder " << folder << " to sync it: " << std::strerror(errno);
    } else {
        if (::fsync(dirFd) != 0) {
            LOGW() << "save: cannot sync folder " << folder << ": " << std::strerror(errno);
        }
        ::close(dirFd);
    }
    return make_ok();
#else
    const std::wstring src = QDir::toNativeSeparators(replacement.toQString()).toStdWString();
    const std::wstring dst = QDir::toNativeSeparators(target.toQString()).toStdWString();

    static const int delaysMs[] = { 10, 20, 40, 80, 160, 320, 500, 500, 500 };
    size_t attempt = 0;
    DWORD error = 0;
    while (true) {
        if (MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return make_ok();
        }

        error = GetLastError();
        const bool retry = error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION
                           || error == ERROR_LOCK_VIOLATION || error == ERROR_USER_MAPPED_FILE;
        if (!retry || attempt >= sizeof(delaysMs) / sizeof(delaysMs[0])) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(delaysMs[attempt++]));
    }

    std::string text = "error code " + std::to_string(error);
    wchar_t* buffer = nullptr;
    const DWORD len = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                     nullptr, error, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    if (buffer) {
        if (len > 0) {
            text = QString::fromWCharArray(buffer, static_cast<int>(len)).trimmed().toStdString();
        }
        LocalFree(buffer);
    }

    Ret ret = make_ret(io::Err::FSMoveErrors);
    ret.setText(text);
    return ret;
#endif
}
}
