import QtQuick
import QtQuick.Layouts
import QtMultimedia

// A call, over the whole window: their video (or their initials), yours in
// a corner, and the buttons. Incoming calls ring here with Answer/Decline.
// Minimized, it shrinks to a small card in the corner, so you can keep
// chatting (or close the window) while the call goes on.
Item {
    id: overlay

    readonly property var call: backend.call
    readonly property bool active: call.state !== "idle"
    readonly property bool incoming: call.state === "ringing"
    property bool minimized: false
    readonly property bool small: minimized && !incoming
    readonly property string initials: {
        const words = call.peerName.split(" ").filter(w => w.length > 0)
        return words.slice(0, 2).map(w => w[0].toUpperCase()).join("") || "?"
    }

    onActiveChanged: if (!active) minimized = false

    // Swallow clicks so nothing underneath reacts, unless minimized.
    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        enabled: overlay.active && !overlay.small
    }

    Rectangle {
        id: card

        readonly property real smallWidth: 300
        readonly property real smallHeight: overlay.call.remoteVideo ? 230 : 64
        property point corner: Qt.point(overlay.width - smallWidth - 20, 72)

        x: overlay.small ? Math.max(8, Math.min(corner.x, overlay.width - width - 8)) : 0
        y: overlay.small ? Math.max(8, Math.min(corner.y, overlay.height - height - 8)) : 0
        width: overlay.small ? smallWidth : overlay.width
        height: overlay.small ? smallHeight : overlay.height
        radius: overlay.small ? theme.radius : 0
        color: overlay.small ? theme.surface : theme.background
        border.width: overlay.small ? 1 : 0
        border.color: theme.line
        clip: true
        opacity: overlay.active ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 200 } }
        Behavior on width { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
        Behavior on height { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }

        // Drag the small card anywhere; click it to open the call again.
        MouseArea {
            anchors.fill: parent
            enabled: overlay.small
            drag.target: overlay.small ? card : null
            cursorShape: Qt.PointingHandCursor
            onReleased: card.corner = Qt.point(card.x, card.y)
            onClicked: overlay.minimized = false
        }

        VideoOutput {
            id: remote
            anchors.fill: parent
            anchors.bottomMargin: overlay.small ? 64 : 0
            fillMode: overlay.small ? VideoOutput.PreserveAspectCrop : VideoOutput.PreserveAspectFit
            visible: overlay.call.remoteVideo
            Component.onCompleted: overlay.call.setRemoteSink(remote.videoSink)
        }

        // Voice call, or video that hasn't started: who you're talking to.
        ColumnLayout {
            anchors.centerIn: parent
            anchors.verticalCenterOffset: -40
            spacing: 14
            visible: !overlay.call.remoteVideo && !overlay.small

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
            visible: !overlay.small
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
                text: overlay.statusText(true)
            }
        }

        // You, in the corner.
        Rectangle {
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: overlay.small ? 8 : 20
            width: overlay.small ? 84 : 220
            height: overlay.small ? 48 : 124
            radius: theme.radius
            color: theme.surface
            border.width: 1
            border.color: theme.line
            clip: true
            visible: overlay.call.video && overlay.call.cameraOn && overlay.call.state !== "ringing"
                     && (!overlay.small || overlay.call.remoteVideo)
            VideoOutput {
                id: local
                anchors.fill: parent
                fillMode: VideoOutput.PreserveAspectCrop
                Component.onCompleted: overlay.call.setLocalSink(local.videoSink)
            }
        }

        // The small card's bottom row: who, how long, and the main buttons.
        RowLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 64
            anchors.leftMargin: 14
            anchors.rightMargin: 10
            spacing: 6
            visible: overlay.small

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Text {
                    Layout.fillWidth: true
                    text: overlay.call.peerName
                    elide: Text.ElideRight
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    color: theme.foreground
                }
                Text {
                    text: overlay.statusText(false)
                    font.pixelSize: 12
                    font.features: { "tnum": 1 }
                    color: theme.subtle
                }
            }
            FlatButton {
                size: 38
                glyph: overlay.call.muted ? "\u{f036d}" : "\u{f036c}"
                glyphSize: 17
                onClicked: overlay.call.toggleMute()
            }
            FlatButton {
                size: 38
                glyph: "\u{f0293}"
                glyphSize: 17
                onClicked: overlay.minimized = false
            }
            FlatButton {
                size: 38
                filled: true
                glyph: "\u{f03f5}"
                glyphSize: 17
                onClicked: overlay.call.hangUp()
            }
        }

        // Minimize, top left of the full call.
        FlatButton {
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.margins: 20
            visible: !overlay.small && !overlay.incoming && overlay.active
            glyph: "\u{f0294}"
            glyphSize: 18
            text: qsTr("Minimize")
            onClicked: overlay.minimized = true
        }

        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 36
            spacing: 18
            visible: !overlay.small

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

    function statusText(withName) {
        switch (call.state) {
        case "calling": return qsTr("Calling…")
        case "ringing": return call.video ? qsTr("Video call") : qsTr("Voice call")
        case "connecting": return qsTr("Connecting…")
        case "live": return (withName && call.remoteVideo ? call.peerName + " · " : "") + call.duration
        default: return call.message
        }
    }
}
