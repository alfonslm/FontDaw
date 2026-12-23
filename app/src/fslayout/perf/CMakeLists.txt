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

# FontDaw performance counters (0.1.3 step 0), logged under "fontdaw.perf". Static libraries without a
# module class, created with muse_create_module like the other modules (compile settings, PCH, unity,
# muse_global) and without IoC registration. Users include "fslayout/perf/layouttimers.h".
#
# fontdaw_perf: the scoped timers. No Qt, so engraving can link it, also in the build without Qt.
# fontdaw_perf_watchdog: the GUI-stall watchdog. Needs Qt (QTimer), so it exists only with Qt support;
# only the app links it.

muse_create_module(fontdaw_perf)

target_sources(fontdaw_perf PRIVATE
    layouttimers.cpp
    layouttimers.h
)

target_include_directories(fontdaw_perf PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../..)

target_link_libraries(fontdaw_perf PRIVATE muse::global)

if (MUSE_QT_SUPPORT)
    muse_create_module(fontdaw_perf_watchdog)

    target_sources(fontdaw_perf_watchdog PRIVATE
        guistallwatchdog.cpp
        guistallwatchdog.h
    )

    target_include_directories(fontdaw_perf_watchdog PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../..)

    target_link_libraries(fontdaw_perf_watchdog PUBLIC fontdaw_perf PRIVATE muse::global Qt::Core)
endif()

if (MUE_BUILD_FONTDAW_PERF_TESTS)
    add_subdirectory(tests)
endif()
