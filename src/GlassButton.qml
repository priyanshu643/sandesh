import QtQuick
import QtQuick.Controls

// A glass button with a springy press. `accent` fills it with the theme's
// accent for the main action; `danger` tints it red.
AbstractButton {
    id: control

    property string glyph: ""
    property bool accent: false
    property bool danger: false
    property int glyphSize: 15

    implicitHeight: 34
    implicitWidth: Math.max(implicitHeight, content.implicitWidth + (text.length > 0 ? 30 : 0))
    hoverEnabled: true
    focusPolicy: Qt.NoFocus
    opacity: enabled ? 1 : 0.45

    scale: down ? 0.93 : (hovered ? 1.03 : 1.0)
    Behavior on scale { SpringAnimation { spring: 7; damping: 0.32; epsilon: 0.002 } }

    readonly property color ink: accent ? theme.accentForeground : danger ? theme.red : theme.foreground

    background: Rectangle {
        radius: Math.min(theme.radius, height / 2)
        color: control.accent ? (control.hovered ? Qt.lighter(theme.accentColor, 1.08) : theme.accentColor)
             : control.danger ? theme.alpha(theme.red, control.hovered ? 0.28 : 0.16)
             : Qt.rgba(1, 1, 1, (theme.light ? 0.35 : 0.06) + (control.hovered ? 0.06 : 0))
        border.width: 1
        border.color: control.accent ? Qt.lighter(theme.accentColor, 1.3)
                    : Qt.rgba(1, 1, 1, theme.light ? 0.7 : 0.11)

        Rectangle {
            x: Math.max(parent.radius, 4)
            width: parent.width - 2 * x
            y: 1
            height: 1
            color: Qt.rgba(1, 1, 1, control.accent ? 0.45 : 0.18)
        }
    }

    contentItem: Item {
        implicitWidth: content.implicitWidth
        implicitHeight: content.implicitHeight

        Row {
            id: content
            anchors.centerIn: parent
            spacing: 7

            Text {
                visible: control.glyph.length > 0
                text: control.glyph
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: control.glyphSize
                color: control.ink
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                visible: control.text.length > 0
                text: control.text
                font.pixelSize: 13
                font.weight: Font.Medium
                color: control.ink
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
}
