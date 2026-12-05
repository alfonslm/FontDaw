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

#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include "global/async/asyncable.h"
#include "global/modularity/ioc.h"

#include "../../../core/scorerepairtypes.h"

namespace mu::scorerepair {
//! The wizard's state for QML (README, "The flow", panels 1–8). Not built until PR c; this header
//! fixes what the pages need. **Modal** (owner, 2 December 2026): while the wizard is open the score
//! cannot be edited; the repairs are undone after Done or Stop here with Edit ▸ Undo, one at a time.
//!
//! Pages, in order: Summary (1) → [NoBackup (1b)] → PartBarCounts (2) → Group (3) / SimpleBar (4)
//! for each simple group → Bar (5) for each bar to review → Reported (5b: what is reported only,
//! each with its hint, e.g. a part to line up with cut and paste) → Skipped (6), when something was
//! skipped → Done (7).
class ScoreRepairWizardModel : public QObject, public muse::Contextable, public muse::async::Asyncable
{
    Q_OBJECT

    Q_PROPERTY(int page READ page NOTIFY pageChanged)
    Q_PROPERTY(QVariantList summaryRows READ summaryRows NOTIFY findingsChanged)   // panel 1
    Q_PROPERTY(QVariantList groups READ groups NOTIFY findingsChanged)             // the strip of panel 3
    Q_PROPERTY(int currentGroup READ currentGroup NOTIFY pageChanged)
    Q_PROPERTY(QVariantMap currentFinding READ currentFinding NOTIFY pageChanged)  // panels 4, 5, 5b
    Q_PROPERTY(QVariantList currentOptions READ currentOptions NOTIFY pageChanged)
    Q_PROPERTY(int chosenOption READ chosenOption WRITE setChosenOption NOTIFY chosenOptionChanged)
    Q_PROPERTY(QVariantList skipped READ skipped NOTIFY skippedChanged)            // panels 6, 7
    Q_PROPERTY(QString backupCopyPath READ backupCopyPath NOTIFY backupCopyPathChanged)

public:
    enum Page {
        Summary, NoBackup, PartBarCounts, Group, SimpleBar, Bar, Reported, Skipped, Done
    };
    Q_ENUM(Page)

    explicit ScoreRepairWizardModel(QObject* parent = nullptr);

    int page() const;
    QVariantList summaryRows() const;
    QVariantList groups() const;
    int currentGroup() const;
    QVariantMap currentFinding() const;
    QVariantList currentOptions() const;
    int chosenOption() const;
    void setChosenOption(int option);
    QVariantList skipped() const;
    QString backupCopyPath() const;

    // Panel 1
    Q_INVOKABLE void startReview();   // makes the backup copy first; NoBackup on failure
    Q_INVOKABLE void notNow();
    Q_INVOKABLE void chooseBackupFolder();   // panel 1b

    // Panels 2 and 3: the whole group as one undo step ("Cut N parts", "Do all")
    Q_INVOKABLE void doAll();
    Q_INVOKABLE void continueOneByOne();
    // Panels 4, 5, 5b: Repair is one undo step per bar; Skip leaves the bar as it is
    Q_INVOKABLE void repair();
    Q_INVOKABLE void skip();
    Q_INVOKABLE void previous();
    Q_INVOKABLE void stopHere();
    // Panel 6
    Q_INVOKABLE void reviewSkipped();
    Q_INVOKABLE void finish();
    // Anywhere a bar is listed ("Show")
    Q_INVOKABLE void showInScore(int findingIndex);

signals:
    void pageChanged();
    void findingsChanged();
    void chosenOptionChanged();
    void skippedChanged();
    void backupCopyPathChanged();

private:
    Findings m_findings;
    std::vector<int> m_skipped;
    int m_page = Summary;
    int m_current = -1;
    int m_chosenOption = 0;
    QString m_backupCopyPath;
};
}
