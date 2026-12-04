import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Going live: your screen (with its sound), or a video or song you play for
// everyone. Either to everyone on the network or just the open chat.
Dialog {
    id: dialog

    property string what: backend.live.canShareScreen ? "screen" : "file"
    property bool onlyHere: false

    function start() {
        onlyHere = false
        open()
    }

    modal: true
    anchors.centerIn: parent
    width: Math.min(440, parent.width - 48)
    title: qsTr("Go live")
    standardButtons: Dialog.Cancel | Dialog.Ok
    Component.onCompleted: standardButton(Dialog.Ok).text = Qt.binding(() => dialog.what === "screen" ? qsTr("Start") : qsTr("Choose file…"))

    onAccepted: {
        const target = onlyHere ? backend.currentPeer : ""
        if (what === "screen")
            backend.live.startScreen(target, sound.checked)
        else
            backend.pickLiveFile(target)
    }

    background: Rectangle {
        color: theme.surface
        radius: theme.radius
        border.width: 1
        border.color: theme.line
    }

    ColumnLayout {
        width: dialog.availableWidth
        spacing: 6

        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("People get a notification and can watch from their Sandesh, on Linux or iPhone. It goes straight from this computer to theirs.")
            font.pixelSize: 13
            color: theme.subtle
        }

        Item { Layout.preferredHeight: 4 }

        RadioButton {
            text: qsTr("My screen")
            enabled: backend.live.canShareScreen
            checked: dialog.what === "screen"
            onClicked: dialog.what = "screen"
        }
        CheckBox {
            id: sound
            Layout.leftMargin: 32
            visible: dialog.what === "screen"
            text: qsTr("With this computer's sound (games, videos)")
            checked: true
        }
        RadioButton {
            text: qsTr("A video or song, played for everyone")
            checked: dialog.what === "file"
            onClicked: dialog.what = "file"
        }

        Item { Layout.preferredHeight: 6 }

        Text {
            text: qsTr("Who can watch")
            font.pixelSize: 13
            font.weight: Font.DemiBold
            color: theme.foreground
        }
        RadioButton {
            text: qsTr("Everyone on the network")
            checked: !dialog.onlyHere
            onClicked: dialog.onlyHere = false
        }
        RadioButton {
            visible: backend.currentPeer.length > 0 && !backend.currentBlocked
            text: backend.currentIsGroup ? qsTr("Only the %1 group").arg(backend.currentName) : qsTr("Only %1").arg(backend.currentName)
            checked: dialog.onlyHere
            onClicked: dialog.onlyHere = true
        }
    }
}
