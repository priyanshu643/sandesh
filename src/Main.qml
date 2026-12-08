import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1120
    height: 740
    minimumWidth: 760
    minimumHeight: 480
    visible: !startHidden
    title: backend.currentName.length > 0 ? qsTr("Sandesh — %1").arg(backend.currentName) : "Sandesh"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accentColor
    Material.primary: theme.accentColor
    Material.background: theme.surface
    Material.foreground: theme.foreground
    Material.roundedScale: theme.radius

    property string view: "chat"
    property bool helpVisible: false
    // A text field has focus, so single keys belong to it, not to shortcuts.
    readonly property bool typing: activeFocusItem !== null && activeFocusItem.hasOwnProperty("cursorPosition")
    readonly property bool inCall: backend.call.state !== "idle"
    // The call covers the window (not minimized to its corner card).
    readonly property bool callCovering: inCall && !callLayer.small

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

    // Closing only hides the window; Sandesh keeps running in the background.
    onClosing: {
        if (keepAlive.firstHide())
            backend.stillRunning()
    }

    Shortcut { sequence: "?"; enabled: !win.typing; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "F1"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Ctrl+Q"; context: Qt.ApplicationShortcut; onActivated: win.requestQuit() }
    Shortcut { sequence: "Space"; enabled: !win.typing && backend.ready && !win.callCovering; context: Qt.ApplicationShortcut; onActivated: win.focusComposer() }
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
    Shortcut { sequence: "Ctrl+G"; enabled: backend.ready; context: Qt.ApplicationShortcut; onActivated: groupDialog.start(false) }
    Shortcut { sequence: "Ctrl+Shift+C"; enabled: header.canCall; context: Qt.ApplicationShortcut; onActivated: backend.call.start(backend.currentPeer, false) }
    Shortcut { sequence: "Ctrl+Shift+V"; enabled: header.canCall; context: Qt.ApplicationShortcut; onActivated: backend.call.start(backend.currentPeer, true) }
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
            anchors.margins: 14
            spacing: 14
            visible: backend.ready
            opacity: backend.ready ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 260 } }

            PeerList {
                Layout.preferredWidth: Math.max(250, Math.min(320, win.width * 0.27))
                Layout.fillHeight: true
                onNewGroup: groupDialog.start(false)
                onGoLive: liveDialog.start()
                onConnections: connectionsDialog.open()
                onQuit: win.requestQuit()
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 10

                // Who you're talking to, and what you can do with them.
                Item {
                    id: header
                    readonly property bool canCall: backend.currentPeer.length > 0 && !backend.currentIsGroup
                                                    && backend.currentOnline && !win.inCall
                    Layout.fillWidth: true
                    Layout.preferredHeight: 46

                    RowLayout {
                        anchors.fill: parent
                        spacing: 12

                        Avatar {
                            visible: backend.currentPeer.length > 0 && win.view === "chat"
                            initials: {
                                const words = backend.currentName.split(" ").filter(w => w.length > 0)
                                return words.slice(0, 2).map(w => w[0].toUpperCase()).join("") || "?"
                            }
                            colorIndex: parseInt(backend.currentPeer.substring(0, 2), 16) % 6 || 0
                            online: backend.currentOnline && !backend.currentIsGroup
                            group: backend.currentIsGroup
                            size: 40
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text {
                                Layout.fillWidth: true
                                text: win.view === "files" ? qsTr("Files")
                                      : backend.currentName.length > 0 ? backend.currentName : qsTr("Chats")
                                elide: Text.ElideRight
                                font.pixelSize: 16
                                font.weight: Font.Bold
                                color: theme.foreground
                            }
                            Text {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                font.pixelSize: 12
                                color: backend.currentOnline && win.view === "chat" && !backend.currentIsGroup ? theme.green : theme.subtle
                                text: win.view === "files"
                                      ? (backend.activeTransfers > 0 ? qsTr("%n moving now", "", backend.activeTransfers)
                                                                     : qsTr("Straight between computers, at network speed"))
                                      : backend.currentPeer.length === 0 ? qsTr("On this network")
                                      : backend.currentIsGroup ? backend.currentMembers
                                      : backend.currentBlocked ? qsTr("Blocked")
                                      : (backend.currentOnline ? qsTr("Here now") : qsTr("Not around right now"))
                                        + " · " + qsTr("End-to-end encrypted")
                            }
                        }

                        FlatButton {
                            visible: win.view === "chat" && backend.currentPeer.length > 0 && !backend.currentIsGroup
                            enabled: header.canCall
                            glyph: "\u{f03f2}"
                            glyphSize: 17
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Voice call (Ctrl+Shift+C)")
                            onClicked: backend.call.start(backend.currentPeer, false)
                        }
                        FlatButton {
                            visible: win.view === "chat" && backend.currentPeer.length > 0 && !backend.currentIsGroup
                            enabled: header.canCall
                            glyph: "\u{f0567}"
                            glyphSize: 17
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Video call (Ctrl+Shift+V)")
                            onClicked: backend.call.start(backend.currentPeer, true)
                        }
                        FlatButton {
                            visible: win.view === "chat" && backend.currentIsGroup
                            glyph: "\u{f0014}"
                            glyphSize: 17
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Add people")
                            onClicked: groupDialog.start(true)
                        }
                        FlatButton {
                            visible: win.view === "chat" && backend.currentIsGroup
                            danger: true
                            glyph: "\u{f0343}"
                            glyphSize: 16
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Leave the group")
                            onClicked: leaveDialog.open()
                        }

                        FlatButton {
                            id: chatMenuButton
                            visible: win.view === "chat" && backend.currentPeer.length > 0
                            glyph: "\u{f01d9}"
                            glyphSize: 17
                            ToolTip.visible: hovered && !chatMenu.visible
                            ToolTip.text: qsTr("More")
                            onClicked: chatMenu.open()

                            Menu {
                                id: chatMenu
                                y: chatMenuButton.height + 4
                                MenuItem {
                                    text: qsTr("See their screen")
                                    visible: !backend.currentIsGroup && backend.currentOnline && !backend.currentBlocked
                                    height: visible ? implicitHeight : 0
                                    enabled: backend.remote.state === "idle"
                                    onTriggered: backend.remote.ask(backend.currentPeer, "screen")
                                }
                                MenuItem {
                                    text: qsTr("Control their screen")
                                    visible: !backend.currentIsGroup && backend.currentOnline && !backend.currentBlocked
                                    height: visible ? implicitHeight : 0
                                    enabled: backend.remote.state === "idle"
                                    onTriggered: backend.remote.ask(backend.currentPeer, "control")
                                }
                                MenuItem {
                                    text: qsTr("Open their terminal")
                                    visible: !backend.currentIsGroup && backend.currentOnline && !backend.currentBlocked
                                             && backend.remote.terminalAvailable
                                    height: visible ? implicitHeight : 0
                                    enabled: backend.remote.state === "idle"
                                    onTriggered: backend.remote.ask(backend.currentPeer, "terminal")
                                }
                                MenuSeparator {
                                    visible: !backend.currentIsGroup && backend.currentOnline
                                    height: visible ? implicitHeight : 0
                                }
                                MenuItem {
                                    text: qsTr("Encryption")
                                    visible: !backend.currentIsGroup
                                    height: visible ? implicitHeight : 0
                                    onTriggered: encryptionDialog.open()
                                }
                                MenuItem {
                                    text: backend.currentBlocked ? qsTr("Unblock") : qsTr("Block")
                                    visible: !backend.currentIsGroup
                                    height: visible ? implicitHeight : 0
                                    onTriggered: backend.currentBlocked ? backend.setBlocked(backend.currentPeer, false)
                                                                        : blockDialog.open()
                                }
                                MenuItem {
                                    text: qsTr("Delete chat…")
                                    onTriggered: { deleteDialog.forBoth = false; deleteDialog.open() }
                                }
                            }
                        }

                        Segmented {
                            labels: [qsTr("Chat"), qsTr("Files")]
                            badges: [0, backend.incomingOffers + backend.activeTransfers]
                            current: win.view === "chat" ? 0 : 1
                            onPicked: (index) => win.view = index === 0 ? "chat" : "files"
                        }

                        FlatButton {
                            glyph: "\u{f02d7}"
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Keyboard shortcuts (?)")
                            onClicked: win.helpVisible = true
                        }
                    }
                }

                // A newer Sandesh is out.
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 44
                    visible: updater.available.length > 0 && !dismissedUpdate
                    property bool dismissedUpdate: false
                    radius: theme.radius
                    color: theme.alpha(theme.accentColor, 0.14)
                    border.width: 1
                    border.color: theme.alpha(theme.accentColor, 0.5)
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 6
                        spacing: 10
                        Text {
                            text: "\u{f06b0}"
                            font.family: "JetBrainsMono Nerd Font"
                            font.pixelSize: 16
                            color: theme.accentColor
                        }
                        Text {
                            Layout.fillWidth: true
                            text: qsTr("Sandesh %1 is out.").arg(updater.available)
                            font.pixelSize: 13
                            color: theme.foreground
                            elide: Text.ElideRight
                        }
                        FlatButton { accent: true; text: qsTr("See what's new"); onClicked: updater.openRelease() }
                        FlatButton { glyph: "\u{f0156}"; onClicked: parent.parent.dismissedUpdate = true }
                    }
                }

                // Someone has access to this computer, because you allowed it.
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 44
                    visible: backend.remote.hosting.length > 0
                    radius: theme.radius
                    color: theme.red
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 6
                        spacing: 10
                        Text {
                            text: "\u{f0026}"
                            font.family: "JetBrainsMono Nerd Font"
                            font.pixelSize: 16
                            color: "white"
                        }
                        Text {
                            Layout.fillWidth: true
                            text: backend.remote.hosting === "terminal" ? qsTr("%1 has your terminal").arg(backend.remote.guestName)
                                  : backend.remote.hosting === "control" ? qsTr("%1 is controlling your screen").arg(backend.remote.guestName)
                                  : qsTr("%1 can see your screen").arg(backend.remote.guestName)
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            color: "white"
                            elide: Text.ElideRight
                        }
                        FlatButton { accent: true; text: qsTr("Stop"); onClicked: backend.remote.stopHosting() }
                    }
                }

                // You asked for someone's screen or terminal.
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 44
                    visible: backend.remote.state === "asking" || (backend.remote.state === "open" && backend.remote.what === "terminal")
                    radius: theme.radius
                    color: theme.alpha(theme.accentColor, 0.12)
                    border.width: 1
                    border.color: theme.alpha(theme.accentColor, 0.5)
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 6
                        spacing: 10
                        BusyIndicator {
                            visible: backend.remote.state === "asking"
                            running: visible
                            Layout.preferredWidth: 22
                            Layout.preferredHeight: 22
                        }
                        Text {
                            Layout.fillWidth: true
                            text: backend.remote.state === "asking" ? qsTr("Waiting for %1 to allow it…").arg(backend.remote.peerName)
                                                                    : qsTr("%1's terminal is open in a new window").arg(backend.remote.peerName)
                            font.pixelSize: 13
                            color: theme.foreground
                            elide: Text.ElideRight
                        }
                        FlatButton {
                            text: backend.remote.state === "asking" ? qsTr("Cancel") : qsTr("End")
                            onClicked: backend.remote.end()
                        }
                    }
                }

                // You're sharing your screen.
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 44
                    visible: backend.live.mode === "screen"
                    radius: theme.radius
                    color: theme.alpha(theme.red, 0.12)
                    border.width: 1
                    border.color: theme.alpha(theme.red, 0.5)
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 6
                        spacing: 10
                        Rectangle {
                            width: 10; height: 10; radius: 5
                            color: theme.red
                            SequentialAnimation on opacity {
                                running: backend.live.mode === "screen"
                                loops: Animation.Infinite
                                NumberAnimation { to: 0.3; duration: 700 }
                                NumberAnimation { to: 1; duration: 700 }
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: qsTr("You're sharing your screen with %1 · %n watching", "", backend.live.viewers).arg(backend.live.audienceText)
                            font.pixelSize: 13
                            color: theme.foreground
                            elide: Text.ElideRight
                        }
                        FlatButton { filled: true; text: qsTr("Stop"); onClicked: backend.live.stop() }
                    }
                }

                // Someone else is live.
                Repeater {
                    model: backend.live.available
                    delegate: Rectangle {
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.preferredHeight: 44
                        visible: backend.live.watching !== modelData.id
                        radius: theme.radius
                        color: theme.alpha(theme.accentColor, 0.12)
                        border.width: 1
                        border.color: theme.alpha(theme.accentColor, 0.5)
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 6
                            spacing: 10
                            Rectangle {
                                width: liveTag.implicitWidth + 12
                                height: 20
                                radius: 4
                                color: theme.red
                                Text {
                                    id: liveTag
                                    anchors.centerIn: parent
                                    text: qsTr("LIVE")
                                    font.pixelSize: 10
                                    font.weight: Font.Bold
                                    color: "white"
                                }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: qsTr("%1 is live: %2").arg(modelData.hostName).arg(modelData.title)
                                font.pixelSize: 13
                                color: theme.foreground
                                elide: Text.ElideRight
                            }
                            FlatButton { accent: true; text: qsTr("Watch"); onClicked: backend.live.watch(modelData.id) }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: problemText.implicitHeight + 22
                    visible: (backend.problem.length > 0 && !backend.broken) || backend.call.message.length > 0 && !win.inCall && callNote.shown
                             || backend.live.message.length > 0 || backend.remote.message.length > 0
                    radius: theme.radius
                    color: theme.alpha(theme.red, 0.12)
                    border.width: 1
                    border.color: theme.alpha(theme.red, 0.4)

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 6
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
                            text: backend.problem.length > 0 ? backend.problem
                                  : backend.live.message.length > 0 ? backend.live.message
                                  : backend.remote.message.length > 0 ? backend.remote.message : backend.call.message
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                            color: theme.foreground
                        }
                        FlatButton {
                            glyph: "\u{f0156}"
                            onClicked: { backend.dismissProblem(); callNote.shown = false; backend.live.dismissMessage(); backend.remote.dismissMessage() }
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

        LiveOverlay {
            anchors.fill: parent
            onFullScreenToggled: win.visibility = win.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
        }

        RemoteOverlay {
            anchors.fill: parent
            onFullScreenToggled: win.visibility = win.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
        }

        CallOverlay {
            id: callLayer
            objectName: "callLayer"
            anchors.fill: parent
        }

        HelpOverlay {
            anchors.fill: parent
            visible: win.helpVisible
            onDismissed: win.helpVisible = false
        }
    }

    // A call that just ended or failed ("No answer") shows for a few seconds.
    QtObject {
        id: callNote
        property bool shown: false
    }
    Connections {
        target: backend.call
        function onChanged() {
            if (backend.call.state === "idle" && backend.call.message.length > 0) {
                callNote.shown = true
                callNoteTimer.restart()
            }
        }
    }
    Timer { id: callNoteTimer; interval: 5000; onTriggered: callNote.shown = false }

    GroupDialog { id: groupDialog }
    LiveDialog { id: liveDialog }
    ConnectionsDialog { id: connectionsDialog }

    // Someone asks for your screen or terminal: nothing happens until you
    // press Allow.
    Dialog {
        id: remoteDialog
        anchors.centerIn: parent
        modal: true
        closePolicy: Popup.NoAutoClose
        title: qsTr("Allow access?")
        width: Math.min(460, win.width - 48)
        ColumnLayout {
            width: remoteDialog.availableWidth
            spacing: 10
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 16
                font.weight: Font.DemiBold
                text: backend.remote.request === "terminal" ? qsTr("%1 wants to open your terminal").arg(backend.remote.requestName)
                      : backend.remote.request === "control" ? qsTr("%1 wants to control your screen").arg(backend.remote.requestName)
                      : qsTr("%1 wants to see your screen").arg(backend.remote.requestName)
            }
            Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: backend.remote.request === "terminal"
                  ? qsTr("They'll get a terminal on this computer, as you: they can run any command and open, change or delete your files. Only allow someone you trust. You can stop it anytime.")
                  : backend.remote.request === "control"
                  ? qsTr("They'll see everything on your screen and can use your mouse and keyboard. Only allow someone you trust. You can stop it anytime.")
                  : qsTr("They'll see everything on your screen until you stop it. They can't click or type.")
            }
        }
        footer: DialogButtonBox {
            Button { text: qsTr("Deny"); DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
            Button { text: qsTr("Allow"); DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
        }
        onAccepted: backend.remote.allow()
        onRejected: backend.remote.deny()
    }
    Connections {
        target: backend.remote
        function onChanged() {
            if (backend.remote.request.length > 0 && !remoteDialog.opened)
                remoteDialog.open()
            else if (backend.remote.request.length === 0 && remoteDialog.opened)
                remoteDialog.close()
        }
    }

    Dialog {
        id: leaveDialog
        anchors.centerIn: parent
        modal: true
        title: qsTr("Leave %1?").arg(backend.currentName)
        standardButtons: Dialog.Cancel | Dialog.Yes
        width: Math.min(420, win.width - 48)
        Label {
            width: leaveDialog.availableWidth
            wrapMode: Text.Wrap
            text: qsTr("You'll stop getting its messages, and its chat is removed from this computer.")
        }
        onAccepted: backend.leaveGroup(backend.currentPeer)
    }

    Dialog {
        id: blockDialog
        anchors.centerIn: parent
        modal: true
        title: qsTr("Block %1?").arg(backend.currentName)
        standardButtons: Dialog.Cancel | Dialog.Yes
        width: Math.min(440, win.width - 48)
        Label {
            width: blockDialog.availableWidth
            wrapMode: Text.Wrap
            text: qsTr("Their messages, files, calls and streams won't reach you. They aren't told. You can unblock them from this menu anytime.")
        }
        onAccepted: backend.setBlocked(backend.currentPeer, true)
    }

    Dialog {
        id: deleteDialog
        property bool forBoth: false
        anchors.centerIn: parent
        modal: true
        title: qsTr("Delete this chat?")
        standardButtons: Dialog.Cancel | Dialog.Yes
        width: Math.min(440, win.width - 48)
        ColumnLayout {
            width: deleteDialog.availableWidth
            spacing: 10
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: backend.currentIsGroup ? qsTr("Every message in this group is removed from this computer. You stay in the group.")
                                             : qsTr("Every message with %1 is removed from this computer.").arg(backend.currentName)
            }
            CheckBox {
                visible: !backend.currentIsGroup
                text: qsTr("Also delete it on %1's side").arg(backend.currentName)
                checked: deleteDialog.forBoth
                onToggled: deleteDialog.forBoth = checked
            }
        }
        onAccepted: backend.deleteChat(backend.currentPeer, forBoth)
    }

    Dialog {
        id: encryptionDialog
        anchors.centerIn: parent
        modal: true
        title: qsTr("End-to-end encrypted")
        standardButtons: Dialog.Ok
        width: Math.min(460, win.width - 48)
        ColumnLayout {
            width: encryptionDialog.availableWidth
            spacing: 14
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Messages, files, calls and streams with %1 go straight from this computer to theirs, locked with keys only your two devices hold. Nothing passes through a server.").arg(backend.currentName)
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.subtle
                text: qsTr("To be sure nobody is in between, check that %1 sees the same code in their Sandesh:").arg(backend.currentName)
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: code.implicitHeight + 24
                radius: theme.radius
                color: theme.surfaceHigh
                Text {
                    id: code
                    anchors.centerIn: parent
                    width: parent.width - 24
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: encryptionDialog.visible ? backend.safetyCode(backend.currentPeer) : ""
                    font.family: "JetBrainsMono Nerd Font"
                    font.pixelSize: 16
                    lineHeight: 1.3
                    color: theme.foreground
                }
            }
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
