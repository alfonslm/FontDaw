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

# The engraving-only core of score repair (../README.md): types, part alignment, checker, repairs,
# bar copy. Depends on engraving only, so its tests link nothing else.

muse_create_module(scorerepair_core)

target_sources(scorerepair_core PRIVATE
    barcopy.h
    corestubs.cpp
    partalignment.cpp
    partalignment.h
    scorechecker.cpp
    scorechecker.h
    scorerepairs.cpp
    scorerepairs.h
    scorerepairtypes.h
)

target_include_directories(scorerepair_core PUBLIC ${CMAKE_CURRENT_LIST_DIR}/..)

target_link_libraries(scorerepair_core PUBLIC engraving)
