// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import MiracleIRC.Backend

ApplicationWindow {
    id: window
    width: 420
    height: 820
    visible: true
    title: Client.currentTitle + " — MiracleIRC"

    Material.theme: Material.Dark
    Material.primary: "#1b2a41"
    Material.accent: Material.Amber
    color: "#121824"

    // A tablet, or a phone on its side: the window list stays open beside
    // the chat instead of sliding in over it.
    readonly property bool wide: width >= 820

    function mention(nick) {
        chatPage.insert(nick + (chatPage.empty ? ": " : " "))
    }

    // Back on Android: out of a page, or out of the drawer; at the top, to
    // the background rather than quitting and dropping every connection.
    onClosing: (close) => {
        if (stack.depth > 1) {
            close.accepted = false
            stack.pop()
        } else if (buffers.opened && !wide) {
            close.accepted = false
            buffers.close()
        } else if (nicks.opened) {
            close.accepted = false
            nicks.close()
        } else if (Platform.mobile) {
            close.accepted = false
            Platform.moveToBack()
        }
    }

    header: ToolBar {
        RowLayout {
            anchors.fill: parent
            spacing: 0

            ToolButton {
                contentItem: Icon {
                    name: stack.depth > 1 ? "back" : "menu"
                    color: Material.foreground
                }
                visible: stack.depth > 1 || !window.wide
                onClicked: stack.depth > 1 ? stack.pop() : buffers.open()

                Rectangle {
                    width: 10; height: 10; radius: 5
                    color: "#ef5350"
                    anchors { top: parent.top; right: parent.right; margins: 10 }
                    visible: stack.depth === 1 && Client.unreadHighlights > 0
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: window.wide && stack.depth === 1 ? 16 : 0
                spacing: 0

                Label {
                    Layout.fillWidth: true
                    text: stack.depth > 1 ? stack.currentItem.title : Client.currentTitle
                    font.bold: true
                    font.pixelSize: 17
                    elide: Label.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    text: Client.currentTopic
                    visible: stack.depth === 1 && text.length > 0
                    font.pixelSize: 12
                    opacity: 0.7
                    elide: Label.ElideRight
                    MouseArea {
                        anchors.fill: parent
                        onClicked: topicDialog.open()
                    }
                }
            }

            ToolButton {
                text: "@"
                font.pixelSize: 20
                font.bold: true
                visible: stack.depth === 1 && Client.currentKind === "channel"
                onClicked: nicks.open()
            }

            ToolButton {
                contentItem: Icon { name: "more"; color: Material.foreground }
                visible: stack.depth === 1
                onClicked: menu.open()

                Menu {
                    id: menu
                    y: parent.height

                    MenuItem {
                        text: qsTr("Join a channel…")
                        enabled: Client.currentConnected
                        onTriggered: joinDialog.open()
                    }
                    MenuItem {
                        text: Client.currentKind === "channel" ? qsTr("Leave channel")
                                                               : qsTr("Close conversation")
                        enabled: Client.currentKind !== "status"
                        onTriggered: Client.closeCurrent()
                    }
                    MenuItem {
                        text: qsTr("Clear window")
                        onTriggered: Client.clearCurrent()
                    }
                    MenuSeparator {}
                    MenuItem {
                        text: Client.currentConnected ? qsTr("Disconnect %1").arg(Client.currentNetwork)
                                                      : qsTr("Connect %1").arg(Client.currentNetwork)
                        enabled: Client.currentNetwork.length > 0
                        onTriggered: Client.sendInput(Client.currentConnected ? "/disconnect" : "/connect")
                    }
                    MenuItem {
                        text: qsTr("Networks…")
                        onTriggered: stack.push(networksPage)
                    }
                    MenuItem {
                        text: qsTr("About")
                        onTriggered: aboutDialog.open()
                    }
                }
            }
        }
    }

    Drawer {
        id: buffers
        y: window.header.height
        width: Math.min(300, window.width * 0.82)
        height: window.height - window.header.height
        modal: !window.wide
        interactive: !window.wide && stack.depth === 1
        position: window.wide ? 1 : 0
        visible: window.wide
        padding: 0
        background: Rectangle { color: "#172033" }

        BufferList {
            anchors.fill: parent
            onChosen: if (!window.wide) buffers.close()
            onNetworksRequested: {
                if (!window.wide)
                    buffers.close()
                stack.push(networksPage)
            }
        }
    }

    Drawer {
        id: nicks
        y: window.header.height
        edge: Qt.RightEdge
        width: Math.min(260, window.width * 0.7)
        height: window.height - window.header.height
        interactive: stack.depth === 1 && Client.currentKind === "channel"
        padding: 0
        background: Rectangle { color: "#172033" }

        NickList {
            anchors.fill: parent
            onDone: nicks.close()
        }
    }

    StackView {
        id: stack
        anchors.fill: parent
        anchors.leftMargin: window.wide ? buffers.width : 0
        initialItem: ChatPage { id: chatPage }
    }

    Component {
        id: networksPage
        NetworksPage {}
    }

    Dialog {
        id: joinDialog
        title: qsTr("Join a channel")
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 40, 360)
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: { channelField.text = "#"; channelField.forceActiveFocus() }
        onAccepted: Client.joinChannel(channelField.text.trim())

        TextField {
            id: channelField
            width: parent.width
            inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
            onAccepted: joinDialog.accept()
        }
    }

    Dialog {
        id: topicDialog
        title: Client.currentTitle
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 40, 480)
        modal: true
        standardButtons: Dialog.Close

        Label {
            width: parent.width
            text: Client.currentTopic
            wrapMode: Label.Wrap
        }
    }

    Dialog {
        id: aboutDialog
        title: "MiracleIRC"
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 40, 360)
        modal: true
        standardButtons: Dialog.Close

        ColumnLayout {
            width: parent.width
            Image {
                source: "qrc:/qt/qml/MiracleIRC/miracleirc.png"
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: 72
                Layout.preferredHeight: 72
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Version %1").arg(Client.version)
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Label.Wrap
            }
        }
    }

    Component.onCompleted: {
        if (Client.networks.length === 0)
            stack.push(networksPage)
    }
}
