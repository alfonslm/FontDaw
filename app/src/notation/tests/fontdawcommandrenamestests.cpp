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

#include <gtest/gtest.h>

#include <iostream>
#include <map>
#include <set>
#include <string>

#include "global/configreader.h"
#include "global/io/file.h"
#include "global/serialization/json.h"

#include "internal/notationcommandsregister.h"

using namespace muse;
using namespace muse::rcommand;
using namespace mu::notation;

// FD-262: shortcuts.cfg "command_renames" (old command URI -> new one) for the 58 notation commands
// that became parametrised (the 30 with a default key, 28 without). Both files are the real ones, read from the source tree
// (FONTDAW_SHORTCUTS_CFG, FONTDAW_SHORTCUTS_JSON); the commands are the notation module's real
// register.
namespace {
std::map<std::string, std::string> readRenames()
{
    std::map<std::string, std::string> renames;
    const Config cfg = ConfigReader::read(io::path_t(FONTDAW_SHORTCUTS_CFG));
    for (const auto& [oldUri, newUri] : cfg.value("command_renames").toMap()) {
        renames[oldUri] = newUri.toString();
    }
    return renames;
}

const CommandInfo* find(const std::vector<CommandInfo>& infos, const std::string& uri)
{
    for (const CommandInfo& info : infos) {
        if (info.command.toString() == uri) {
            return &info;
        }
    }
    return nullptr;
}

// the key file as text: every command URI appears there as "command": "<uri>"
std::string readKeyFile()
{
    ByteArray data;
    EXPECT_TRUE(io::File::readFile(io::path_t(FONTDAW_SHORTCUTS_JSON), data));
    return std::string(data.constChar(), data.size());
}

bool keyFileHas(const std::string& text, const std::string& uri)
{
    return text.find("\"" + uri + "\"") != std::string::npos;
}
}

TEST(Notation_FontDawCommandRenamesTests, Renames_Has58Entries)
{
    EXPECT_EQ(readRenames().size(), 58u);
}

TEST(Notation_FontDawCommandRenamesTests, NewCommands_AreRegisteredWithShortcutAvailability)
{
    const NotationCommandsRegister commandsRegister;
    const std::vector<CommandInfo>& infos = commandsRegister.commandInfoList();

    for (const auto& [oldUri, newUri] : readRenames()) {
        const CommandInfo* info = find(infos, newUri);
        ASSERT_NE(info, nullptr) << newUri << " is not registered";
        EXPECT_TRUE(info->availabilities.testFlag(Availability::Shortcut)) << newUri;
    }
}

TEST(Notation_FontDawCommandRenamesTests, OldCommands_AreGone_ExceptApiOnlyBaseCommands)
{
    const NotationCommandsRegister commandsRegister;
    const std::vector<CommandInfo>& infos = commandsRegister.commandInfoList();

    // still registered, but without Shortcut availability: the API-only base commands of the
    // parametrised ones
    const std::set<std::string> apiOnlyBases = {
        "command://notation/add-hairpin",
        "command://notation/set-visible",
        "command://notation/toggle-autoplace",
    };

    for (const auto& [oldUri, newUri] : readRenames()) {
        const CommandInfo* info = find(infos, oldUri);
        if (apiOnlyBases.count(oldUri)) {
            ASSERT_NE(info, nullptr) << oldUri;
            EXPECT_FALSE(info->availabilities.testFlag(Availability::Shortcut)) << oldUri;
        } else {
            EXPECT_EQ(info, nullptr) << oldUri << " is still registered";
        }
    }
}

TEST(Notation_FontDawCommandRenamesTests, NoNewCommand_IsAlsoAnOldOne)
{
    const std::map<std::string, std::string> renames = readRenames();
    for (const auto& [oldUri, newUri] : renames) {
        EXPECT_EQ(renames.count(newUri), 0u) << newUri;
    }
}

