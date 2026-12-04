import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1100
    height: 720
    minimumWidth: 760
    minimumHeight: 480
    visible: true
    title: backend.currentName.length > 0 ? qsTr("Sandesh — %1").arg(backend.currentName) : "Sandesh"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.primary: theme.accent
    Material.foreground: theme.foreground
    Material.roundedScale: theme.radius

    property string view: "chat"
    property bool helpVisible: false
    // A text field has focus, so single keys belong to it, not to shortcuts.
    readonly property bool typing: activeFocusItem !== null && activeFocusItem.hasOwnProperty("cursorPosition")

    function focusComposer() {
        if (backend.currentPeer.length > 0) {
            view = "chat"
            chat.focusComposer()
        }
    }

    function requestQuit() {
        if (backend.activeTransfers > 0)
            quitDialog.open()
        else
            Qt.quit()
    }

    Binding {
        target: backend
        property: "attentive"
        value: win.active && win.view === "chat" && backend.ready
    }

    onClosing: (close) => {
        if (backend.activeTransfers > 0 && !quitDialog.confirmed) {
            close.accepted = false
            quitDialog.open()
        }
    }

    Shortcut { sequence: "?"; enabled: !win.typing; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "F1"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Ctrl+Q"; context: Qt.ApplicationShortcut; onActivated: win.requestQuit() }
    Shortcut { sequence: "Space"; enabled: !win.typing && backend.ready; context: Qt.ApplicationShortcut; onActivated: win.focusComposer() }
    Shortcut {
        sequence: "Esc"
        context: Qt.ApplicationShortcut
        onActivated: {
            if (win.helpVisible)
                win.helpVisible = false
            else
                root.forceActiveFocus()
        }
    }
    Shortcut { sequence: "Ctrl+Tab"; enabled: backend.ready; context: Qt.ApplicationShortcut; onActivated: win.view = win.view === "chat" ? "files" : "chat" }
    Shortcut { sequence: "Ctrl+O"; enabled: backend.currentPeer.length > 0; context: Qt.ApplicationShortcut; onActivated: backend.pickFiles() }
    Shortcut { sequence: "Ctrl+Shift+O"; enabled: backend.currentPeer.length > 0; context: Qt.ApplicationShortcut; onActivated: backend.pickFolder() }
    Shortcut { sequence: "Alt+Up"; context: Qt.ApplicationShortcut; onActivated: { backend.selectRelative(-1); win.focusComposer() } }
    Shortcut { sequence: "Alt+Down"; context: Qt.ApplicationShortcut; onActivated: { backend.selectRelative(1); win.focusComposer() } }
    Repeater {
        model: 9
        Item {
            required property int index
            Shortcut {
                sequence: "Ctrl+" + (index + 1)
                context: Qt.ApplicationShortcut
                onActivated: { backend.selectIndex(index); win.focusComposer() }
            }
        }
    }

    Backdrop { anchors.fill: parent }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        id: root
        anchors.fill: parent
        focus: true
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        Onboarding {
            anchors.fill: parent
            visible: !backend.ready
        }

        RowLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 12
            visible: backend.ready
            opacity: backend.ready ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 260 } }

            PeerList {
                Layout.preferredWidth: Math.max(250, Math.min(320, win.width * 0.27))
                Layout.fillHeight: true
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 12

                GlassPanel {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 60

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 12
                        spacing: 12

                        Avatar {
                            visible: backend.currentPeer.length > 0
                            readonly property int row: backend.currentIndex
                            initials: {
                                const words = backend.currentName.split(" ").filter(w => w.length > 0)
                                return words.slice(0, 2).map(w => w[0].toUpperCase()).join("") || "?"
                            }
                            colorIndex: parseInt(backend.currentPeer.substring(0, 2), 16) % 6 || 0
                            online: backend.currentOnline
                            size: 36
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text {
                                Layout.fillWidth: true
                                text: win.view === "files" ? qsTr("Files")
                                      : backend.currentName.length > 0 ? backend.currentName : qsTr("Chats")
                                elide: Text.ElideRight
                                font.pixelSize: 15
                                font.weight: Font.DemiBold
                                color: theme.foreground
                            }
                            Text {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                font.pixelSize: 12
                                color: backend.currentOnline && win.view === "chat" ? theme.green : theme.alpha(theme.foreground, 0.55)
                                text: win.view === "files"
                                      ? (backend.activeTransfers > 0 ? qsTr("%n moving now", "", backend.activeTransfers)
                                                                     : qsTr("Straight between computers, at Wi-Fi speed"))
                                      : backend.currentPeer.length === 0 ? qsTr("On this network")
                                      : backend.currentOnline ? qsTr("Here now") : qsTr("Not around right now")
                            }
                        }

                        Segmented {
                            labels: [qsTr("Chat"), qsTr("Files")]
                            badges: [0, backend.incomingOffers + backend.activeTransfers]
                            current: win.view === "chat" ? 0 : 1
                            onPicked: (index) => win.view = index === 0 ? "chat" : "files"
                        }

                        GlassButton {
                            glyph: "\u{f02d7}"
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Keyboard shortcuts (?)")
                            onClicked: win.helpVisible = true
                        }
                    }
                }

                GlassPanel {
                    Layout.fillWidth: true
                    Layout.preferredHeight: problemText.implicitHeight + 22
                    visible: backend.problem.length > 0 && !backend.broken
                    tint: theme.alpha(theme.red, 0.16)

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 8
                        spacing: 10
                        Text {
                            text: "\u{f0026}"
                            font.family: "JetBrainsMono Nerd Font"
                            font.pixelSize: 16
                            color: theme.red
                        }
                        Text {
                            id: problemText
                            Layout.fillWidth: true
                            text: backend.problem
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                            color: theme.foreground
                        }
                        GlassButton {
                            glyph: "\u{f0156}"
                            implicitHeight: 28
                            onClicked: backend.dismissProblem()
                        }
                    }
                }

                StackLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    currentIndex: win.view === "chat" ? 0 : 1

                    ChatPane { id: chat }
                    FilesPane { }
                }
            }
        }

        HelpOverlay {
            anchors.fill: parent
            visible: win.helpVisible
            onDismissed: win.helpVisible = false
        }
    }

    Dialog {
        id: quitDialog
        property bool confirmed: false
        anchors.centerIn: parent
        modal: true
        title: qsTr("Quit Sandesh?")
        standardButtons: Dialog.Cancel | Dialog.Yes
        width: Math.min(440, win.width - 48)
        Label {
            width: quitDialog.availableWidth
            wrapMode: Text.Wrap
            text: qsTr("%n transfers are still moving. They'll pick up where they stopped next time you open Sandesh.", "", backend.activeTransfers)
        }
        onAccepted: { confirmed = true; Qt.quit() }
    }
}
