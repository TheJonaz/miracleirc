// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import MiracleIRC.Backend

// Every window on every network: each network's own row, then its channels
// and conversations beneath it.
Rectangle {
    id: root
    color: "#172033"

    signal chosen()
    signal networksRequested()

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: Client

            delegate: ItemDelegate {
                id: item
                required property int index
                required property string name
                required property string kind
                required property int unread
                required property bool highlight
                required property bool connected
                required property bool joined

                width: ListView.view.width
                height: kind === "status" ? 48 : 40
                leftPadding: kind === "status" ? 14 : 30
                highlighted: index === Client.currentIndex
                onClicked: {
                    Client.currentIndex = index
                    root.chosen()
                }

                contentItem: RowLayout {
                    spacing: 8

                    Rectangle {
                        width: 8; height: 8; radius: 4
                        visible: item.kind === "status"
                        color: item.connected ? "#69f0ae" : "#607d8b"
                    }
                    Label {
                        Layout.fillWidth: true
                        text: item.name
                        elide: Label.ElideRight
                        font.bold: item.kind === "status" || item.unread > 0
                        font.pixelSize: item.kind === "status" ? 15 : 14
                        opacity: item.joined ? 1 : 0.45
                        color: item.highlight ? Material.accent : Material.foreground
                    }
                    Rectangle {
                        visible: item.unread > 0
                        radius: height / 2
                        height: 20
                        width: Math.max(20, count.implicitWidth + 10)
                        color: item.highlight ? "#ef5350" : "#37474f"
                        Label {
                            id: count
                            anchors.centerIn: parent
                            text: item.unread > 99 ? "99+" : item.unread
                            font.pixelSize: 11
                            font.bold: true
                        }
                    }
                }
            }
        }

        ItemDelegate {
            Layout.fillWidth: true
            text: qsTr("Networks…")
            icon.width: 0
            onClicked: root.networksRequested()
        }
    }
}
