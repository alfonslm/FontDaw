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
import MuseScore.Playback

MixerPanelSection {
    id: root

    Item {
        id: content

        required property MixerChannelItem channelItem

        height: childrenRect.height
        width: root.channelItemWidth

        property string accessibleName: (Boolean(root.needReadChannelName) ? channelItem.title + " " : "") + root.headerTitle

        Row {
            id: buttonsRow

            anchors.horizontalCenter: parent.horizontalCenter

            //! FontDaw (FD-216): the master has no mute or solo; its Mixing / Mastering toggle takes this row
            visible: content.channelItem.type !== MixerChannelItem.Master

            spacing: 6

            FlatToggleButton {
                id: muteButton

                height: 20
                width: 20

                icon: IconCode.MUTE
                checked: content.channelItem.muted

                // TODO: not use `enabled` for this, but present visually in some other way
                enabled: !(content.channelItem.muted && content.channelItem.forceMute)

                navigation.name: "MuteButton"
                navigation.panel: content.channelItem.panel
                navigation.row: root.navigationRowStart
                navigation.accessible.name: content.accessibleName + " " + qsTrc("playback", "Mute")
                navigation.onActiveChanged: {
                    if (navigation.active) {
                        root.navigateControlIndexChanged({row: navigation.row, column: navigation.column})
                    }
                }

                onToggled: {
                    content.channelItem.muted = !checked
                }
            }

            FlatToggleButton {
                id: soloButton

                height: 20
                width: 20

                icon: IconCode.SOLO
                checked: content.channelItem.solo

                enabled: content.channelItem.type !== MixerChannelItem.Aux && (!content.channelItem.muted || content.channelItem.forceMute)
                visible: content.channelItem.type !== MixerChannelItem.Master && content.channelItem.type !== MixerChannelItem.Metronome

                navigation.name: "SoloButton"
                navigation.panel: content.channelItem.panel
                navigation.row: root.navigationRowStart + 1
                navigation.accessible.name: content.accessibleName + " " + qsTrc("playback", "Solo")
                navigation.onActiveChanged: {
                    if (navigation.active) {
                        root.navigateControlIndexChanged({row: navigation.row, column: navigation.column})
                    }
                }

                onToggled: {
                    content.channelItem.solo = !content.channelItem.solo
                }
            }
        }

        //! FontDaw (FD-216): the master's Mixing / Mastering mode, in place of mute and solo. The short labels
        //! fit the strip at the default font ("Mastering" does not); the tooltips give the full words.
        FlatRadioButtonList {
            id: masteringModeButtons

            anchors.horizontalCenter: parent.horizontalCenter

            visible: content.channelItem.type === MixerChannelItem.Master
            width: root.channelItemWidth - 8
            height: 20

            currentValue: content.channelItem.masteringMode
            accessibleName: content.accessibleName

            model: [
                //: Short for "Mixing", the master's mode in which nothing clips
                { text: qsTrc("playback", "Mix"), title: qsTrc("playback", "Mixing"), value: false,
                  description: qsTrc("playback", "The master is 32-bit float: nothing clips here.") },
                //: Short for "Mastering", the master's mode in which it clips at 0 dB
                { text: qsTrc("playback", "Master"), title: qsTrc("playback", "Mastering"), value: true,
                  description: qsTrc("playback", "The master is 32-bit integer: anything above 0 dB is clipped, as in a fixed-point export.") }
            ]

            navigationPanel: content.channelItem.panel
            navigationNamePrefix: "MasteringMode_"
            navigationRowStart: root.navigationRowStart

            onToggled: function(newValue) {
                content.channelItem.masteringMode = newValue
            }
        }
    }
}
