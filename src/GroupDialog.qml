import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Making a group, or adding people to the open one: a name (when making
// one) and a tick next to each person.
Dialog {
    id: dialog

    property bool adding: false   // add people to the current group
    property var people: []
    property var picked: ({})

    function start(add) {
        adding = add
        people = backend.people()
        picked = ({})
        nameField.text = ""
        open()
        if (!adding)
            nameField.forceActiveFocus()
    }

    function chosen() {
        return Object.keys(picked).filter(id => picked[id])
    }

    modal: true
    anchors.centerIn: parent
    width: Math.min(420, parent.width - 48)
    title: adding ? qsTr("Add people to %1").arg(backend.currentName) : qsTr("New group")
    standardButtons: Dialog.Cancel | Dialog.Ok
    Component.onCompleted: standardButton(Dialog.Ok).text = Qt.binding(() => dialog.adding ? qsTr("Add") : qsTr("Create"))

    onAccepted: {
        if (adding)
            backend.addToGroup(backend.currentPeer, chosen())
        else
            backend.createGroup(nameField.text, chosen())
    }

    background: Rectangle {
        color: theme.surface
        radius: theme.radius
        border.width: 1
        border.color: theme.line
    }

    ColumnLayout {
        width: dialog.availableWidth
        spacing: 12

        TextField {
            id: nameField
            visible: !dialog.adding
            Layout.fillWidth: true
            placeholderText: qsTr("Group name, like Trip or Project")
            maximumLength: 32
        }

        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.people.length === 0 ? qsTr("Nobody here yet. People show up once they've opened Sandesh on this network.")
                                             : qsTr("Who's in it?")
            font.pixelSize: 13
            color: theme.subtle
        }

        ListView {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(280, contentHeight)
            clip: true
            model: dialog.people
            delegate: CheckDelegate {
                required property var modelData
                width: ListView.view.width
                text: modelData.name + (modelData.online ? "" : "  ·  " + qsTr("away"))
                checked: !!dialog.picked[modelData.id]
                onToggled: {
                    const copy = Object.assign({}, dialog.picked)
                    copy[modelData.id] = checked
                    dialog.picked = copy
                }
            }
        }
    }
}
