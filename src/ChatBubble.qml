import QtQuick
import QtQuick.Layouts

// One message. Yours are filled with the theme accent on the right; theirs
// are glass on the left. A file shows as a card: accept or decline it here,
// and watch its speed in Files.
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

    readonly property bool isFile: kind === "file"
    readonly property real maxWidth: Math.min(560, width * 0.74)
    readonly property color ink: outgoing ? theme.accentForeground : theme.foreground

    height: body.height + (grouped ? 3 : 12)

    // The unwrapped width of the text, so short messages get short bubbles.
    Text {
        id: measure
        visible: false
        text: bubble.text
        font.pixelSize: 14
        textFormat: Text.PlainText
    }

    Rectangle {
        id: body
        anchors.bottom: parent.bottom
        x: bubble.outgoing ? bubble.width - width : 0
        width: bubble.isFile ? Math.min(bubble.maxWidth, 330)
                             : Math.min(bubble.maxWidth, Math.max(measure.implicitWidth, meta.implicitWidth) + 26)
        height: column.implicitHeight + 16
        radius: theme.radius
        color: bubble.outgoing ? theme.alpha(theme.accentColor, 0.88)
                               : Qt.rgba(1, 1, 1, theme.light ? 0.55 : 0.085)
        border.width: 1
        border.color: bubble.outgoing ? Qt.lighter(theme.accentColor, 1.25)
                                      : Qt.rgba(1, 1, 1, theme.light ? 0.8 : 0.09)

        Rectangle {
            x: Math.max(body.radius, 8); width: parent.width - 2 * x
            y: 1; height: 1
            color: Qt.rgba(1, 1, 1, bubble.outgoing ? 0.4 : 0.16)
        }

        ColumnLayout {
            id: column
            x: 13
            y: 8
            width: body.width - 26
            spacing: 6

            TextEdit {
                id: textItem
                visible: !bubble.isFile
                Layout.fillWidth: true
                text: bubble.text
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                readOnly: true
                selectByMouse: true
                color: bubble.ink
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
                    color: bubble.outgoing ? theme.alpha(theme.accentForeground, 0.14) : theme.alpha(theme.accentColor, 0.18)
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
                GlassButton {
                    Layout.fillWidth: true
                    accent: true
                    glyph: "\u{f01da}"
                    text: qsTr("Accept")
                    onClicked: backend.accept(bubble.offerId)
                }
                GlassButton {
                    Layout.fillWidth: true
                    text: qsTr("Decline")
                    onClicked: backend.decline(bubble.offerId)
                }
            }
            GlassButton {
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
                    text: bubble.time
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
