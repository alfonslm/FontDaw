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

#include "scorerepaircommandsregister.h"

#include "../scorerepaircommands.h"

using namespace muse;
using namespace muse::rcommand;
using namespace mu::scorerepair;

static const std::vector<CommandInfo> s_scoreRepairCommandInfos = {
    CommandInfo{
        CHECK_SCORE_COMMAND,
        TranslatableString("scorerepair", "Check score…"),
        TranslatableString("scorerepair", "Look for things FontDaw can put right in this score, and repair them one by one"),
        InputSchema(),
        Decoration()
    },
};

std::string ScoreRepairCommandsRegister::moduleName() const
{
    return "scorerepair";
}

const std::vector<Command>& ScoreRepairCommandsRegister::commandList() const
{
    static std::vector<Command> commands;
    if (commands.empty()) {
        commands.reserve(s_scoreRepairCommandInfos.size());
        for (const auto& info : s_scoreRepairCommandInfos) {
            commands.push_back(info.command);
        }
    }
    return commands;
}

const std::vector<CommandInfo>& ScoreRepairCommandsRegister::commandInfoList() const
{
    return s_scoreRepairCommandInfos;
}
