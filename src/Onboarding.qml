import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// First run: just a name. Nothing else is asked, ever.
Item {
    id: onboarding

    function submit() {
        if (nameField.text.trim().length > 0)
            backend.setName(nameField.text)
    }

    onVisibleChanged: if (visible) nameField.forceActiveFocus()

    GlassPanel {
        id: card
        anchors.centerIn: parent
        width: Math.min(440, parent.width - 48)
        height: content.implicitHeight + 64
        raised: true
        strength: 1.6

        scale: onboarding.visible ? 1 : 0.9
        opacity: onboarding.visible ? 1 : 0
        Behavior on scale { SpringAnimation { spring: 3.5; damping: 0.3; epsilon: 0.002 } }
        Behavior on opacity { NumberAnimation { duration: 220 } }

        ColumnLayout {
            id: content
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 32
            spacing: 14

            Rectangle {
                Layout.alignment: Qt.AlignHCenter
                width: 64; height: 64
                radius: Math.min(theme.radius * 2, 32)
                color: theme.accentColor
                Text {
                    anchors.centerIn: parent
                    text: "\u{f0361}"
                    font.family: "JetBrainsMono Nerd Font"
                    font.pixelSize: 32
                    color: theme.accentForeground
                }
                Rectangle {
                    x: Math.max(parent.radius, 8); width: parent.width - 2 * x
                    y: 1; height: 1
                    color: Qt.rgba(1, 1, 1, 0.5)
                }
            }
            Text {
                Layout.alignment: Qt.AlignHCenter
                text: "Sandesh"
                font.pixelSize: 26
                font.weight: Font.Bold
                color: theme.foreground
            }
            Text {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("Chat and send files to people on this Wi-Fi. Nothing goes through the internet, and everything stays on your computer.")
                font.pixelSize: 13
                color: theme.alpha(theme.foreground, 0.65)
            }

            TextField {
                id: nameField
                visible: !backend.broken
                Layout.fillWidth: true
                Layout.topMargin: 8
                placeholderText: qsTr("What should friends call you?")
                maximumLength: 32
                Material.roundedScale: theme.radius
                onAccepted: onboarding.submit()
            }
            GlassButton {
                visible: !backend.broken
                Layout.fillWidth: true
                implicitHeight: 40
                accent: true
                text: qsTr("Start")
                enabled: nameField.text.trim().length > 0
                onClicked: onboarding.submit()
            }
            Text {
                visible: backend.problem.length > 0
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: backend.problem
                font.pixelSize: 12
                color: theme.red
            }
        }
    }
}
