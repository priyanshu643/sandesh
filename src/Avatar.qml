import QtQuick

// Initials in a circle coloured from the theme palette (a group gets a
// rounded square and a people glyph), with a green dot while someone's here.
Item {
    id: avatar

    property string initials: ""
    property int colorIndex: 0
    property bool online: false
    property bool group: false
    property real size: 40

    readonly property var hues: [theme.blue, theme.green, theme.magenta, theme.yellow, theme.cyan, theme.red]
    readonly property color hue: hues[Math.abs(colorIndex) % hues.length]

    width: size
    height: size

    Rectangle {
        anchors.fill: parent
        radius: avatar.group ? Math.min(theme.radius + 2, width / 3) : width / 2
        color: theme.alpha(avatar.hue, 0.2)

        Text {
            anchors.centerIn: parent
            text: avatar.group ? "\u{f0849}" : avatar.initials
            color: avatar.hue
            font.family: avatar.group ? "JetBrainsMono Nerd Font" : Qt.application.font.family
            font.pixelSize: Math.round(avatar.size * (avatar.group ? 0.46 : 0.38))
            font.weight: Font.Bold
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
        border.color: theme.surface
        scale: avatar.online ? 1 : 0
        Behavior on scale { SpringAnimation { spring: 5; damping: 0.3; epsilon: 0.01 } }
    }
}
