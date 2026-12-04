import QtQuick

// Two or more choices with a glass pill that slides between them.
Item {
    id: seg

    property var labels: []
    property var badges: []
    property int current: 0
    signal picked(int index)

    implicitWidth: row.implicitWidth + 8
    implicitHeight: 36

    Rectangle {
        anchors.fill: parent
        radius: Math.min(theme.radius, height / 2)
        color: Qt.rgba(1, 1, 1, theme.light ? 0.35 : 0.05)
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, theme.light ? 0.7 : 0.10)
    }

    Rectangle {
        readonly property Item target: repeater.count > seg.current ? repeater.itemAt(seg.current) : null
        x: target ? row.x + target.x : 4
        width: target ? target.width : 0
        y: 4
        height: parent.height - 8
        radius: Math.min(theme.radius, height / 2)
        color: theme.accentColor
        Behavior on x { SpringAnimation { spring: 4.5; damping: 0.34; epsilon: 0.25 } }
        Behavior on width { SpringAnimation { spring: 4.5; damping: 0.34; epsilon: 0.25 } }

        Rectangle {
            x: Math.max(parent.radius, 4); width: parent.width - 2 * x
            y: 1; height: 1
            color: Qt.rgba(1, 1, 1, 0.45)
        }
    }

    Row {
        id: row
        x: 4
        y: 4
        height: parent.height - 8

        Repeater {
            id: repeater
            model: seg.labels

            Item {
                required property int index
                required property string modelData
                width: label.implicitWidth + (badge.visible ? badge.width + 6 : 0) + 30
                height: row.height

                Row {
                    anchors.centerIn: parent
                    spacing: 6

                    Text {
                        id: label
                        text: modelData
                        font.pixelSize: 13
                        font.weight: Font.Medium
                        color: index === seg.current ? theme.accentForeground : theme.foreground
                        anchors.verticalCenter: parent.verticalCenter
                        Behavior on color { ColorAnimation { duration: 150 } }
                    }
                    Rectangle {
                        id: badge
                        readonly property int value: seg.badges[index] || 0
                        visible: value > 0
                        width: Math.max(18, badgeText.implicitWidth + 10)
                        height: 18
                        radius: 9
                        color: index === seg.current ? theme.accentForeground : theme.accentColor
                        anchors.verticalCenter: parent.verticalCenter

                        Text {
                            id: badgeText
                            anchors.centerIn: parent
                            text: badge.value
                            font.pixelSize: 11
                            font.weight: Font.Bold
                            color: index === seg.current ? theme.accentColor : theme.accentForeground
                        }
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: seg.picked(index)
                }
            }
        }
    }
}
