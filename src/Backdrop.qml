import QtQuick
import QtQuick.Effects

// What the glass sits on: the Omarchy wallpaper, downscaled, blurred, and
// dimmed — or soft glows in the theme's colors when the wallpaper is a video
// or missing. It's drawn once per resize or theme change and then cached by
// the scene graph, so the glass above never blurs anything per frame.
Item {
    id: root

    Rectangle {
        anchors.fill: parent
        color: theme.background
    }

    Item {
        id: scene
        anchors.fill: parent
        visible: false

        Rectangle {
            anchors.fill: parent
            color: theme.background
        }

        // Under the wallpaper, so they only show when there's no image.
        // (Toggling visibility inside a hidden effect source stops the
        // blur from updating, so nothing in here is ever hidden.)
        Item {
            anchors.fill: parent

            Rectangle {
                width: parent.width * 0.55; height: width; radius: width / 2
                x: -width * 0.15; y: -height * 0.2
                color: theme.accentColor; opacity: 0.55
            }
            Rectangle {
                width: parent.width * 0.45; height: width; radius: width / 2
                x: parent.width - width * 0.75; y: parent.height - height * 0.7
                color: theme.magenta; opacity: 0.4
            }
            Rectangle {
                width: parent.width * 0.3; height: width; radius: width / 2
                x: parent.width * 0.45; y: parent.height * 0.1
                color: theme.cyan; opacity: 0.25
            }
        }

        Image {
            id: wallpaper
            anchors.fill: parent
            source: theme.wallpaper
            fillMode: Image.PreserveAspectCrop
            // It's about to be blurred, so a small decode is indistinguishable
            // and keeps memory and upload time low.
            sourceSize.width: 640
            asynchronous: true
            cache: false
        }
    }

    MultiEffect {
        anchors.fill: parent
        source: scene
        autoPaddingEnabled: false
        blurEnabled: true
        blur: 1.0
        blurMax: 64
        saturation: 0.15
    }

    // Keeps text readable over any wallpaper while letting its color through.
    Rectangle {
        anchors.fill: parent
        color: theme.background
        opacity: wallpaper.status === Image.Ready ? (theme.light ? 0.4 : 0.42) : 0.25
    }
}
