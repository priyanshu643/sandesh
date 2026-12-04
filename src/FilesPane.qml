import QtQuick
import QtQuick.Controls

// Every file sent and received, newest first, with live speeds.
GlassPanel {
    id: pane

    ListView {
        id: list
        anchors.fill: parent
        anchors.margins: 14
        clip: true
        spacing: 10
        model: backend.transfers
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        delegate: TransferRow { width: list.width }

        add: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 200 }
            NumberAnimation { property: "scale"; from: 0.92; to: 1; duration: 380; easing.type: Easing.OutBack }
        }
        displaced: Transition {
            NumberAnimation { property: "y"; duration: 280; easing.type: Easing.OutCubic }
            NumberAnimation { properties: "opacity,scale"; to: 1; duration: 200 }
        }
    }

    Column {
        anchors.centerIn: parent
        spacing: 8
        visible: list.count === 0
        width: Math.min(parent.width - 60, 380)

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "\u{f0552}"
            font.family: "JetBrainsMono Nerd Font"
            font.pixelSize: 50
            color: theme.alpha(theme.accentColor, 0.8)
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("No files yet")
            font.pixelSize: 16
            font.weight: Font.Medium
            color: theme.foreground
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: qsTr("Files and folders you send or receive show up here with their speed. They go straight between computers, as fast as your Wi-Fi allows.")
            font.pixelSize: 12
            color: theme.alpha(theme.foreground, 0.55)
        }
    }
}
