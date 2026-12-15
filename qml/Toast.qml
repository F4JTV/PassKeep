import QtQuick
import QtQuick.Controls
import Passkeep.Core

// Short message at the bottom of the window. It does not take clicks: the buttons under it stay
// usable while it is shown.
Rectangle {
    id: toast

    property int bottomOffset: 0

    function show(message) {
        label.text = message
        opacity = 1
        visible = true
        timer.restart()
    }

    parent: Overlay.overlay
    z: 1000
    visible: false
    opacity: 0
    x: (parent.width - width) / 2
    y: parent.height - height - 96 - App.safeBottom - bottomOffset
    width: Math.min(label.implicitWidth + 32, parent.width - 32)
    height: label.implicitHeight + 24
    radius: 6
    color: "#323232"

    Behavior on opacity {
        NumberAnimation {
            duration: 180
        }
    }

    Label {
        id: label
        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        verticalAlignment: Text.AlignVCenter
        wrapMode: Text.WordWrap
        color: "white"
    }

    Timer {
        id: timer
        interval: 2800
        onTriggered: toast.opacity = 0
    }

    // Hidden once faded out.
    onOpacityChanged: {
        if (opacity === 0)
            visible = false
    }
}
