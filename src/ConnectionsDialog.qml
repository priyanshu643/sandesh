import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// How Sandesh reaches people. Every way can be on at once: the local
// network, Tailscale, a relay server, and addresses typed in by hand. Plus
// the local API for your own scripts.
Dialog {
    id: dialog

    readonly property var c: backend.connections
    property string relayProblem: ""
    property string addressProblem: ""

    modal: true
    anchors.centerIn: parent
    width: Math.min(560, parent.width - 48)
    height: Math.min(implicitHeight, parent.height - 48)
    title: qsTr("Connections")
    standardButtons: Dialog.Close
    onOpened: {
        relayField.text = c.relayLink
        relayProblem = ""
        addressProblem = ""
    }

    background: Rectangle {
        color: theme.surface
        radius: theme.radius
        border.width: 1
        border.color: theme.line
    }

    component Section: ColumnLayout {
        property alias title: heading.text
        property alias checked: toggle.checked
        property alias toggleVisible: toggle.visible
        property alias toggleEnabled: toggle.enabled
        property string note: ""
        signal toggled(bool on)
        default property alias content: body.data
        Layout.fillWidth: true
        spacing: 4
        RowLayout {
            Layout.fillWidth: true
            Text {
                id: heading
                Layout.fillWidth: true
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: theme.foreground
            }
            Switch {
                id: toggle
                onToggled: parent.parent.toggled(checked)
            }
        }
        Text {
            Layout.fillWidth: true
            visible: text.length > 0
            text: parent.note
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: theme.subtle
        }
        ColumnLayout {
            id: body
            Layout.fillWidth: true
            spacing: 6
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.topMargin: 10
            Layout.bottomMargin: 6
            height: 1
            color: theme.line
        }
    }

    component Status: Text {
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.Wrap
        font.pixelSize: 12
        color: theme.accentColor
    }

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: parent.width
            spacing: 6

            Section {
                title: qsTr("Local network")
                note: qsTr("People on the same Wi-Fi, cable or hotspot show up on their own.")
                checked: c.lan
                onToggled: (on) => c.lan = on
            }

            Section {
                title: qsTr("Tailscale")
                note: qsTr("Everyone on your tailnet who runs Sandesh, wherever they are. Phones find this computer once it has found them.")
                checked: c.tailscale
                onToggled: (on) => c.tailscale = on
                Status { text: c.tailscale ? c.tailscaleStatus : "" }
            }

            Section {
                title: qsTr("Relay server")
                note: qsTr("For people on other networks. Run sandesh-relay on a server everyone can reach and paste the link it prints. Messages stay end-to-end encrypted; the relay only passes them along.")
                checked: c.relay
                toggleEnabled: c.relayLink.length > 0
                onToggled: (on) => c.relay = on
                RowLayout {
                    Layout.fillWidth: true
                    TextField {
                        id: relayField
                        Layout.fillWidth: true
                        placeholderText: "sandesh://relay?host=…"
                        selectByMouse: true
                        onAccepted: useRelay.clicked()
                    }
                    FlatButton {
                        id: useRelay
                        text: relayField.text.trim().length === 0 && c.relayLink.length > 0 ? qsTr("Remove") : qsTr("Use")
                        accent: true
                        enabled: relayField.text.trim() !== c.relayLink
                        onClicked: dialog.relayProblem = c.setRelayLink(relayField.text)
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: dialog.relayProblem.length > 0
                    text: dialog.relayProblem
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: theme.red
                }
                Status { text: c.relay ? c.relayStatus : "" }
            }

            Section {
                title: qsTr("Addresses")
                note: qsTr("Computers and phones to look for directly: another subnet, a VPN, or a Tailscale device by name or 100.x address.")
                toggleVisible: false
                RowLayout {
                    Layout.fillWidth: true
                    TextField {
                        id: addressField
                        Layout.fillWidth: true
                        placeholderText: qsTr("192.168.1.20, 100.101.102.103 or laptop")
                        selectByMouse: true
                        onAccepted: addAddress.clicked()
                    }
                    FlatButton {
                        id: addAddress
                        text: qsTr("Add")
                        enabled: addressField.text.trim().length > 0
                        onClicked: {
                            dialog.addressProblem = c.addAddress(addressField.text)
                            if (dialog.addressProblem.length === 0)
                                addressField.text = ""
                        }
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: dialog.addressProblem.length > 0
                    text: dialog.addressProblem
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: theme.red
                }
                Repeater {
                    model: c.addresses
                    RowLayout {
                        required property string modelData
                        Layout.fillWidth: true
                        Text {
                            Layout.fillWidth: true
                            text: modelData
                            font.pixelSize: 13
                            color: theme.foreground
                        }
                        FlatButton {
                            glyph: "\u{f0156}"
                            glyphSize: 14
                            size: 28
                            danger: true
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Remove")
                            onClicked: c.removeAddress(modelData)
                        }
                    }
                }
            }

            Section {
                title: qsTr("API for scripts")
                note: qsTr("Lets your own scripts and tools on this computer send and read messages over HTTP. They need the token below.")
                checked: c.api
                onToggled: (on) => c.api = on
                Status { text: c.api ? c.apiStatus : "" }
                RowLayout {
                    Layout.fillWidth: true
                    visible: c.api && c.apiToken.length > 0
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Token: %1…").arg(c.apiToken.substring(0, 8))
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 12
                        color: theme.foreground
                    }
                    FlatButton {
                        text: qsTr("Copy token")
                        onClicked: c.copy(c.apiToken)
                    }
                    FlatButton {
                        text: qsTr("Copy example")
                        onClicked: c.copy("curl -H 'Authorization: Bearer " + c.apiToken +
                                          "' -d '{\"to\":\"NAME\",\"text\":\"hello\"}' http://127.0.0.1:53380/v1/send")
                    }
                }
            }
        }
    }
}
