// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import MiracleIRC.Backend

Page {
    id: page
    title: Client.currentTitle
    background: Rectangle { color: "#121824" }

    readonly property bool empty: input.text.length === 0

    function insert(text) {
        input.insert(input.cursorPosition, text)
        input.forceActiveFocus()
    }

    function send() {
        // A word still being composed on an Android keyboard is not in
        // `text` until it is committed.
        Qt.inputMethod.commit()
        if (input.text.trim().length === 0)
            return
        Client.sendInput(input.text)
        input.text = ""
        view.follow = true
        view.positionViewAtEnd()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        ListView {
            id: view
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: Client.currentMessages
            boundsBehavior: Flickable.StopAtBounds

            // Pinned to the newest line until the user scrolls up to read;
            // back at the bottom, it follows again.
            property bool follow: true
            onMovementEnded: follow = atYEnd
            onCountChanged: if (follow) Qt.callLater(positionViewAtEnd)
            onModelChanged: { follow = true; Qt.callLater(positionViewAtEnd) }
            onHeightChanged: if (follow) Qt.callLater(positionViewAtEnd)

            delegate: Rectangle {
                id: row
                required property string html
                required property bool highlight
                width: ListView.view.width
                height: text.implicitHeight + 4
                color: highlight ? "#33ffd54f" : "transparent"

                Rectangle {
                    width: 3
                    height: parent.height
                    color: "#ffd54f"
                    visible: row.highlight
                }

                Text {
                    id: text
                    x: 8
                    y: 2
                    width: parent.width - 16
                    text: row.html
                    textFormat: Text.RichText
                    wrapMode: Text.Wrap
                    color: "#e6e6e6"
                    font.pixelSize: 15
                    onLinkActivated: (link) => {
                        if (link.startsWith("chan:"))
                            Client.joinChannel(link.substring(5))
                        else
                            Qt.openUrlExternally(link)
                    }
                }
            }

            ScrollBar.vertical: ScrollBar {}

            RoundButton {
                anchors { right: parent.right; bottom: parent.bottom; margins: 12 }
                contentItem: Icon { name: "down"; color: "#1b2a41" }
                visible: !view.follow
                Material.background: Material.accent
                onClicked: { view.follow = true; view.positionViewAtEnd() }
            }
        }

        Pane {
            Layout.fillWidth: true
            padding: 6
            Material.elevation: 4

            RowLayout {
                anchors.fill: parent
                spacing: 2

                TextField {
                    id: input
                    Layout.fillWidth: true
                    placeholderText: Client.currentConnected
                                     ? (Client.currentKind === "status"
                                        ? qsTr("/command")
                                        : qsTr("Message %1").arg(Client.currentTitle))
                                     : qsTr("Not connected")
                    onAccepted: page.send()
                    Keys.onTabPressed: text = Client.completeNick(text)
                }
                ToolButton {
                    contentItem: Icon { name: "complete"; color: Material.foreground }
                    visible: Client.currentKind === "channel"
                    onClicked: {
                        Qt.inputMethod.commit()
                        input.text = Client.completeNick(input.text)
                        input.forceActiveFocus()
                    }
                }
                ToolButton {
                    contentItem: Icon {
                        name: "send"
                        color: parent.enabled ? Material.accent : Material.hintTextColor
                    }
                    enabled: input.text.length > 0 || input.preeditText.length > 0
                    onClicked: page.send()
                }
            }
        }
    }
}
