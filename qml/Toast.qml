import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import Passkeep.Core

// Short message at the bottom of the window.
Popup {
    id: toast

    property alias text: label.text
    property int bottomOffset: 0

    function show(message) {
        label.text = message
        open()
        timer.restart()
    }

    parent: Overlay.overlay
    x: (parent.width - width) / 2
    y: parent.height - height - 96 - App.safeBottom - bottomOffset
    width: Math.min(implicitWidth, parent.width - 32)
    padding: 12
    leftPadding: 16
    rightPadding: 16
    closePolicy: Popup.NoAutoClose
    focus: false
    Material.theme: Material.Dark

    background: Rectangle {
        color: "#323232"
        radius: 6
    }

    Label {
        id: label
        width: Math.min(implicitWidth, toast.parent.width - 64)
        wrapMode: Text.WordWrap
        color: "white"
    }

    Timer {
        id: timer
        interval: 2800
        onTriggered: toast.close()
    }
}
