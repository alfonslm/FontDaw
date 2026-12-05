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

#include <gtest/gtest.h>

#include <cerrno>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <QTemporaryDir>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include "project/internal/safefilereplace.h"

using namespace mu::project;

// FontDaw (FD-213): replacing a file in one step
namespace {
void writeFile(const std::filesystem::path& path, const std::string& content)
{
    std::ofstream out(path, std::ios::binary);
    out << content;
}

std::string readFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

muse::io::path_t toPath(const std::filesystem::path& p)
{
    return muse::io::path_t(p.string());
}
}

TEST(Project_SafeFileReplaceTests, ReplacesAnExistingFile)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const std::filesystem::path root = dir.path().toStdString();
    writeFile(root / "target", "old");
    writeFile(root / "target_saving", "new");

    EXPECT_TRUE(replaceFileAtomically(toPath(root / "target_saving"), toPath(root / "target")));
    EXPECT_EQ(readFile(root / "target"), "new");
    EXPECT_FALSE(std::filesystem::exists(root / "target_saving"));
}

TEST(Project_SafeFileReplaceTests, WorksWhenTheTargetDoesNotExistYet)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const std::filesystem::path root = dir.path().toStdString();
    writeFile(root / "target_saving", "new");

    EXPECT_TRUE(replaceFileAtomically(toPath(root / "target_saving"), toPath(root / "target")));
    EXPECT_EQ(readFile(root / "target"), "new");
    EXPECT_FALSE(std::filesystem::exists(root / "target_saving"));
}

TEST(Project_SafeFileReplaceTests, AMissingReplacementFailsAndKeepsTheTarget)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const std::filesystem::path root = dir.path().toStdString();
    writeFile(root / "target", "old");

    EXPECT_FALSE(replaceFileAtomically(toPath(root / "target_saving"), toPath(root / "target")));
    EXPECT_EQ(readFile(root / "target"), "old");
}

TEST(Project_SafeFileReplaceTests, AFailingRenameLeavesTheReplacementInPlace)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const std::filesystem::path root = dir.path().toStdString();
    std::filesystem::create_directory(root / "target");
    writeFile(root / "target" / "inner", "keep");
    writeFile(root / "target_saving", "new");

    EXPECT_FALSE(replaceFileAtomically(toPath(root / "target_saving"), toPath(root / "target")));
    EXPECT_TRUE(std::filesystem::exists(root / "target_saving"));
    EXPECT_EQ(readFile(root / "target_saving"), "new");
    EXPECT_EQ(readFile(root / "target" / "inner"), "keep");
}

TEST(Project_SafeFileReplaceTests, FlushingAnExistingFileWorks)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const std::filesystem::path root = dir.path().toStdString();
    writeFile(root / "file", "data");

    EXPECT_TRUE(flushFileToDisk(toPath(root / "file")));
}

TEST(Project_SafeFileReplaceTests, FlushingAMissingFileFails)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const std::filesystem::path root = dir.path().toStdString();

    EXPECT_FALSE(flushFileToDisk(toPath(root / "missing")));
}

// FontDaw (FD-213): volumes that refuse a flush must not make every save fail; real IO errors still do
TEST(Project_SafeFileReplaceTests, TheFlushErrorsOfUnsupportingVolumesAreRecognised)
{
#ifndef Q_OS_WIN
    EXPECT_TRUE(isFlushNotSupportedError(EINVAL));
    EXPECT_TRUE(isFlushNotSupportedError(ENOTSUP));
#ifdef EOPNOTSUPP
    EXPECT_TRUE(isFlushNotSupportedError(EOPNOTSUPP));
#endif
    EXPECT_FALSE(isFlushNotSupportedError(EIO));
    EXPECT_FALSE(isFlushNotSupportedError(ENOSPC));
    EXPECT_FALSE(isFlushNotSupportedError(EACCES));
#else
    EXPECT_TRUE(isFlushNotSupportedError(ERROR_INVALID_FUNCTION));
    EXPECT_TRUE(isFlushNotSupportedError(ERROR_NOT_SUPPORTED));
    EXPECT_FALSE(isFlushNotSupportedError(ERROR_DISK_FULL));
    EXPECT_FALSE(isFlushNotSupportedError(ERROR_ACCESS_DENIED));
#endif
}
