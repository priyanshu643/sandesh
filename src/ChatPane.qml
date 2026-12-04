import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

// The open conversation and the composer. Drop files or folders anywhere on
// it to offer them (to everyone, in a group).
Item {
    id: pane

    function focusComposer() { composer.forceActiveFocus() }

    function send() {
        if (composer.text.trim().length === 0)
            return
        backend.sendText(composer.text)
        composer.clear()
    }

    // No chat open yet.
    Column {
        anchors.centerIn: parent
        spacing: 10
        visible: backend.currentPeer === ""
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "\u{f0b79}"
            font.family: "JetBrainsMono Nerd Font"
            font.pixelSize: 54
            color: theme.accentColor
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Pick someone to chat with")
            font.pixelSize: 16
            font.weight: Font.DemiBold
            color: theme.foreground
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Or make a group with the button at the top of the list.")
            font.pixelSize: 12
            color: theme.subtle
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10
        visible: backend.currentPeer !== ""

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ListView {
                id: messages
                anchors.fill: parent
                anchors.margins: 4
                clip: true
                model: backend.messages
                // The model is newest-first; drawing bottom to top puts the
                // newest at the bottom with no scrolling on open.
                verticalLayoutDirection: ListView.BottomToTop
                boundsBehavior: Flickable.StopAtBounds
                reuseItems: true
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                delegate: ChatBubble { width: messages.width - 8 }

                add: Transition {
                    NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 160 }
                    NumberAnimation { property: "scale"; from: 0.9; to: 1; duration: 260; easing.type: Easing.OutCubic }
                }
                // A message arriving mid-animation interrupts the one before
                // it; finish its fade and scale here so it never sticks.
                addDisplaced: Transition {
                    NumberAnimation { property: "y"; duration: 220; easing.type: Easing.OutCubic }
                    NumberAnimation { properties: "opacity,scale"; to: 1; duration: 160 }
                }
            }

            Column {
                anchors.centerIn: parent
                spacing: 6
                visible: messages.count === 0
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: backend.currentIsGroup ? qsTr("Say hi to the group") : qsTr("Say hi to %1").arg(backend.currentName)
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    color: theme.foreground
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Or drop a file or folder here to send it.")
                    font.pixelSize: 12
                    color: theme.subtle
                }
            }

            DropArea {
                id: drop
                anchors.fill: parent
                onDropped: (event) => {
                    if (event.hasUrls) {
                        backend.sendUrls(event.urls)
                        event.acceptProposedAction()
                    }
                }
            }

            Rectangle {
                anchors.fill: parent
                radius: theme.radius
                color: theme.alpha(theme.accentColor, 0.12)
                border.width: 2
                border.color: theme.accentColor
                opacity: drop.containsDrag ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 140 } }
                Text {
                    anchors.centerIn: parent
                    text: qsTr("Drop to send to %1").arg(backend.currentName)
                    font.pixelSize: 16
                    font.weight: Font.Bold
                    color: theme.foreground
                }
            }
        }

        // Blocked: no composer, just a way back.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 46
            visible: backend.currentBlocked
            radius: theme.radius
            color: theme.surface
            border.width: 1
            border.color: theme.line
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 6
                Text {
                    Layout.fillWidth: true
                    text: qsTr("You blocked %1. They can't reach you.").arg(backend.currentName)
                    elide: Text.ElideRight
                    font.pixelSize: 13
                    color: theme.subtle
                }
                FlatButton {
                    text: qsTr("Unblock")
                    onClicked: backend.setBlocked(backend.currentPeer, false)
                }
            }
        }

        // The composer: an outlined box like Khata's, accent when focused.
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            visible: !backend.currentBlocked

            FlatButton {
                Layout.alignment: Qt.AlignBottom
                size: 46
                glyph: "\u{f0415}"
                glyphSize: 20
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Send files (Ctrl+O) or a folder (Ctrl+Shift+O)")
                onClicked: attach.popup()

                Menu {
                    id: attach
                    MenuItem { text: qsTr("Files…"); onTriggered: backend.pickFiles() }
                    MenuItem { text: qsTr("Folder…"); onTriggered: backend.pickFolder() }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(170, Math.max(46, composer.contentHeight + 24))
                Behavior on Layout.preferredHeight { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
                radius: theme.radius
                color: theme.surface
                border.width: composer.activeFocus ? 2 : 1
                border.color: composer.activeFocus ? theme.accentColor : theme.line

                ScrollView {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 8

                    Basic.TextArea {
                        id: composer
                        wrapMode: TextEdit.Wrap
                        font.pixelSize: 14
                        color: theme.foreground
                        selectionColor: theme.alpha(theme.accentColor, 0.5)
                        selectedTextColor: theme.foreground
                        placeholderText: backend.currentIsGroup ? qsTr("Message %1 · Enter to send").arg(backend.currentName)
                            : backend.currentOnline ? qsTr("Message %1 · Enter to send").arg(backend.currentName)
                            : qsTr("%1 isn't around; messages go out when they're back").arg(backend.currentName)
                        placeholderTextColor: theme.subtle
                        background: null
                        topPadding: 12
                        bottomPadding: 12
                        Keys.onPressed: (event) => {
                            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                    && !(event.modifiers & Qt.ShiftModifier)) {
                                pane.send()
                                event.accepted = true
                            }
                        }
                    }
                }
            }

            FlatButton {
                Layout.alignment: Qt.AlignBottom
                size: 46
                accent: true
                text: qsTr("Send")
                enabled: composer.text.trim().length > 0
                onClicked: pane.send()
            }
        }

        Text {
            visible: backend.preparing.length > 0
            Layout.alignment: Qt.AlignHCenter
            text: backend.preparing
            font.pixelSize: 12
            color: theme.subtle
        }
    }
}
