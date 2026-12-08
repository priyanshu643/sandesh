import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The sidebar: you, then your groups and everyone on the network or that
// you've talked to, most recent first.
Panel {
    id: panel

    signal newGroup()
    signal quit()
    signal goLive()
    signal connections()

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Rectangle {
                width: 34; height: 34
                radius: Math.min(theme.radius, 10)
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
                    font.weight: Font.Bold
                    color: theme.foreground
                }
                Text {
                    Layout.fillWidth: true
                    text: backend.myName + " · " + qsTr("%n online", "", backend.onlineCount)
                    elide: Text.ElideRight
                    font.pixelSize: 12
                    color: theme.subtle
                }
            }
            FlatButton {
                glyph: "\u{f0118}"
                glyphSize: 17
                accent: backend.live.mode.length > 0
                ToolTip.visible: hovered
                ToolTip.text: backend.live.mode === "screen" ? qsTr("Stop sharing your screen")
                              : backend.live.mode.length > 0 ? qsTr("You're live")
                              : qsTr("Go live: share your screen, a video or a song")
                onClicked: {
                    if (backend.live.mode === "screen")
                        backend.live.stop()
                    else if (backend.live.mode.length === 0)
                        panel.goLive()
                }
            }
            FlatButton {
                glyph: "\u{f0849}"
                glyphSize: 17
                ToolTip.visible: hovered
                ToolTip.text: qsTr("New group (Ctrl+G)")
                onClicked: panel.newGroup()
            }
            FlatButton {
                id: moreButton
                glyph: "\u{f01d9}"
                glyphSize: 17
                ToolTip.visible: hovered && !moreMenu.visible
                ToolTip.text: qsTr("More")
                onClicked: moreMenu.open()

                Menu {
                    id: moreMenu
                    y: moreButton.height + 4
                    MenuItem {
                        text: qsTr("Connections…")
                        onTriggered: panel.connections()
                    }
                    MenuItem {
                        text: qsTr("Start when I log in")
                        checkable: true
                        checked: keepAlive.startAtLogin
                        onToggled: keepAlive.startAtLogin = checked
                    }
                    MenuSeparator {}
                    MenuItem {
                        text: qsTr("Quit Sandesh")
                        onTriggered: panel.quit()
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: theme.line
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 2
            model: backend.peers
            currentIndex: backend.currentIndex
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            highlightMoveDuration: 220
            highlightMoveVelocity: -1
            highlight: Rectangle {
                width: list.width
                radius: theme.radius
                color: theme.surfaceHigh
                Rectangle {
                    width: 3
                    height: parent.height - 20
                    anchors.verticalCenter: parent.verticalCenter
                    radius: 2
                    color: theme.accentColor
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
                required property bool isGroup
                required property string membersText

                width: list.width
                height: 62

                Rectangle {
                    anchors.fill: parent
                    radius: theme.radius
                    color: hover.hovered && row.index !== list.currentIndex ? theme.alpha(theme.foreground, 0.04) : "transparent"
                }

                HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: { backend.selectPeer(row.peerId); ApplicationWindow.window.focusComposer() } }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 10
                    spacing: 12

                    Avatar {
                        initials: row.initials
                        colorIndex: row.colorIndex
                        online: row.online && !row.isGroup
                        group: row.isGroup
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
                                font.weight: row.unread > 0 ? Font.Bold : Font.DemiBold
                                color: theme.foreground
                            }
                            Text {
                                text: row.lastTime
                                font.pixelSize: 11
                                color: row.unread > 0 ? theme.accentColor : theme.subtle
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                Layout.fillWidth: true
                                text: row.lastText.length > 0 ? row.lastText
                                      : row.isGroup ? row.membersText
                                      : row.online ? qsTr("Online") : qsTr("Not around")
                                elide: Text.ElideRight
                                maximumLineCount: 1
                                font.pixelSize: 12
                                color: row.unread > 0 ? theme.foreground : theme.subtle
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
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 200 }
            }
            move: Transition {
                NumberAnimation { property: "y"; duration: 260; easing.type: Easing.OutCubic }
            }
            displaced: Transition {
                NumberAnimation { property: "y"; duration: 260; easing.type: Easing.OutCubic }
                NumberAnimation { property: "opacity"; to: 1; duration: 160 }
            }
        }
    }

    // Nobody yet: a slow ripple says Sandesh is listening.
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
            font.weight: Font.DemiBold
            color: theme.foreground
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: qsTr("Friends show up here when they open Sandesh on the same Wi-Fi.")
            font.pixelSize: 12
            color: theme.subtle
        }
    }
}
