import QtQuick

// Initials in a circle colored from the theme palette, with a green dot
// while the person is on the network.
Item {
    id: avatar

    property string initials: ""
    property int colorIndex: 0
    property bool online: false
    property real size: 40

    readonly property var hues: [theme.blue, theme.green, theme.magenta, theme.yellow, theme.cyan, theme.red]
    readonly property color hue: hues[Math.abs(colorIndex) % hues.length]

    width: size
    height: size

    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: theme.alpha(avatar.hue, 0.22)
        border.width: 1
        border.color: theme.alpha(avatar.hue, 0.55)

        Text {
            anchors.centerIn: parent
            text: avatar.initials
            color: avatar.hue
            font.pixelSize: Math.round(avatar.size * 0.38)
            font.weight: Font.DemiBold
        }
    }

    Rectangle {
        width: Math.round(avatar.size * 0.3)
        height: width
        radius: width / 2
        x: avatar.size - width + 1
        y: avatar.size - height + 1
        color: theme.green
        border.width: 2
        border.color: theme.background
        scale: avatar.online ? 1 : 0
        Behavior on scale { SpringAnimation { spring: 5; damping: 0.3; epsilon: 0.01 } }
    }
}
