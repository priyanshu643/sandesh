import QtQuick
import QtQuick.Shapes

// A soft blend of the theme's accent and blue across the window, turning
// once every three minutes: alive, but never in the way. Flat colours only,
// so it costs nothing to draw.
Item {
    id: root
    readonly property real strength: theme.light ? 0.08 : 0.10
    readonly property color accent: theme.accentColor
    readonly property color second: theme.blue
    readonly property real reach: Math.sqrt(width * width + height * height) / 2
    property real angle: 0
    clip: true

    NumberAnimation on angle {
        from: 0; to: 2 * Math.PI
        duration: 180000
        loops: Animation.Infinite
    }

    Rectangle { anchors.fill: parent; color: theme.background }

    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeWidth: -1
            fillGradient: LinearGradient {
                x1: root.width / 2 - Math.cos(root.angle) * root.reach
                y1: root.height / 2 - Math.sin(root.angle) * root.reach
                x2: root.width / 2 + Math.cos(root.angle) * root.reach
                y2: root.height / 2 + Math.sin(root.angle) * root.reach
                GradientStop { position: 0; color: Qt.rgba(root.accent.r, root.accent.g, root.accent.b, root.strength) }
                GradientStop { position: 0.4; color: Qt.rgba(root.accent.r, root.accent.g, root.accent.b, 0) }
                GradientStop { position: 0.6; color: Qt.rgba(root.second.r, root.second.g, root.second.b, 0) }
                GradientStop { position: 1; color: Qt.rgba(root.second.r, root.second.g, root.second.b, root.strength * 0.8) }
            }
            PathRectangle { x: 0; y: 0; width: root.width; height: root.height }
        }
    }
}
