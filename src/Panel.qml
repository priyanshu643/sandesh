import QtQuick

// A flat panel in the theme's raised colour with a hairline edge.
Rectangle {
    color: theme.surface
    radius: theme.radius
    border.width: 1
    border.color: theme.line
}
