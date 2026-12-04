import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

// The open conversation and the composer. Drop files or folders anywhere on
// it to offer them.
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
            color: theme.alpha(theme.accentColor, 0.8)
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Pick someone to chat with")
            font.pixelSize: 16
            font.weight: Font.Medium
            color: theme.foreground
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Everything stays on this network and on your disk.")
            font.pixelSize: 12
            color: theme.alpha(theme.foreground, 0.55)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 12
        visible: backend.currentPeer !== ""

        GlassPanel {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ListView {
                id: messages
                anchors.fill: parent
                anchors.margins: 14
                clip: true
                model: backend.messages
                // The model is newest-first; drawing bottom to top puts the
                // newest at the bottom with no scrolling on open.
                verticalLayoutDirection: ListView.BottomToTop
                boundsBehavior: Flickable.StopAtBounds
                reuseItems: true
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                delegate: ChatBubble { width: messages.width }

                add: Transition {
                    ParallelAnimation {
                        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 160 }
                        NumberAnimation { property: "scale"; from: 0.82; to: 1; duration: 420; easing.type: Easing.OutBack; easing.overshoot: 1.8 }
                    }
                }
                // A message arriving mid-animation interrupts the one before
                // it; finish its fade and scale here so it never sticks.
                addDisplaced: Transition {
                    NumberAnimation { property: "y"; duration: 260; easing.type: Easing.OutCubic }
                    NumberAnimation { properties: "opacity,scale"; to: 1; duration: 200 }
                }
            }

            Column {
                anchors.centerIn: parent
                spacing: 6
                visible: messages.count === 0
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Say hi to %1").arg(backend.currentName)
                    font.pixelSize: 15
                    font.weight: Font.Medium
                    color: theme.foreground
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Or drop a file or folder here to send it.")
                    font.pixelSize: 12
                    color: theme.alpha(theme.foreground, 0.55)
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
                color: theme.alpha(theme.accentColor, 0.14)
                border.width: 2
                border.color: theme.accentColor
                opacity: drop.containsDrag ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 140 } }
                Text {
                    anchors.centerIn: parent
                    text: qsTr("Drop to send to %1").arg(backend.currentName)
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: theme.foreground
                }
            }
        }

        GlassPanel {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(170, Math.max(52, composer.contentHeight + 26))
            Behavior on Layout.preferredHeight { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }

            RowLayout {
                anchors.fill: parent
                anchors.margins: 9
                spacing: 8

                GlassButton {
                    Layout.alignment: Qt.AlignBottom
                    glyph: "\u{f03e2}"
                    glyphSize: 17
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Send files (Ctrl+O) or a folder (Ctrl+Shift+O)")
                    onClicked: attach.popup()

                    Menu {
                        id: attach
                        MenuItem { text: qsTr("Files…"); onTriggered: backend.pickFiles() }
                        MenuItem { text: qsTr("Folder…"); onTriggered: backend.pickFolder() }
                    }
                }

                ScrollView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    Basic.TextArea {
                        id: composer
                        wrapMode: TextEdit.Wrap
                        font.pixelSize: 14
                        color: theme.foreground
                        selectionColor: theme.alpha(theme.accentColor, 0.5)
                        selectedTextColor: theme.foreground
                        placeholderText: backend.currentOnline
                            ? qsTr("Message %1").arg(backend.currentName)
                            : qsTr("%1 isn't around; messages go out when they're back").arg(backend.currentName)
                        placeholderTextColor: theme.alpha(theme.foreground, 0.45)
                        background: null
                        verticalAlignment: TextEdit.AlignVCenter
                        Keys.onPressed: (event) => {
                            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                    && !(event.modifiers & Qt.ShiftModifier)) {
                                pane.send()
                                event.accepted = true
                            }
                        }
                    }
                }

                GlassButton {
                    Layout.alignment: Qt.AlignBottom
                    accent: true
                    glyph: "\u{f048a}"
                    glyphSize: 16
                    enabled: composer.text.trim().length > 0
                    onClicked: pane.send()
                }
            }
        }

        Text {
            visible: backend.preparing.length > 0
            Layout.alignment: Qt.AlignHCenter
            text: backend.preparing
            font.pixelSize: 12
            color: theme.alpha(theme.foreground, 0.6)
        }
    }
}
