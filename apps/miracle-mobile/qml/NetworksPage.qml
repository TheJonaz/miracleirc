// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import MiracleIRC.Backend

Page {
    id: page
    title: qsTr("Networks")
    background: Rectangle { color: "#121824" }

    Component {
        id: editor
        NetworkEditor {}
    }

    ListView {
        id: list
        anchors.fill: parent
        model: Client.networks

        delegate: ItemDelegate {
            id: item
            required property int index
            required property var modelData
            width: ListView.view.width
            height: 64
            onClicked: page.StackView.view.push(editor, { index: item.index })

            contentItem: RowLayout {
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        text: item.modelData.name
                        font.bold: true
                        font.pixelSize: 16
                        elide: Label.ElideRight
                        Layout.fillWidth: true
                    }
                    Label {
                        text: item.modelData.connected ? qsTr("Connected — %1").arg(item.modelData.host)
                              : item.modelData.connecting ? qsTr("Connecting — %1").arg(item.modelData.host)
                              : item.modelData.host
                        opacity: 0.7
                        font.pixelSize: 12
                        elide: Label.ElideRight
                        Layout.fillWidth: true
                    }
                }
                Switch {
                    checked: item.modelData.connected || item.modelData.connecting
                    onToggled: checked ? Client.connectNetwork(item.index)
                                       : Client.disconnectNetwork(item.index)
                }
            }
        }

        Label {
            anchors.centerIn: parent
            width: parent.width - 48
            visible: list.count === 0
            wrapMode: Label.Wrap
            horizontalAlignment: Text.AlignHCenter
            opacity: 0.75
            text: qsTr("No networks yet. Add one with +.\n\nThrough a bouncer such as ZNC, put "
                       + "user/network:password in Server password.")
        }
    }

    RoundButton {
        anchors { right: parent.right; bottom: parent.bottom; margins: 20 }
        width: 64
        height: 64
        contentItem: Icon { name: "plus"; color: "#1b2a41" }
        Material.background: Material.accent
        onClicked: page.StackView.view.push(editor, { index: -1 })
    }
}
