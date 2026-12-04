import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia

// Someone's screen, after they allowed it. When they let you control it,
// your mouse and keys here act on their computer.
Item {
    id: overlay

    signal fullScreenToggled()

    readonly property var remote: backend.remote
    readonly property bool shown: remote.state === "open" && remote.what !== "terminal"
    readonly property bool control: remote.what === "control"

    visible: shown
    onShownChanged: if (shown && control) keys.forceActiveFocus()

    Rectangle { anchors.fill: parent; color: "black" }

    VideoOutput {
        id: screen
        anchors.fill: parent
        anchors.topMargin: 52
        fillMode: VideoOutput.PreserveAspectFit
        Component.onCompleted: overlay.remote.setSink(screen.videoSink)

        // Where the picture actually is inside the box (it keeps its shape).
        function toScreen(mx, my) {
            const r = screen.contentRect
            return Qt.point((mx - r.x) / r.width, (my - r.y) / r.height)
        }

        MouseArea {
            anchors.fill: parent
            enabled: overlay.control
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
            cursorShape: overlay.control ? Qt.CrossCursor : Qt.ArrowCursor
            function which(b) { return b === Qt.RightButton ? 2 : b === Qt.MiddleButton ? 3 : 1 }
            onPositionChanged: (mouse) => { const p = screen.toScreen(mouse.x, mouse.y); overlay.remote.pointer(p.x, p.y) }
            onPressed: (mouse) => {
                keys.forceActiveFocus()
                const p = screen.toScreen(mouse.x, mouse.y)
                overlay.remote.pointer(p.x, p.y)
                overlay.remote.button(which(mouse.button), true)
            }
            onReleased: (mouse) => overlay.remote.button(which(mouse.button), false)
            onWheel: (wheel) => overlay.remote.scroll(-wheel.angleDelta.y / 120)
        }
    }

    Item {
        id: keys
        focus: overlay.shown && overlay.control
        Keys.onPressed: (event) => {
            overlay.remote.key(event.key, event.modifiers, event.text)
            event.accepted = true
        }
    }

    Column {
        anchors.centerIn: parent
        spacing: 10
        visible: !overlay.remote.picture
        BusyIndicator { anchors.horizontalCenter: parent.horizontalCenter; running: parent.visible }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Connecting to %1's screen…").arg(overlay.remote.peerName)
            color: "white"
            font.pixelSize: 14
        }
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        height: 52
        color: theme.surface
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 14
            anchors.rightMargin: 10
            spacing: 10
            Text {
                text: overlay.control ? "\u{f037d}" : "\u{f0208}"
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 18
                color: theme.accentColor
            }
            Text {
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: overlay.control ? qsTr("Controlling %1's screen · your mouse and keys work there").arg(overlay.remote.peerName)
                                      : qsTr("Seeing %1's screen").arg(overlay.remote.peerName)
                font.pixelSize: 14
                font.weight: Font.DemiBold
                color: theme.foreground
            }
            FlatButton {
                glyph: "\u{f0293}"
                glyphSize: 17
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Full screen")
                onClicked: overlay.fullScreenToggled()
            }
            FlatButton { filled: true; text: qsTr("End"); onClicked: overlay.remote.end() }
        }
    }
}
