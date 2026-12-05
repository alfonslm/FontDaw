/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited and others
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

pragma ComponentBehavior: Bound

import QtQuick

import Muse.Ui
import Muse.UiComponents

MixerPanelSection {
    id: root

    Item {
        id: content

        required property MixerChannelItem channelItem

        height: childrenRect.height
        width: root.channelItemWidth

        //! FontDaw (FD-216): the master's meter. In Mixing it keeps the fader's scale (to +12 dB, FD-191); in
        //! Mastering 0 dBFS is at the top. In both it is red from -1 dBFS.
        readonly property bool isMaster: channelItem.type === MixerChannelItem.Master
        readonly property bool meterEndsAtFullScale: isMaster && channelItem.masteringMode
        readonly property real meterMax: meterEndsAtFullScale ? 0.0 : 12.0
        readonly property real meterRedFrom: isMaster ? -1.0 : 0.0

        function meterPosition(db) {
            var pos = channelItem.faderPosition(db)
            return meterEndsAtFullScale ? pos / channelItem.faderPosition(0.0) : pos
        }

        property string accessibleName: (Boolean(root.needReadChannelName) ? channelItem.title + " " : "") + root.headerTitle

        Row {
            anchors.horizontalCenter: parent.horizontalCenter

            spacing: 8

            VolumeSlider {
                volumeLevel: content.channelItem.volumeLevel
                stepSize: 1.0
                enabled: !content.channelItem.hasVolumeAutomation
                opacity: enabled ? 1.0 : ui.theme.itemOpacityDisabled

                navigation.panel: content.channelItem.panel
                navigation.row: root.navigationRowStart
                navigation.accessible.name: content.accessibleName + " " + readableVolumeLevel
                navigation.onActiveChanged: {
                    if (navigation.active) {
                        root.navigateControlIndexChanged({row: navigation.row, column: navigation.column})
                    }
                }

                onVolumeLevelMoved: function(level) {
                    content.channelItem.volumeLevel = Math.round(level * 10) / 10
                }

                onIncreaseRequested: {
                    content.channelItem.volumeLevel += stepSize
                }

                onDecreaseRequested: {
                    content.channelItem.volumeLevel -= stepSize
                }
            }

            Row {
                anchors.verticalCenter: parent.verticalCenter

                spacing: 2

                VolumePressureMeter {
                    id: leftPressure
                    positionOf: function(db) { return content.meterPosition(db) }
                    currentVolumePressure: content.channelItem.leftChannelPressure
                    peakHoldVolumePressure: content.channelItem.leftPeakHold
                    maxDisplayedVolumePressure: content.meterMax
                    redFromVolumePressure: content.meterRedFrom

                    onClipLightPressed: root.model.resetPeakHolds() // FontDaw (FD-236): every strip
                }

                VolumePressureMeter {
                    id: rightPressure
                    positionOf: function(db) { return content.meterPosition(db) }
                    currentVolumePressure: content.channelItem.rightChannelPressure
                    peakHoldVolumePressure: content.channelItem.rightPeakHold
                    maxDisplayedVolumePressure: content.meterMax
                    redFromVolumePressure: content.meterRedFrom
                    showRuler: true

                    onClipLightPressed: root.model.resetPeakHolds() // FontDaw (FD-236): every strip

                    //! FontDaw (FD-236): one keyboard stop per strip for the reset, after the fader
                    navigation.panel: content.channelItem.panel
                    navigation.row: root.navigationRowStart + 1
                    navigation.accessible.name: content.accessibleName + " " + qsTrc("playback", "Reset peaks")
                    navigation.onActiveChanged: {
                        if (navigation.active) {
                            root.navigateControlIndexChanged({row: navigation.row, column: navigation.column})
                        }
                    }
                }
            }
        }
    }
}
