import QtQuick
import QtQuick.Layouts

// One transfer: what, with whom, how far, and how fast — live MB/s and Mbps
// while it moves, and time left.
Rectangle {
    id: row

    required property string transferId
    required property string peerName
    required property bool outgoing
    required property string name
    required property int fileCount
    required property real progress
    required property string phase
    required property string sizeText
    required property string speedText
    required property string etaText
    required property string stateText
    required property bool isFolder

    readonly property bool moving: phase === "active"
    readonly property bool finished: phase === "done"
    readonly property bool stopped: phase === "declined" || phase === "cancelled" || phase === "failed"

    height: 104
    radius: theme.radius
    color: Qt.rgba(1, 1, 1, theme.light ? 0.4 : 0.045)
    border.width: 1
    border.color: moving ? theme.alpha(theme.accentColor, 0.4) : Qt.rgba(1, 1, 1, theme.light ? 0.7 : 0.08)
    Behavior on border.color { ColorAnimation { duration: 200 } }

    RowLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 14

        Rectangle {
            Layout.alignment: Qt.AlignTop
            width: 46; height: 46
            radius: Math.min(theme.radius, 12)
            color: theme.alpha(row.finished ? theme.green : row.stopped ? theme.foreground : theme.accentColor, 0.16)

            Text {
                anchors.centerIn: parent
                text: row.isFolder ? "\u{f024b}" : "\u{f0214}"
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 22
                color: row.finished ? theme.green : row.stopped ? theme.alpha(theme.foreground, 0.5) : theme.accentColor
            }
            Rectangle {
                width: 20; height: 20; radius: 10
                x: parent.width - 14; y: parent.height - 14
                color: theme.background
                border.width: 1
                border.color: Qt.rgba(1, 1, 1, 0.12)
                Text {
                    anchors.centerIn: parent
                    text: row.outgoing ? "\u{f005d}" : "\u{f0045}"
                    font.family: "JetBrainsMono Nerd Font"
                    font.pixelSize: 12
                    color: theme.foreground
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 7

            RowLayout {
                Layout.fillWidth: true
                Text {
                    Layout.fillWidth: true
                    text: row.name
                    elide: Text.ElideMiddle
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    color: theme.foreground
                }
                Text {
                    text: row.sizeText
                    font.pixelSize: 12
                    color: theme.alpha(theme.foreground, 0.6)
                }
            }

            // The track. The fill glides between updates and a glint sweeps
            // across it while bytes are moving.
            Rectangle {
                id: track
                Layout.fillWidth: true
                height: 6
                radius: 3
                color: Qt.rgba(1, 1, 1, theme.light ? 0.5 : 0.08)
                clip: true

                Rectangle {
                    id: fill
                    height: parent.height
                    radius: 3
                    width: Math.max(row.progress > 0 ? 6 : 0, track.width * Math.min(1, row.progress))
                    Behavior on width { NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0; color: row.finished ? theme.green : theme.accentColor }
                        GradientStop { position: 1; color: Qt.lighter(row.finished ? theme.green : theme.accentColor, 1.25) }
                    }
                    opacity: row.stopped ? 0.4 : 1

                    Rectangle {
                        width: 60
                        height: parent.height
                        visible: row.moving
                        gradient: Gradient {
                            orientation: Gradient.Horizontal
                            GradientStop { position: 0; color: Qt.rgba(1, 1, 1, 0) }
                            GradientStop { position: 0.5; color: Qt.rgba(1, 1, 1, 0.55) }
                            GradientStop { position: 1; color: Qt.rgba(1, 1, 1, 0) }
                        }
                        NumberAnimation on x {
                            running: row.moving && row.visible
                            loops: Animation.Infinite
                            from: -60; to: Math.max(fill.width, 60)
                            duration: 1400
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Text {
                    Layout.fillWidth: true
                    text: (row.outgoing ? qsTr("To %1") : qsTr("From %1")).arg(row.peerName) + " · " + row.stateText
                    elide: Text.ElideRight
                    font.pixelSize: 12
                    color: row.phase === "failed" ? theme.red : theme.alpha(theme.foreground, 0.65)
                }
                Text {
                    visible: row.speedText.length > 0
                    text: "\u{f04c5} " + row.speedText
                    font.family: "JetBrainsMono Nerd Font"
                    font.pixelSize: 12
                    font.weight: Font.Bold
                    font.features: { "tnum": 1 }
                    color: theme.foreground
                }
                Text {
                    visible: row.etaText.length > 0
                    text: row.etaText
                    font.pixelSize: 12
                    color: theme.alpha(theme.foreground, 0.6)
                }
            }
        }

        RowLayout {
            spacing: 6
            Layout.alignment: Qt.AlignVCenter

            GlassButton {
                visible: !row.outgoing && row.phase === "incoming"
                accent: true; glyph: "\u{f01da}"; text: qsTr("Accept")
                onClicked: backend.accept(row.transferId)
            }
            GlassButton {
                visible: !row.outgoing && row.phase === "incoming"
                text: qsTr("Decline")
                onClicked: backend.decline(row.transferId)
            }
            GlassButton {
                visible: !row.outgoing && row.phase === "active"
                glyph: "\u{f03e4}"
                onClicked: backend.pause(row.transferId)
            }
            GlassButton {
                visible: !row.outgoing && (row.phase === "paused" || row.phase === "failed")
                glyph: "\u{f040a}"
                onClicked: backend.resume(row.transferId)
            }
            GlassButton {
                visible: row.finished || (row.outgoing && !row.stopped)
                glyph: "\u{f0770}"
                onClicked: backend.openFolder(row.transferId)
            }
            GlassButton {
                visible: (row.outgoing && (row.phase === "waiting" || row.phase === "active"))
                         || (!row.outgoing && (row.phase === "active" || row.phase === "paused" || row.phase === "failed"))
                danger: true; glyph: "\u{f0156}"
                onClicked: backend.cancel(row.transferId)
            }
        }
    }
}