// Only the 30 renamed commands with a default key appear in the key file, under their new names;
// the 28 others have no default key. No old name may remain.
TEST(Notation_FontDawCommandRenamesTests, KeyFile_HasNoOldCommands)
{
    const std::string text = readKeyFile();
    ASSERT_FALSE(text.empty());

    for (const auto& [oldUri, newUri] : readRenames()) {
        EXPECT_FALSE(keyFileHas(text, oldUri)) << oldUri;
    }
}

// The framework's applyRenames compares commands only, not scopes. A target listed in more than
// one scope of the key file (upstream's set-duration/*, also in NOTATION_TAB) would drop a renamed
// row, so the set-duration-*-tab renames are left out (FD-262, FD-256); also because a target with
// no key-file entry gets its default scope, not NOTATION_TAB. Hence every target is listed at most
// once in the key file (0 for commands without a default key), and no two old commands share a
// target.
TEST(Notation_FontDawCommandRenamesTests, Renames_TargetsAtMostOnceAndDistinct)
{
    const std::string text = readKeyFile();
    ASSERT_FALSE(text.empty());

    std::map<std::string, std::string> oldByTarget;
    for (const auto& [oldUri, newUri] : readRenames()) {
        const std::string quoted = "\"" + newUri + "\"";
        size_t count = 0;
        for (size_t pos = text.find(quoted); pos != std::string::npos; pos = text.find(quoted, pos + quoted.size())) {
            ++count;
        }
        EXPECT_LE(count, 1u) << newUri << " must appear at most once in the key file (one scope)";

        const auto [it, inserted] = oldByTarget.emplace(newUri, oldUri);
        EXPECT_TRUE(inserted) << oldUri << " and " << it->second << " share the target " << newUri;
    }
}

// Since framework #31, built-in layout files drop commands that are not registered, with only a
// warning, so an upstream rename would silently take keys out of a layout. Every notation command
// named by a built-in layout must be registered with Shortcut availability. Commands of other
// modules (app, dock, ...) belong to registers this test cannot see; they are skipped.
TEST(Notation_FontDawCommandRenamesTests, BuiltInLayouts_NameOnlyRegisteredCommands)
{
    const NotationCommandsRegister commandsRegister;
    const std::vector<CommandInfo>& infos = commandsRegister.commandInfoList();

    const std::string dataDir = FONTDAW_SHORTCUTS_DATA_DIR;
    const char* files[] = {
        "shortcuts.json", "shortcuts_mac.json", "shortcuts_azerty.json",
        "shortcuts_musescore47.json", "shortcuts_musescore47_mac.json",
    };
    const std::string notationPrefix = "command://notation/";

    for (const char* file : files) {
        ByteArray data;
        ASSERT_TRUE(io::File::readFile(io::path_t(dataDir + "/" + file), data)) << file;

        std::string err;
        const JsonDocument doc = JsonDocument::fromJson(data, &err);
        ASSERT_TRUE(doc.isArray()) << file << ": " << err;

        size_t skipped = 0;
        size_t checked = 0;
        const JsonArray scopes = doc.rootArray();
        for (size_t i = 0; i < scopes.size(); ++i) {
            const JsonArray shortcuts = scopes.at(i).toObject().value("shortcuts").toArray();
            for (size_t j = 0; j < shortcuts.size(); ++j) {
                const std::string uri = shortcuts.at(j).toObject().value("command").toStdString();
                if (uri == "command://none") {
                    continue;
                }
                if (uri.compare(0, notationPrefix.size(), notationPrefix) != 0) {
                    ++skipped;
                    continue;
                }
                ++checked;
                const CommandInfo* info = find(infos, uri);
                ASSERT_NE(info, nullptr) << file << ": " << uri << " is not registered";
                EXPECT_TRUE(info->availabilities.testFlag(Availability::Shortcut)) << file << ": " << uri;
            }
        }
        EXPECT_GT(checked, 0u) << file;
        std::cout << file << ": checked " << checked << " notation commands, skipped " << skipped
                  << " of other modules" << std::endl;
    }
}
