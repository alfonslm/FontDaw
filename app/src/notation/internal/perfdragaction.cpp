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
#include "perfdragaction.h"

#include <string>
#include <vector>

#include <QCoreApplication>
#include <QEventLoop>

#include "draw/types/geometry.h"

#include "engraving/dom/engravingitem.h"
#include "engraving/dom/note.h"

#include "fslayout/perf/layouttimers.h"

#include "../inotationinteraction.h"
#include "../inotationselection.h"

#include "log.h"

using namespace mu::notation;
using namespace mu::engraving;

namespace {
constexpr int MOVES = 10;
constexpr double STEP_SPATIUM = 0.5; // one pitch step (one line or space)
}

void mu::notation::perfDragSelectedNote(const INotationInteractionPtr& interaction)
{
    if (!interaction) {
        LOGI() << "fontdaw.perf.drag: no notation";
        return;
    }

    INotationSelectionPtr selection = interaction->selection();
    const std::vector<EngravingItem*> elements = selection ? selection->elements() : std::vector<EngravingItem*>();

    const Note* note = nullptr;
    for (const EngravingItem* e : elements) {
        if (e && e->isNote()) {
            note = toNote(e);
            break;
        }
    }

    if (!note) {
        LOGI() << "fontdaw.perf.drag: no note selected";
        return;
    }

    if (interaction->isDragStarted()) {
        LOGI() << "fontdaw.perf.drag: a drag is already running";
        return;
    }

    // As NotationViewInputController::startDragElements does for a click on a note
    const bool isRange = selection->isRange();
    const ElementType type = note->type();
    auto isDraggable = [isRange, type](const EngravingItem* element) {
        return element && element->selected() && (!isRange || type == element->type());
    };

    const double step = note->spatium() * STEP_SPATIUM;
    const muse::PointF from = note->canvasBoundingRect().center();

    FD_PERF_TIMER(total, "drag.total");

    interaction->startDrag(elements, note->offset(), isDraggable);
    if (!interaction->isDragStarted()) {
        LOGI() << "fontdaw.perf.drag: the note is not draggable";
        return;
    }

    for (int i = 1; i <= MOVES; ++i) {
        const muse::PointF to(from.x(), from.y() - step * i); // y grows downwards: up is minus
        {
            FD_PERF_TIMER(move, "drag.move");
            interaction->drag(from, to, DragMode::BothXY);
        }
        // Like separate mouse events: let the GUI work (paint) between the moves, but take no input
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);

        if (!interaction->isDragStarted()) {
            LOGI() << "fontdaw.perf.drag: the drag ended after move " << i;
            return;
        }
    }

    interaction->endDrag();
}
