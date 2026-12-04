import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One message. Yours are solid accent on the right; theirs are a raised
// panel on the left, with the sender's name in a group. A file shows as a
// card: accept or decline it here, and watch its speed in Files. Group
// notes ("Lavi created the group") are a quiet line in the middle.
Item {
    id: bubble

    required property string messageId
    required property bool outgoing
    required property string text
    required property string time
    required property string status
    required property string kind
    required property string offerId
    required property var offerName
    required property var offerSize
    required property var offerState
    required property var offerCount
    required property bool grouped
    required property string fromName
    required property string delivery

    readonly property bool isFile: kind === "file"
    readonly property bool isNote: kind === "note"
    readonly property bool isDeleted: kind === "deleted"
    readonly property string shownText: isDeleted ? (outgoing ? qsTr("You deleted this message") : qsTr("This message was deleted")) : text
    readonly property bool showSender: !outgoing && fromName.length > 0 && !grouped && !isNote
    readonly property real maxWidth: Math.min(560, width * 0.74)
    readonly property color ink: outgoing ? theme.accentForeground : theme.foreground

    height: isNote ? note.implicitHeight + 16 : body.height + (grouped ? 3 : 12)

    Text {
        id: note
        visible: bubble.isNote
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 4
        text: (bubble.outgoing ? qsTr("You") : bubble.fromName) + " " + bubble.text + " · " + bubble.time
        font.pixelSize: 11
        color: theme.subtle
    }

    // The unwrapped width of the text, so short messages get short bubbles.
    Text {
        id: measure
        visible: false
        text: bubble.shownText
        font.italic: bubble.isDeleted
        font.pixelSize: 14
        textFormat: Text.PlainText
    }

    Rectangle {
        id: body
        visible: !bubble.isNote
        anchors.bottom: parent.bottom
        x: bubble.outgoing ? bubble.width - width : 0
        width: bubble.isFile ? Math.min(bubble.maxWidth, 330)
                             : Math.min(bubble.maxWidth, Math.max(measure.implicitWidth, meta.implicitWidth,
                                                                  bubble.showSender ? sender.implicitWidth : 0) + 26)
        height: column.implicitHeight + 16
        radius: Math.min(theme.radius, 14)
        color: bubble.isDeleted ? "transparent" : bubble.outgoing ? theme.accentColor : theme.surfaceHigh
        border.width: bubble.isDeleted ? 1 : 0
        border.color: theme.line

        // Right-click for Copy and Delete.
        MouseArea {
            anchors.fill: parent
            z: 1   // above the text; it only takes the right button
            acceptedButtons: Qt.RightButton
            enabled: !bubble.isDeleted
            onClicked: (mouse) => menu.popup()
        }

        Menu {
            id: menu
            MenuItem {
                text: qsTr("Copy")
                visible: !bubble.isFile
                height: visible ? implicitHeight : 0
                onTriggered: backend.copyText(bubble.text)
            }
            MenuItem {
                text: qsTr("Delete for me")
                onTriggered: backend.deleteMessage(bubble.messageId, false)
            }
            MenuItem {
                text: qsTr("Delete for everyone")
                visible: bubble.outgoing && !bubble.isFile
                height: visible ? implicitHeight : 0
                onTriggered: backend.deleteMessage(bubble.messageId, true)
            }
        }

        ColumnLayout {
            id: column
            x: 13
            y: 8
            width: body.width - 26
            spacing: 5

            Text {
                id: sender
                visible: bubble.showSender
                text: bubble.fromName
                font.pixelSize: 12
                font.weight: Font.Bold
                color: theme.accentColor
            }

            TextEdit {
                visible: !bubble.isFile
                Layout.fillWidth: true
                text: bubble.shownText
                font.italic: bubble.isDeleted
                persistentSelection: false
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                readOnly: true
                selectByMouse: !bubble.isDeleted
                color: bubble.isDeleted ? theme.subtle : bubble.ink
                selectionColor: bubble.outgoing ? theme.alpha(theme.accentForeground, 0.3) : theme.alpha(theme.accentColor, 0.5)
                selectedTextColor: bubble.ink
                font.pixelSize: 14
            }

            RowLayout {
                visible: bubble.isFile
                Layout.fillWidth: true
                spacing: 12

                Rectangle {
                    width: 42; height: 42
                    radius: Math.min(theme.radius, 10)
                    color: bubble.outgoing ? theme.alpha(theme.accentForeground, 0.12) : theme.alpha(theme.accentColor, 0.16)
                    Text {
                        anchors.centerIn: parent
                        text: bubble.offerCount > 1 ? "\u{f024b}" : "\u{f0214}"
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 22
                        color: bubble.outgoing ? bubble.ink : theme.accentColor
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Text {
                        Layout.fillWidth: true
                        text: bubble.offerName || bubble.text
                        elide: Text.ElideMiddle
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                        color: bubble.ink
                    }
                    Text {
                        Layout.fillWidth: true
                        text: (bubble.offerSize || "") + (bubble.offerCount > 1 ? " · " + qsTr("%n files", "", bubble.offerCount) : "")
                        font.pixelSize: 12
                        color: theme.alpha(bubble.ink, 0.7)
                    }
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: theme.alpha(bubble.ink, 0.85)
                        text: {
                            switch (bubble.offerState) {
                            case "incoming": return ""
                            case "waiting": return bubble.outgoing ? qsTr("Waiting for them to accept") : ""
                            case "active": return qsTr("Transferring · speed in Files")
                            case "paused": return qsTr("Paused")
                            case "done": return bubble.outgoing ? qsTr("Delivered") : qsTr("Saved to Downloads/Sandesh")
                            case "declined": return qsTr("Declined")
                            case "cancelled": return qsTr("Cancelled")
                            case "gone": return qsTr("No longer available")
                            default: return qsTr("Didn't finish")
                            }
                        }
                        visible: text.length > 0
                    }
                }
            }

            RowLayout {
                visible: bubble.isFile && !bubble.outgoing && bubble.offerState === "incoming"
                Layout.fillWidth: true
                spacing: 8
                FlatButton {
                    Layout.fillWidth: true
                    accent: true
                    glyph: "\u{f01da}"
                    text: qsTr("Accept")
                    onClicked: backend.accept(bubble.offerId)
                }
                FlatButton {
                    Layout.fillWidth: true
                    text: qsTr("Decline")
                    onClicked: backend.decline(bubble.offerId)
                }
            }
            FlatButton {
                visible: bubble.isFile && !bubble.outgoing && bubble.offerState === "done"
                Layout.fillWidth: true
                glyph: "\u{f0770}"
                text: qsTr("Show in folder")
                onClicked: backend.openFolder(bubble.offerId)
            }

            Row {
                id: meta
                Layout.alignment: Qt.AlignRight
                spacing: 5
                Text {
                    text: bubble.delivery.length > 0 ? bubble.delivery + " · " + bubble.time : bubble.time
                    font.pixelSize: 10
                    color: theme.alpha(bubble.ink, 0.6)
                }
                Text {
                    visible: bubble.outgoing
                    text: bubble.status === "sent" ? "\u{f012c}" : bubble.status === "pending" ? "\u{f0954}" : "\u{f0026}"
                    font.family: "JetBrainsMono Nerd Font"
                    font.pixelSize: 11
                    color: theme.alpha(bubble.ink, bubble.status === "sent" ? 0.85 : 0.55)
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
        }
    }
}
