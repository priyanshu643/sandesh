import QtQuick
import QtQuick.Layouts
import QtMultimedia

// A call, over the whole window: their video (or their initials), yours in
// a corner, and the buttons. Incoming calls ring here with Answer/Decline.
Rectangle {
    id: overlay

    readonly property var call: backend.call
    readonly property bool incoming: call.state === "ringing"
    readonly property string initials: {
        const words = call.peerName.split(" ").filter(w => w.length > 0)
        return words.slice(0, 2).map(w => w[0].toUpperCase()).join("") || "?"
    }

    color: theme.background
    opacity: call.state !== "idle" ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: 200 } }

    // Swallow clicks so nothing underneath reacts.
    MouseArea { anchors.fill: parent; hoverEnabled: true }

    VideoOutput {
        id: remote
        anchors.fill: parent
        fillMode: VideoOutput.PreserveAspectFit
        visible: overlay.call.remoteVideo
        Component.onCompleted: overlay.call.setRemoteSink(remote.videoSink)
    }

    // Voice call, or video that hasn't started: who you're talking to.
    ColumnLayout {
        anchors.centerIn: parent
        anchors.verticalCenterOffset: -40
        spacing: 14
        visible: !overlay.call.remoteVideo

        Rectangle {
            Layout.alignment: Qt.AlignHCenter
            width: 112; height: 112; radius: 56
            color: theme.alpha(theme.accentColor, 0.18)
            Text {
                anchors.centerIn: parent
                text: overlay.initials
                font.pixelSize: 40
                font.weight: Font.Bold
                color: theme.accentColor
            }
            // Rings while it's ringing.
            Rectangle {
                anchors.centerIn: parent
                width: parent.width; height: width; radius: width / 2
                color: "transparent"
                border.width: 2
                border.color: theme.accentColor
                opacity: 0
                SequentialAnimation on scale {
                    running: overlay.call.state === "ringing" || overlay.call.state === "calling"
                    loops: Animation.Infinite
                    NumberAnimation { from: 1; to: 1.6; duration: 1400; easing.type: Easing.OutCubic }
                }
                SequentialAnimation on opacity {
                    running: overlay.call.state === "ringing" || overlay.call.state === "calling"
                    loops: Animation.Infinite
                    NumberAnimation { from: 0.8; to: 0; duration: 1400; easing.type: Easing.OutCubic }
                }
            }
        }
        Text {
            Layout.alignment: Qt.AlignHCenter
            text: overlay.call.peerName
            font.pixelSize: 24
            font.weight: Font.Bold
            color: theme.foreground
        }
    }

    // State, over the video or under the name.
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        y: overlay.call.remoteVideo ? 20 : parent.height / 2 + 50
        width: status.implicitWidth + 28
        height: 30
        radius: 15
        color: theme.alpha(theme.surface, 0.9)
        Text {
            id: status
            anchors.centerIn: parent
            font.pixelSize: 13
            font.features: { "tnum": 1 }
            color: theme.foreground
            text: {
                switch (overlay.call.state) {
                case "calling": return qsTr("Calling…")
                case "ringing": return overlay.call.video ? qsTr("Video call") : qsTr("Voice call")
                case "connecting": return qsTr("Connecting…")
                case "live": return (overlay.call.remoteVideo ? overlay.call.peerName + " · " : "") + overlay.call.duration
                default: return overlay.call.message
                }
            }
        }
    }

    // You, in the corner.
    Rectangle {
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 20
        width: 220; height: 124
        radius: theme.radius
        color: theme.surface
        border.width: 1
        border.color: theme.line
        clip: true
        visible: overlay.call.video && overlay.call.cameraOn && overlay.call.state !== "ringing"
        VideoOutput {
            id: local
            anchors.fill: parent
            fillMode: VideoOutput.PreserveAspectCrop
            Component.onCompleted: overlay.call.setLocalSink(local.videoSink)
        }
    }

    Row {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 36
        spacing: 18

        FlatButton {
            visible: overlay.incoming
            size: 60
            accent: true
            glyph: overlay.call.video ? "\u{f0567}" : "\u{f03f2}"
            glyphSize: 24
            text: qsTr("Answer")
            onClicked: overlay.call.accept()
        }
        FlatButton {
            visible: !overlay.incoming
            size: 60
            glyph: overlay.call.muted ? "\u{f036d}" : "\u{f036c}"
            glyphSize: 24
            onClicked: overlay.call.toggleMute()
        }
        FlatButton {
            visible: !overlay.incoming && overlay.call.video
            size: 60
            glyph: overlay.call.cameraOn ? "\u{f0567}" : "\u{f0568}"
            glyphSize: 24
            onClicked: overlay.call.toggleCamera()
        }
        FlatButton {
            size: 60
            filled: true
            glyph: "\u{f03f5}"
            glyphSize: 24
            text: overlay.incoming ? qsTr("Decline") : ""
            onClicked: overlay.call.hangUp()
        }
    }
}
