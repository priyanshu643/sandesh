import QtQuick

// A pane of glass: a translucent tint over the blurred backdrop, a hairline
// edge, a sheen that's brightest at the top rim and a faint shade at the
// bottom lip, which together read as curved glass. All flat fills, so it
// costs nothing while what's inside scrolls and animates.
Item {
    id: glass

    property real radius: theme.radius
    property real strength: 1.0
    property bool raised: false
    property color tint: "transparent"
    default property alias content: inner.data

    // A soft shadow for floating glass (dialogs), faked with stacked fills
    // instead of a blur pass.
    Repeater {
        model: glass.raised ? 4 : 0
        Rectangle {
            required property int index
            anchors.fill: parent
            anchors.margins: -(index * 4 + 2)
            anchors.topMargin: -(index * 4 - 6)
            radius: glass.radius + index * 4 + 2
            color: Qt.rgba(0, 0, 0, 0.07 - index * 0.012)
        }
    }

    // A wash of the theme's background keeps text readable over bright
    // wallpapers, the way Apple's glass darkens or lightens what's behind it.
    Rectangle {
        anchors.fill: parent
        radius: glass.radius
        color: theme.alpha(theme.background, theme.light ? 0.25 : Math.min(0.85, 0.38 * glass.strength))
    }

    Rectangle {
        anchors.fill: parent
        radius: glass.radius
        color: theme.light ? Qt.rgba(1, 1, 1, 0.42 * glass.strength) : Qt.rgba(1, 1, 1, 0.05 * glass.strength)
        border.width: 1
        border.color: theme.light ? Qt.rgba(1, 1, 1, 0.75) : Qt.rgba(1, 1, 1, 0.10)
    }

    Rectangle {
        anchors.fill: parent
        radius: glass.radius
        color: glass.tint
        visible: glass.tint.a > 0
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: 1
        radius: Math.max(0, glass.radius - 1)
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.rgba(1, 1, 1, theme.light ? 0.5 : 0.09) }
            GradientStop { position: Math.min(0.45, 40 / Math.max(1, glass.height)); color: Qt.rgba(1, 1, 1, 0) }
            GradientStop { position: 1.0 - Math.min(0.3, 24 / Math.max(1, glass.height)); color: Qt.rgba(1, 1, 1, 0) }
            GradientStop { position: 1.0; color: Qt.rgba(0, 0, 0, theme.light ? 0.04 : 0.12) }
        }
    }

    // The rim: a hairline of light along the top edge.
    Rectangle {
        x: Math.max(glass.radius, 10)
        width: parent.width - 2 * x
        y: 1
        height: 1
        color: Qt.rgba(1, 1, 1, theme.light ? 0.95 : 0.22)
    }

    Item {
        id: inner
        anchors.fill: parent
    }
}
