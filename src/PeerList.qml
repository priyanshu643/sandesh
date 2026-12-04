import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The sidebar: you, then everyone on the network and everyone you've talked
// to. The selection is a liquid pill whose two edges spring at different
// rates, so it stretches toward the next chat and settles into place.
GlassPanel {
    id: panel

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Rectangle {
                width: 34; height: 34
                radius: Math.min(theme.radius, 17)
                color: theme.accentColor
                Text {
                    anchors.centerIn: parent
                    text: "\u{f0361}"
                    font.family: "JetBrainsMono Nerd Font"
                    font.pixelSize: 18
                    color: theme.accentForeground
                }
            }
            ColumnLayout {
                spacing: 0
                Layout.fillWidth: true
                Text {
                    text: "Sandesh"
                    font.pixelSize: 17
                    font.weight: Font.DemiBold
                    color: theme.foreground
                }
                Text {
                    Layout.fillWidth: true
                    text: backend.myName
                    elide: Text.ElideRight
                    font.pixelSize: 12
                    color: theme.alpha(theme.foreground, 0.6)
                }
            }
            Rectangle {
                height: 22
                width: onlineText.implicitWidth + 20
                radius: Math.min(theme.radius, 11)
                color: theme.alpha(theme.green, backend.onlineCount > 0 ? 0.16 : 0.0)
                border.width: 1
                border.color: theme.alpha(backend.onlineCount > 0 ? theme.green : theme.foreground, 0.3)
                Text {
                    id: onlineText
                    anchors.centerIn: parent
                    text: qsTr("%n online", "", backend.onlineCount)
                    font.pixelSize: 11
                    color: backend.onlineCount > 0 ? theme.green : theme.alpha(theme.foreground, 0.55)
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: Qt.rgba(1, 1, 1, theme.light ? 0.5 : 0.07)
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 2
            model: backend.peers
            currentIndex: backend.currentIndex
            highlightFollowsCurrentItem: false
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            highlight: Rectangle {
                id: pill
                readonly property Item target: list.currentItem
                property real lead: target ? target.y : 0
                property real trail: target ? target.y : 0
                Behavior on lead { SpringAnimation { spring: 5.5; damping: 0.4; epsilon: 0.2 } }
                Behavior on trail { SpringAnimation { spring: 2.8; damping: 0.34; epsilon: 0.2 } }

                visible: target !== null
                width: list.width
                y: Math.min(lead, trail)
                height: (target ? target.height : 0) + Math.abs(lead - trail)
                radius: theme.radius
                color: theme.alpha(theme.accentColor, theme.light ? 0.22 : 0.16)
                border.width: 1
                border.color: theme.alpha(theme.accentColor, 0.45)

                Rectangle {
                    x: Math.max(pill.radius, 8); width: parent.width - 2 * x
                    y: 1; height: 1
                    color: Qt.rgba(1, 1, 1, 0.22)
                }
            }

            delegate: Item {
                id: row
                required property int index
                required property string peerId
                required property string label
                required property string initials
                required property string lastText
                required property string lastTime
                required property int unread
                required property bool online
                required property int colorIndex

                width: list.width
                height: 62

                Rectangle {
                    anchors.fill: parent
                    radius: theme.radius
                    color: Qt.rgba(1, 1, 1, hover.hovered && row.index !== list.currentIndex ? (theme.light ? 0.25 : 0.04) : 0)
                    Behavior on color { ColorAnimation { duration: 120 } }
                }

                HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: { backend.selectPeer(row.peerId); ApplicationWindow.window.focusComposer() } }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 12

                    Avatar {
                        initials: row.initials
                        colorIndex: row.colorIndex
                        online: row.online
                        size: 40
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3

                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                Layout.fillWidth: true
                                text: row.label
                                elide: Text.ElideRight
                                font.pixelSize: 14
                                font.weight: row.unread > 0 ? Font.Bold : Font.Medium
                                color: theme.foreground
                            }
                            Text {
                                text: row.lastTime
                                font.pixelSize: 11
                                color: row.unread > 0 ? theme.accentColor : theme.alpha(theme.foreground, 0.5)
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                Layout.fillWidth: true
                                text: row.lastText.length > 0 ? row.lastText
                                      : row.online ? qsTr("On this network") : qsTr("Not around")
                                elide: Text.ElideRight
                                maximumLineCount: 1
                                font.pixelSize: 12
                                color: theme.alpha(theme.foreground, row.unread > 0 ? 0.85 : 0.55)
                            }
                            Rectangle {
                                visible: row.unread > 0
                                height: 18
                                width: Math.max(18, unreadText.implicitWidth + 10)
                                radius: 9
                                color: theme.accentColor
                                Text {
                                    id: unreadText
                                    anchors.centerIn: parent
                                    text: row.unread > 99 ? "99+" : row.unread
                                    font.pixelSize: 11
                                    font.weight: Font.Bold
                                    color: theme.accentForeground
                                }
                            }
                        }
                    }
                }
            }

            add: Transition {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 220 }
                NumberAnimation { property: "x"; from: -20; to: 0; duration: 380; easing.type: Easing.OutBack }
            }
            move: Transition {
                NumberAnimation { property: "y"; duration: 320; easing.type: Easing.OutBack; easing.overshoot: 1.2 }
            }
            displaced: Transition {
                NumberAnimation { property: "y"; duration: 320; easing.type: Easing.OutCubic }
                NumberAnimation { property: "opacity"; to: 1; duration: 200 }
                NumberAnimation { property: "x"; to: 0; duration: 200 }
            }
        }
    }

    // Nobody yet: a slow ripple says Sandesh is listening. It only runs while
    // it's visible.
    Column {
        anchors.centerIn: parent
        anchors.verticalCenterOffset: 30
        width: parent.width - 48
        spacing: 14
        visible: list.count === 0

        Item {
            width: 72; height: 72
            anchors.horizontalCenter: parent.horizontalCenter

            Repeater {
                model: 2
                Rectangle {
                    required property int index
                    anchors.centerIn: parent
                    width: 72; height: 72; radius: 36
                    color: "transparent"
                    border.width: 2
                    border.color: theme.accentColor
                    opacity: 0
                    SequentialAnimation on scale {
                        running: list.count === 0 && panel.visible
                        loops: Animation.Infinite
                        PauseAnimation { duration: index * 1100 }
                        NumberAnimation { from: 0.3; to: 1.0; duration: 2200; easing.type: Easing.OutCubic }
                    }
                    SequentialAnimation on opacity {
                        running: list.count === 0 && panel.visible
                        loops: Animation.Infinite
                        PauseAnimation { duration: index * 1100 }
                        NumberAnimation { from: 0.8; to: 0; duration: 2200; easing.type: Easing.OutCubic }
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                text: "\u{f05a9}"
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 26
                color: theme.accentColor
            }
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: qsTr("Looking for people on this network…")
            font.pixelSize: 14
            font.weight: Font.Medium
            color: theme.foreground
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: qsTr("Friends show up here when they open Sandesh on the same Wi-Fi.")
            font.pixelSize: 12
            color: theme.alpha(theme.foreground, 0.55)
        }
    }
}
