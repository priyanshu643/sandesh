import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia

// Watching someone's stream, or playing your own video or song for
// everyone: over the whole window, or minimized to a small card.
Item {
    id: overlay

    signal fullScreenToggled()

    readonly property var live: backend.live
    readonly property bool watching: live.watching.length > 0
    readonly property bool playing: live.mode === "video" || live.mode === "music"
    readonly property bool active: watching || playing
    readonly property bool music: watching ? live.watchingKind === "music" : live.mode === "music"
    readonly property var player: live.player
    property bool minimized: false
    readonly property bool small: minimized

    onActiveChanged: if (!active) minimized = false

    function clock(ms) {
        const s = Math.floor(ms / 1000)
        const m = Math.floor(s / 60)
        return m >= 60 ? Math.floor(m / 60) + ":" + String(m % 60).padStart(2, "0") + ":" + String(s % 60).padStart(2, "0")
                       : m + ":" + String(s % 60).padStart(2, "0")
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        enabled: overlay.active && !overlay.small
    }

    Rectangle {
        id: card

        readonly property real smallWidth: 320
        readonly property real smallHeight: overlay.music ? 64 : 244
        property point corner: Qt.point(overlay.width - smallWidth - 20, overlay.height - smallHeight - 90)

        x: overlay.small ? Math.max(8, Math.min(corner.x, overlay.width - width - 8)) : 0
        y: overlay.small ? Math.max(8, Math.min(corner.y, overlay.height - height - 8)) : 0
        width: overlay.small ? smallWidth : overlay.width
        height: overlay.small ? smallHeight : overlay.height
        radius: overlay.small ? theme.radius : 0
        color: overlay.small ? theme.surface : "black"
        border.width: overlay.small ? 1 : 0
        border.color: theme.line
        clip: true
        opacity: overlay.active ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 200 } }

        MouseArea {
            anchors.fill: parent
            drag.target: overlay.small ? card : null
            cursorShape: overlay.small ? Qt.PointingHandCursor : Qt.ArrowCursor
            onReleased: if (overlay.small) card.corner = Qt.point(card.x, card.y)
            onClicked: if (overlay.small) overlay.minimized = false
            onDoubleClicked: if (!overlay.small && !overlay.music) overlay.fullScreenToggled()
        }

        // Theirs.
        VideoOutput {
            id: remote
            anchors.fill: parent
            anchors.bottomMargin: overlay.small ? 64 : 0
            fillMode: VideoOutput.PreserveAspectFit
            visible: overlay.watching && !overlay.music
            Component.onCompleted: overlay.live.setRemoteSink(remote.videoSink)
        }
        // Yours, as it plays.
        VideoOutput {
            id: local
            anchors.fill: parent
            anchors.bottomMargin: overlay.small ? 64 : 0
            fillMode: VideoOutput.PreserveAspectFit
            visible: overlay.playing && !overlay.watching && !overlay.music
            Component.onCompleted: overlay.live.setLocalSink(local.videoSink)
        }

        // A song, or a stream that hasn't sent a picture yet.
        ColumnLayout {
            anchors.centerIn: parent
            anchors.verticalCenterOffset: -30
            spacing: 12
            visible: !overlay.small && (overlay.music || (overlay.watching && !overlay.live.watchingPicture))
            Text {
                Layout.alignment: Qt.AlignHCenter
                text: overlay.music ? "\u{f075a}" : "\u{f0567}"
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 72
                color: theme.accentColor
            }
            Text {
                Layout.alignment: Qt.AlignHCenter
                text: overlay.watching ? overlay.live.watchingTitle : overlay.live.title
                font.pixelSize: 22
                font.weight: Font.Bold
                color: "white"
            }
            Text {
                Layout.alignment: Qt.AlignHCenter
                text: overlay.watching ? (overlay.live.watchingPicture || overlay.music ? overlay.live.watchingHost : qsTr("Connecting…"))
                                       : qsTr("Playing for %1").arg(overlay.live.audienceText)
                font.pixelSize: 14
                color: "#bbbbbb"
            }
        }

        // Top bar: what it is, and the way out.
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 64
            visible: !overlay.small
            gradient: Gradient {
                GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.7) }
                GradientStop { position: 1; color: "transparent" }
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 10

                FlatButton {
                    glyph: "\u{f0294}"
                    glyphSize: 18
                    text: qsTr("Minimize")
                    onClicked: overlay.minimized = true
                }
                Rectangle {
                    width: liveText.implicitWidth + 16
                    height: 22
                    radius: 4
                    color: theme.red
                    Text {
                        id: liveText
                        anchors.centerIn: parent
                        text: qsTr("LIVE")
                        font.pixelSize: 11
                        font.weight: Font.Bold
                        color: "white"
                    }
                }
                Text {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: overlay.watching ? overlay.live.watchingTitle + " · " + overlay.live.watchingHost
                                           : overlay.live.title + " · " + qsTr("%n watching", "", overlay.live.viewers)
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    color: "white"
                }
                Text {
                    text: "\u{f057e}"
                    font.family: "JetBrainsMono Nerd Font"
                    font.pixelSize: 18
                    color: "white"
                    visible: overlay.watching
                }
                Slider {
                    visible: overlay.watching
                    Layout.preferredWidth: 120
                    from: 0; to: 1
                    value: overlay.live.volume
                    onMoved: overlay.live.volume = value
                }
                FlatButton {
                    visible: !overlay.music
                    glyph: "\u{f0293}"
                    glyphSize: 17
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Full screen (double-click)")
                    onClicked: overlay.fullScreenToggled()
                }
                FlatButton {
                    filled: true
                    text: overlay.watching ? qsTr("Leave") : qsTr("Stop")
                    onClicked: overlay.watching ? overlay.live.leave() : overlay.live.stop()
                }
            }
        }

        // Your own video or song: play, pause and seek. Everyone watching
        // follows along.
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 72
            visible: !overlay.small && overlay.playing && !overlay.watching
            gradient: Gradient {
                GradientStop { position: 0; color: "transparent" }
                GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.75) }
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 12
                FlatButton {
                    glyph: overlay.player.playbackState === MediaPlayer.PlayingState ? "\u{f03e4}" : "\u{f040a}"
                    glyphSize: 18
                    onClicked: overlay.live.togglePause()
                }
                Text {
                    text: overlay.clock(overlay.player.position)
                    font.pixelSize: 12
                    font.features: { "tnum": 1 }
                    color: "white"
                }
                Slider {
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(1, overlay.player.duration)
                    value: overlay.player.position
                    onMoved: overlay.live.seek(value)
                }
                Text {
                    text: overlay.clock(overlay.player.duration)
                    font.pixelSize: 12
                    font.features: { "tnum": 1 }
                    color: "white"
                }
            }
        }

        // The small card's bottom row.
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
                    text: overlay.watching ? overlay.live.watchingTitle : overlay.live.title
                    elide: Text.ElideRight
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    color: theme.foreground
                }
                Text {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: overlay.watching ? overlay.live.watchingHost : qsTr("%n watching", "", overlay.live.viewers)
                    font.pixelSize: 12
                    color: theme.subtle
                }
            }
            FlatButton {
                visible: overlay.playing && !overlay.watching
                size: 38
                glyph: overlay.player.playbackState === MediaPlayer.PlayingState ? "\u{f03e4}" : "\u{f040a}"
                glyphSize: 17
                onClicked: overlay.live.togglePause()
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
                glyph: "\u{f0156}"
                glyphSize: 17
                onClicked: overlay.watching ? overlay.live.leave() : overlay.live.stop()
            }
        }
    }
}
