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

#include "scorerepairmodule.h"

#include "modularity/ioc.h"

#include "rcommand/icommandsregister.h"

#include "internal/scorerepaircommandsregister.h"
#include "internal/scorerepaircontroller.h"

using namespace mu::scorerepair;
using namespace muse;
using namespace muse::modularity;

static const std::string mname("scorerepair");

std::string ScoreRepairModule::moduleName() const
{
    return mname;
}

void ScoreRepairModule::resolveImports()
{
    // TODO(FontDaw FD-240 c): register Tools ▸ Check score… once the wizard exists, so the command
    // does not show in the command menu or the shortcuts list before it does anything:
    //   auto cr = globalIoc()->resolve<muse::rcommand::ICommandsRegister>(mname);
    //   if (cr) { cr->reg(std::make_shared<ScoreRepairCommandsRegister>()); }
}

IContextSetup* ScoreRepairModule::newContext(const ContextPtr& ctx) const
{
    return new ScoreRepairContext(ctx);
}

void ScoreRepairContext::registerExports()
{
    m_controller = std::make_shared<ScoreRepairController>(iocContext());
    ioc()->registerExport<IScoreRepairController>(mname, m_controller);
}

void ScoreRepairContext::onInit(const IApplication::RunMode& mode)
{
    if (mode != IApplication::RunMode::GuiApp) {
        return;
    }

    m_controller->init();
}
