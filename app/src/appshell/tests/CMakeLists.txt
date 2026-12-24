# SPDX-License-Identifier: GPL-3.0-only
#
# FontDaw
# The notation-first DAW
#
# Copyright (C) 2026 FontDaw contributors
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License version 3 as
# published by the Free Software Foundation.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

set(MODULE_TEST appshell_test)

set(MODULE_TEST_SRC
    ${CMAKE_CURRENT_LIST_DIR}/appicontypestests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fontdawshortcutscfgtests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fontdawshortcutsdefaulttests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fontdawtabcommandmenutests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fontdawsettingscarryovertests.cpp # FontDaw (FD-241)
    ${CMAKE_CURRENT_LIST_DIR}/../../app/internal/fontdawsettingscarryover.cpp # FontDaw (FD-241): the app's code, Qt Core only
)

set(MODULE_TEST_INCLUDE
    ${CMAKE_CURRENT_LIST_DIR}/../..
    ${MUSE_FRAMEWORK_SRC_PATH} # FontDaw (FD-179): fontdawpresets.h's own includes
)

set(MODULE_TEST_LINK
    Qt::Core
    muse::shortcuts # FontDaw (FD-179): fontdawshortcutscfgtests.cpp
)

# FontDaw (FD-179): the real shortcuts.cfg, read from the source tree
set(MODULE_TEST_DEF
    FONTDAW_SHORTCUTS_CFG="${PROJECT_SOURCE_DIR}/src/app/configs/shortcuts.cfg"
)

set(MODULE_TEST_DATA_ROOT ${CMAKE_CURRENT_LIST_DIR})

include(SetupGTest)
