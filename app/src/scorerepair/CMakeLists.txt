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

# Score repair on open (README.md; FD-240). Built when MUE_BUILD_SCOREREPAIR_MODULE is ON
# (top-level CMakeLists.txt). Compare src/pointertools/CMakeLists.txt.

add_subdirectory(core)

muse_create_module(scorerepair)

target_sources(scorerepair PRIVATE
    scorerepairmodule.cpp
    scorerepairmodule.h
    scorerepaircommands.h
    iscorerepaircontroller.h

    internal/backupcopy.h
    internal/scorerepaircommandsregister.cpp
    internal/scorerepaircommandsregister.h
    internal/scorerepaircontroller.cpp
    internal/scorerepaircontroller.h
    # TODO(FontDaw FD-240 c): one .cpp per header above (the core's are in core/), replacing the stubs file
    internal/stubs.cpp
)

target_link_libraries(scorerepair PRIVATE scorerepair_core engraving project)

if (MUE_BUILD_SCOREREPAIR_TESTS)
    add_subdirectory(tests)
endif()

# TODO(FontDaw FD-240 c): the wizard's QML (qml/MuseScore/ScoreRepair/README.md)
# if (MUE_BUILD_SCOREREPAIR_QML)
#     add_subdirectory(qml/MuseScore/ScoreRepair)
# endif()
