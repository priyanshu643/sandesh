import QtQuick
import QtQuick.Controls

// A plain button. `accent` fills it with the theme accent for the main
// action, `danger` makes it red; otherwise it's a quiet raised square.
AbstractButton {
    id: control

    property string glyph: ""
    property bool accent: false
    property bool danger: false
    property int glyphSize: 15
    property real size: 34

    implicitHeight: size
    implicitWidth: Math.max(implicitHeight, content.implicitWidth + (text.length > 0 ? 28 : 0))
    hoverEnabled: true
    focusPolicy: Qt.NoFocus
    opacity: enabled ? 1 : 0.4

    readonly property color ink: accent ? theme.accentForeground : danger && !filled ? theme.red
                                 : filled ? "white" : theme.foreground
    property bool filled: false   // a solid red, for hanging up

    background: Rectangle {
        radius: Math.min(theme.radius, control.height / 2)
        color: control.accent ? (control.down ? Qt.darker(theme.accentColor, 1.12) : control.hovered ? Qt.lighter(theme.accentColor, 1.08) : theme.accentColor)
             : control.filled ? (control.hovered ? Qt.lighter(theme.red, 1.1) : theme.red)
             : control.danger ? theme.alpha(theme.red, control.hovered ? 0.22 : 0.12)
             : control.down ? theme.line : control.hovered ? theme.surfaceHigh : "transparent"
        border.width: control.accent || control.filled ? 0 : 1
        border.color: theme.line
        Behavior on color { ColorAnimation { duration: 110 } }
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
                font.weight: Font.DemiBold
                color: control.ink
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
}
