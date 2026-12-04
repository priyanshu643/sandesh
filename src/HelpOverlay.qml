import QtQuick
import QtQuick.Layouts

// Every shortcut, on ? or F1.
Item {
    id: overlay

    signal dismissed()

    readonly property var shortcuts: [
        ["Enter", qsTr("Send the message")],
        ["Shift+Enter", qsTr("New line")],
        ["Space", qsTr("Start typing")],
        ["Alt+↑ / Alt+↓", qsTr("Previous or next chat")],
        ["Ctrl+1 … 9", qsTr("Jump to a chat")],
        ["Ctrl+O", qsTr("Send files")],
        ["Ctrl+Shift+O", qsTr("Send a folder")],
        ["Ctrl+Tab", qsTr("Switch between Chat and Files")],
        ["Ctrl+G", qsTr("Make a group")],
        ["Ctrl+Shift+C", qsTr("Voice call")],
        ["Ctrl+Shift+V", qsTr("Video call")],
        ["Esc", qsTr("Close this, or stop typing")],
        ["? / F1", qsTr("Show these shortcuts")],
        ["Ctrl+Q", qsTr("Quit (closing the window keeps Sandesh running)")]
    ]

    opacity: visible ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: 160 } }

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, 0.35)
        MouseArea { anchors.fill: parent; onClicked: overlay.dismissed() }
    }

    Panel {
        anchors.centerIn: parent
        width: Math.min(480, parent.width - 48)
        height: grid.implicitHeight + 92

        Text {
            x: 28; y: 24
            text: qsTr("Keyboard shortcuts")
            font.pixelSize: 17
            font.weight: Font.DemiBold
            color: theme.foreground
        }

        GridLayout {
            id: grid
            x: 28; y: 64
            width: parent.width - 56
            columns: 2
            rowSpacing: 9
            columnSpacing: 18

            Repeater {
                model: overlay.shortcuts.length * 2
                Text {
                    required property int index
                    readonly property var pair: overlay.shortcuts[Math.floor(index / 2)]
                    readonly property bool isKey: index % 2 === 0
                    Layout.fillWidth: !isKey
                    text: pair[isKey ? 0 : 1]
                    font.pixelSize: 13
                    font.family: isKey ? "JetBrainsMono Nerd Font" : Qt.application.font.family
                    font.weight: isKey ? Font.DemiBold : Font.Normal
                    color: isKey ? theme.accentColor : theme.foreground
                }
            }
        }
    }
}
