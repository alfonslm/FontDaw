# SPDX-License-Identifier: GPL-3.0-only
# MuseScore-Studio-CLA-applies
#
# MuseScore Studio
# Music Composition & Notation
#
# Copyright (C) 2025 MuseScore Limited and others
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

set(MODULE_TEST notation_tests)

set(MODULE_TEST_SRC
    ${PROJECT_SOURCE_DIR}/src/engraving/tests/utils/scorerw.cpp
    ${PROJECT_SOURCE_DIR}/src/engraving/tests/utils/scorerw.h

    ${PROJECT_SOURCE_DIR}/src/notation/tests/mocks/selectinstrumentsscenariomock.h

    ${CMAKE_CURRENT_LIST_DIR}/environment.cpp
    ${CMAKE_CURRENT_LIST_DIR}/notationinteraction_tests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/view/elementpopuptypes_tests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/view/viewtransform_tests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/view/viewtypes_tests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fontdawhoverglowtests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fontdawcommandrenamestests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fontdawlightnessinversion_tests.cpp # FontDaw (FD-174)
    ${CMAKE_CURRENT_LIST_DIR}/fontdawviewmodes_tests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fontdawinversionmigration_tests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fontdawdraftscreenshots_tests.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fontdawmidiinputtests.cpp

    ${CMAKE_CURRENT_LIST_DIR}/mocks/clipboardmock.h
    ${CMAKE_CURRENT_LIST_DIR}/mocks/notationconfigurationmock.h
    ${CMAKE_CURRENT_LIST_DIR}/mocks/notationinteractionmock.h
    ${CMAKE_CURRENT_LIST_DIR}/mocks/notationselectionmock.h
    ${CMAKE_CURRENT_LIST_DIR}/mocks/notationselectionrangemock.h
)

# FontDaw (FD-177): notationinteraction.h includes its siblings without the module prefix
set(MODULE_TEST_INCLUDE
    ${PROJECT_SOURCE_DIR}/src/notation
)

set(MODULE_TEST_LINK
    engraving
    notation
)

# FontDaw (FD-262): the real command renames and key file, read from the source tree
set(MODULE_TEST_DEF
    FONTDAW_SHORTCUTS_CFG="${PROJECT_SOURCE_DIR}/src/app/configs/shortcuts.cfg"
    FONTDAW_SHORTCUTS_JSON="${PROJECT_SOURCE_DIR}/src/app/configs/data/shortcuts.json"
    FONTDAW_SHORTCUTS_DATA_DIR="${PROJECT_SOURCE_DIR}/src/app/configs/data"
)

set(MODULE_TEST_DATA_ROOT ${CMAKE_CURRENT_LIST_DIR})

include(SetupGTest)
