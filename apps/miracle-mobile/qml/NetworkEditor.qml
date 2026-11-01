// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import MiracleIRC.Backend

Page {
    id: page
    property int index: -1
    readonly property var config: Client.networkConfig(index)
    title: index < 0 ? qsTr("New network") : qsTr("Edit %1").arg(config.name || config.host)
    background: Rectangle { color: "#121824" }

    function save() {
        Qt.inputMethod.commit()
        if (host.text.trim().length === 0) {
            host.forceActiveFocus()
            return
        }
        Client.saveNetwork(index, {
            name: name.text,
            host: host.text,
            port: parseInt(port.text) || (tls.checked ? 6697 : 6667),
            tls: tls.checked,
            allowInvalidCertificates: invalid.checked,
            nick: nick.text,
            altNick: altNick.text,
            user: user.text,
            realName: realName.text,
            password: password.text,
            saslAccount: saslAccount.text,
            saslPassword: saslPassword.text,
            channels: channels.text,
            autoConnect: autoConnect.checked
        })
        page.StackView.view.pop()
    }

    component Field: TextField {
        Layout.fillWidth: true
        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
    }
    component Heading: Label {
        Layout.topMargin: 16
        font.bold: true
        color: Material.accent
    }

    Flickable {
        anchors.fill: parent
        contentHeight: form.implicitHeight + 32
        clip: true

        ColumnLayout {
            id: form
            x: 16
            y: 8
            width: parent.width - 32
            spacing: 4

            Heading { text: qsTr("Server") }
            Field { id: name; placeholderText: qsTr("Name (e.g. Libera.Chat)"); text: page.config.name }
            Field {
                id: host
                placeholderText: qsTr("Server address")
                text: page.config.host
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase
            }
            Field {
                id: port
                placeholderText: qsTr("Port")
                text: page.config.port
                inputMethodHints: Qt.ImhDigitsOnly
            }
            Switch { id: tls; text: qsTr("Encrypted (TLS)"); checked: page.config.tls }
            Switch {
                id: invalid
                text: qsTr("Accept a self-signed certificate")
                checked: page.config.allowInvalidCertificates
                enabled: tls.checked
            }
            Field {
                id: password
                placeholderText: qsTr("Server password (ZNC: user/network:password)")
                text: page.config.password
                echoMode: TextInput.PasswordEchoOnEdit
            }

            Heading { text: qsTr("You") }
            Field { id: nick; placeholderText: qsTr("Nick"); text: page.config.nick }
            Field { id: altNick; placeholderText: qsTr("Alternative nick"); text: page.config.altNick }
            Field { id: user; placeholderText: qsTr("User name (defaults to the nick)"); text: page.config.user }
            Field { id: realName; placeholderText: qsTr("Real name"); text: page.config.realName }

            Heading { text: qsTr("Login with SASL") }
            Field { id: saslAccount; placeholderText: qsTr("Account"); text: page.config.saslAccount }
            Field {
                id: saslPassword
                placeholderText: qsTr("Password")
                text: page.config.saslPassword
                echoMode: TextInput.PasswordEchoOnEdit
            }

            Heading { text: qsTr("On connect") }
            Field {
                id: channels
                placeholderText: qsTr("Channels to join, e.g. #sweden #dev")
                text: page.config.channels
            }
            Switch {
                id: autoConnect
                text: qsTr("Connect when the app starts")
                checked: page.config.autoConnect
            }

            RowLayout {
                Layout.topMargin: 16
                Layout.fillWidth: true
                Button {
                    text: qsTr("Delete")
                    visible: page.index >= 0
                    flat: true
                    Material.foreground: "#ef5350"
                    onClicked: confirmDelete.open()
                }
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Save")
                    highlighted: true
                    Material.foreground: "#1b2a41"
                    onClicked: page.save()
                }
            }
        }
    }

    Dialog {
        id: confirmDelete
        title: qsTr("Delete %1?").arg(page.config.name || page.config.host)
        anchors.centerIn: Overlay.overlay
        modal: true
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: {
            Client.removeNetwork(page.index)
            page.StackView.view.pop()
        }
    }
}
