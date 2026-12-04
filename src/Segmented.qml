import QtQuick

// A row of choices with a solid accent pill that springs to the picked one.
Rectangle {
    id: seg

    property var labels: []
    property var badges: []
    property int current: 0
    signal picked(int index)

    implicitWidth: row.implicitWidth + 8
    implicitHeight: 34
    radius: Math.min(theme.radius, height / 2)
    color: theme.surface
    border.width: 1
    border.color: theme.line

    Rectangle {
        readonly property Item target: repeater.count > seg.current ? repeater.itemAt(seg.current) : null
        x: target ? row.x + target.x : 4
        width: target ? target.width : 0
        y: 4
        height: parent.height - 8
        radius: Math.max(0, seg.radius - 3)
        color: theme.accentColor
        Behavior on x { SpringAnimation { spring: 4.5; damping: 0.34; epsilon: 0.25 } }
        Behavior on width { NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }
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
                width: label.implicitWidth + (badge.visible ? badge.width + 6 : 0) + 28
                height: row.height

                Row {
                    anchors.centerIn: parent
                    spacing: 6
                    Text {
                        id: label
                        text: modelData
                        font.pixelSize: 13
                        font.weight: Font.Bold
                        color: index === seg.current ? theme.accentForeground : theme.subtle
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
