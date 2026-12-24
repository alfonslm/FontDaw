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

#include <algorithm>
#include <string>
#include <vector>

#include "global/configreader.h"
#include "global/types/val.h"

#include "shortcuts_v2/internal/fontdawpresets.h"

using namespace muse;

// FD-179: the layouts listed in the real src/app/configs/shortcuts.cfg. The file is read from the
// source tree (FONTDAW_SHORTCUTS_CFG), as the app's Qt resource :/configs/shortcuts.cfg is not
// linked into the test.
namespace {
Config readCfg()
{
    return ConfigReader::read(io::path_t(FONTDAW_SHORTCUTS_CFG));
}
}

TEST(AppShell_FontDawShortcutsCfgTests, Presets_AreTheTwoLayouts_ParsedByTheA2Parser)
{
    const Config cfg = readCfg();
    const ValList entries = cfg.value("command_shortcuts_presets").toList();
    ASSERT_FALSE(entries.empty());

    const std::vector<shortcuts::PresetInfo> infos = shortcuts::fontdaw::parseBuiltInPresets(entries);

    std::vector<std::string> ids;
    for (const shortcuts::PresetInfo& info : infos) {
        ids.push_back(info.id);
    }
    std::sort(ids.begin(), ids.end());
    EXPECT_EQ(ids, (std::vector<std::string> { "shortcuts_azerty", "shortcuts_musescore47" }));

    const std::string defaultPreset = cfg.value("fontdaw_default_preset").toString();
    EXPECT_NE(std::find(ids.begin(), ids.end(), defaultPreset), ids.end());

    auto it = std::find_if(infos.begin(), infos.end(), [](const shortcuts::PresetInfo& i) {
        return i.id == "shortcuts_musescore47";
    });
    ASSERT_NE(it, infos.end());
    EXPECT_EQ(it->title.str.toStdString(), "MuseScore 4.7");
}

// Why the parser is needed: the MuseScore 4.7 entry is an object, not a plain id string, so reading
// the list with toString() on each entry (upstream's form) would not give its id.
TEST(AppShell_FontDawShortcutsCfgTests, MuseScore47Entry_IsAnObject)
{
    const ValList entries = readCfg().value("command_shortcuts_presets").toList();
    ASSERT_FALSE(entries.empty());
    EXPECT_EQ(entries.front().type(), Val::Type::Map);
    EXPECT_NE(entries.front().toString(), "shortcuts_musescore47");
}
