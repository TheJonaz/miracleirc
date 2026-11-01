// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import MiracleIRC.Backend

// The channel's members, ops first. A tap offers what can be done to one.
Rectangle {
    id: root
    color: "#172033"

    signal done()

    property string chosenNick: ""

    function bare(nick) {
        return nick.replace(/^[~&@%+]+/, "")
    }

    ListView {
        id: list
        anchors.fill: parent
        clip: true
        model: Client.currentNicks

        header: Label {
            width: list.width
            padding: 12
            text: qsTr("%n member(s)", "", list.count)
            opacity: 0.7
        }

        delegate: ItemDelegate {
            required property string modelData
            width: ListView.view.width
            height: 40
            text: modelData
            font.bold: /^[~&@%]/.test(modelData)
            onClicked: {
                root.chosenNick = root.bare(modelData)
                actions.popup()
            }
        }

        ScrollBar.vertical: ScrollBar {}
    }

    Menu {
        id: actions
        title: root.chosenNick

        MenuItem {
            text: qsTr("Mention")
            onTriggered: { window.mention(root.chosenNick); root.done() }
        }
        MenuItem {
            text: qsTr("Private message")
            onTriggered: { Client.openQuery(root.chosenNick); root.done() }
        }
        MenuItem {
            text: qsTr("Whois")
            onTriggered: { Client.nickAction(root.chosenNick, "whois"); root.done() }
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Op")
            onTriggered: Client.nickAction(root.chosenNick, "op")
        }
        MenuItem {
            text: qsTr("Deop")
            onTriggered: Client.nickAction(root.chosenNick, "deop")
        }
        MenuItem {
            text: qsTr("Voice")
            onTriggered: Client.nickAction(root.chosenNick, "voice")
        }
        MenuItem {
            text: qsTr("Devoice")
            onTriggered: Client.nickAction(root.chosenNick, "devoice")
        }
        MenuItem {
            text: qsTr("Kick")
            onTriggered: Client.nickAction(root.chosenNick, "kick")
        }
    }
}
