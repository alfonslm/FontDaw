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

# Unit tests (README.md, "Tests"). Scores are read with the engraving tests' ScoreRW.

set(MODULE_TEST scorerepair_test)

set(MODULE_TEST_SRC
    ${PROJECT_SOURCE_DIR}/src/engraving/tests/utils/scorerw.cpp
    ${PROJECT_SOURCE_DIR}/src/engraving/tests/utils/scorerw.h
    ${CMAKE_CURRENT_LIST_DIR}/environment.cpp
    ${CMAKE_CURRENT_LIST_DIR}/scorerepairfixture.h
    ${CMAKE_CURRENT_LIST_DIR}/skeletontests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/partalignmenttests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/scorecheckertests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/removebarstests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/removebarsmmresttests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/repairstests.cpp
)

set(MODULE_TEST_INCLUDE
    ${CMAKE_CURRENT_LIST_DIR}/..
)

set(MODULE_TEST_LINK
    scorerepair_core
    engraving
)

set(MODULE_TEST_DATA_ROOT ${CMAKE_CURRENT_LIST_DIR})

include(SetupGTest)
